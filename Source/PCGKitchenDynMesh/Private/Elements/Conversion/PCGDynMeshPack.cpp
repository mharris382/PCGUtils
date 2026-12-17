// Copyright Max Harris

#include "Elements/Conversion/PCGDynMeshPack.h"

#include "Async/ParallelFor.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshPack"

using namespace UE::Geometry;

namespace
{
	/** The value a point gets for an @Data attribute its own mesh does not have: -1 for integers, since 0 is a real index. */
	template <typename T>
	T PackedDynMeshMissingValue()
	{
		if constexpr (std::is_same_v<T, int32> || std::is_same_v<T, int64>)
		{
			return T(-1);
		}
		else
		{
			return PCG::Private::MetadataTraits<T>::ZeroValue();
		}
	}

	/** Moves every @Data attribute of the meshes to the points' elements domain, one value per point. */
	void PackDataAttributes(TConstArrayView<const UPCGDynamicMeshData*> InMeshes, TConstArrayView<int32> InInputIndices,
		FName InMeshAttributeName, UPCGPointArrayData& InOutPoints, FPCGContext* InContext)
	{
		FPCGMetadataDomain* Elements = InOutPoints.MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		const auto Entries = InOutPoints.GetConstMetadataEntryValueRange();
		TMap<FName, int32> NumWithAttribute;
		for (int32 Point = 0; Point < InMeshes.Num(); ++Point)
		{
			const UPCGMetadata* Metadata = InMeshes[Point]->ConstMetadata();
			const FPCGMetadataDomain* Source = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
			if (!Source)
			{
				continue;
			}
			TArray<FName> Names;
			TArray<EPCGMetadataTypes> Types;
			Source->GetAttributes(Names, Types);
			const PCGMetadataEntryKey SourceKey = Source->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey;
			for (const FName Name : Names)
			{
				if (Name == InMeshAttributeName)
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MeshNameTaken",
						"DynMesh | Pack (DynMesh input {0}): its @Data attribute '{1}' has the name Mesh Attribute Name uses, so it was not moved to the point. Rename one of them."),
						FText::AsNumber(InInputIndices[Point]), FText::FromName(Name)), InContext);
					continue;
				}
				const FPCGMetadataAttributeBase* SourceAttribute = Source->GetConstAttribute(Name);
				if (!SourceAttribute)
				{
					continue;
				}
				PCGMetadataAttribute::CallbackWithRightType(SourceAttribute->GetTypeId(), [&](auto Dummy)
				{
					using T = decltype(Dummy);
					FPCGMetadataAttributeBase* Target = Elements->GetMutableAttribute(Name);
					if (!Target)
					{
						Target = Elements->CreateAttribute<T>(
							Name, PackedDynMeshMissingValue<T>(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
					}
					if (!Target)
					{
						return;
					}
					if (Target->GetTypeId() != SourceAttribute->GetTypeId())
					{
						PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("TypeMismatch",
							"DynMesh | Pack (DynMesh input {0}): its @Data attribute '{1}' is {2}, but an earlier input's is {3}. One point attribute holds one type, so this mesh's value was not stored."),
							FText::AsNumber(InInputIndices[Point]), FText::FromName(Name),
							FText::FromString(PCG::Private::GetTypeName(SourceAttribute->GetTypeId())),
							FText::FromString(PCG::Private::GetTypeName(Target->GetTypeId()))), InContext);
						return;
					}
					static_cast<FPCGMetadataAttribute<T>*>(Target)->SetValue(Entries[Point],
						static_cast<const FPCGMetadataAttribute<T>*>(SourceAttribute)->GetValueFromItemKey(SourceKey));
					++NumWithAttribute.FindOrAdd(Name);
				});
			}
		}
		for (const TPair<FName, int32>& Pair : NumWithAttribute)
		{
			if (Pair.Value < InMeshes.Num())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("PartlyMissing",
					"DynMesh | Pack: only {0} of {1} meshes gave a value for the @Data attribute '{2}'. The other points get -1 for an integer, or an empty value."),
					FText::AsNumber(Pair.Value), FText::AsNumber(InMeshes.Num()), FText::FromName(Pair.Key)), InContext);
			}
		}
	}
}

#if WITH_EDITOR
FText UPCGDynMeshPackSettings::GetDefaultNodeTitle() const { return LOCTEXT("PackTitle", "DynMesh | Pack"); }

FText UPCGDynMeshPackSettings::GetNodeTooltipText() const
{
	return LOCTEXT("PackTooltip",
		"Puts every input mesh into one point data: one point per mesh, with the mesh's bounds, and an attribute that refers "
		"to the mesh itself. Each mesh's @Data attributes (a GC piece's bone index, for example) become point attributes.\n\n"
		"Move, filter or simulate the points, then turn them back with DynMesh | Unpack. Points packed from GC pieces can also "
		"move the bones directly, with GC | Transform Bones. Tags are merged onto the one output.");
}

FText UPCGDynMeshUnpackSettings::GetDefaultNodeTitle() const { return LOCTEXT("UnpackTitle", "DynMesh | Unpack"); }

FText UPCGDynMeshUnpackSettings::GetNodeTooltipText() const
{
	return LOCTEXT("UnpackTooltip",
		"Turns points that carry a mesh (DynMesh | Pack, GC | Pack) back into meshes: one per point, placed by the point's "
		"location, rotation and scale. The point's attributes become the mesh's @Data attributes, so a GC piece gets its bone "
		"index back.");
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshPackSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshPackConstants::MeshPin, EPCGDataType::DynamicMesh, true, true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshPackSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGDynMeshPackConstants::PointsPin, EPCGDataType::Point, true, false);
	return Pins;
}

FPCGElementPtr UPCGDynMeshPackSettings::CreateElement() const { return MakeShared<FPCGDynMeshPackElement>(); }

TArray<FPCGPinProperties> UPCGDynMeshUnpackSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshPackConstants::PointsPin, EPCGDataType::Point, true, true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshUnpackSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGDynMeshPackConstants::MeshPin, EPCGDataType::DynamicMesh, true, true);
	return Pins;
}

FPCGElementPtr UPCGDynMeshUnpackSettings::CreateElement() const { return MakeShared<FPCGDynMeshUnpackElement>(); }

bool FPCGDynMeshPackElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGDynMeshPackSettings* Settings = Context->GetInputSettings<UPCGDynMeshPackSettings>();
	check(Settings);

	if (Settings->MeshAttributeName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("PackNoName", "DynMesh | Pack: Mesh Attribute Name is None. Give the attribute a name."), Context);
		return true;
	}

	TArray<const UPCGDynamicMeshData*> Meshes;
	TArray<int32> InputIndices;
	TSet<FString> Tags;
	int32 InputIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGDynMeshPackConstants::MeshPin))
	{
		++InputIndex;
		const UPCGDynamicMeshData* MeshData = Cast<const UPCGDynamicMeshData>(Input.Data);
		const UDynamicMesh* Mesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		if (!Mesh)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("PackNotMesh", "DynMesh | Pack: input {0} holds no mesh and was skipped."),
				FText::AsNumber(InputIndex)), Context);
			continue;
		}
		if (Mesh->GetMeshRef().TriangleCount() == 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("PackEmpty", "DynMesh | Pack: the mesh of input {0} has no triangles and was skipped."),
				FText::AsNumber(InputIndex)), Context);
			continue;
		}
		Meshes.Add(MeshData);
		InputIndices.Add(InputIndex);
		Tags.Append(Input.Tags);
	}
	if (Meshes.IsEmpty())
	{
		return true;
	}

	TArray<FTransform> MeshToWorld;
	for (const UPCGDynamicMeshData* MeshData : Meshes)
	{
		MeshToWorld.Add(PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, MeshData, Settings->bConvertWorldToLocal));
	}

	UPCGPointArrayData* Points = FPCGContext::NewObject_AnyThread<UPCGPointArrayData>(Context);
	Points->SetNumPoints(Meshes.Num(), /*bInitializeValues=*/true);
	auto Transforms = Points->GetTransformValueRange();
	auto BoundsMin = Points->GetBoundsMinValueRange();
	auto BoundsMax = Points->GetBoundsMaxValueRange();
	auto Seeds = Points->GetSeedValueRange();
	auto Entries = Points->GetMetadataEntryValueRange();

	TArray<PCGUtilsPackedDynMesh::FItem> Items;
	Items.SetNum(Meshes.Num());
	const bool bCenter = Settings->Pivot == EPCGDynMeshPackPivot::BoundsCenter;
	ParallelFor(Meshes.Num(), [&](int32 Index)
	{
		// A copy of its own: a later node may edit the input mesh in place.
		FDynamicMesh3& Mesh = Items[Index].Mesh;
		Mesh = Meshes[Index]->GetDynamicMesh()->GetMeshRef();
		const FAxisAlignedBox3d Bounds = Mesh.GetBounds(/*bParallel=*/false);
		const FVector3d Origin = bCenter ? Bounds.Center() : FVector3d::Zero();
		if (bCenter)
		{
			MeshTransforms::Translate(Mesh, -Origin);
		}
		FTransform Transform = MeshToWorld[Index];
		Transform.SetTranslation(MeshToWorld[Index].TransformPosition(Origin));
		Transforms[Index] = Transform;
		BoundsMin[Index] = Bounds.Min - Origin;
		BoundsMax[Index] = Bounds.Max - Origin;
		Seeds[Index] = PCGHelpers::ComputeSeedFromPosition(Transform.GetLocation());
	});

	FPCGMetadataDomain* Elements = Points->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		for (UMaterialInterface* Material : Meshes[Index]->GetMaterials())
		{
			Items[Index].Materials.Add(Material);
		}
		Entries[Index] = PCGInvalidEntryKey;
		Elements->InitializeOnSet(Entries[Index]);
	}

	const TArray<FSoftObjectPath> Paths = PCGUtilsPackedDynMesh::Store(Context, Points, MoveTemp(Items));
	if (!PCGUtilsPackedDynMesh::WritePaths(*Points, Settings->MeshAttributeName, Paths))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PackBadName",
			"DynMesh | Pack: Mesh Attribute Name '{0}' is not a valid attribute name."), FText::FromName(Settings->MeshAttributeName)), Context);
		return true;
	}
	PackDataAttributes(Meshes, InputIndices, Settings->MeshAttributeName, *Points, Context);

	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = Points;
	Output.Pin = PCGDynMeshPackConstants::PointsPin;
	Output.Tags = MoveTemp(Tags);
	return true;
}

bool FPCGDynMeshUnpackElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGDynMeshUnpackSettings* Settings = Context->GetInputSettings<UPCGDynMeshUnpackSettings>();
	check(Settings);

	const FTransform OutputToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		Context, /*MeshData=*/nullptr, Settings->bConvertWorldToLocal);

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGDynMeshPackConstants::PointsPin))
	{
		++DataIndex;
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Input.Data);
		if (!Points)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnpackNotPoints", "DynMesh | Unpack: input {0} is not point data and was skipped."),
				FText::AsNumber(DataIndex)), Context);
			continue;
		}
		const int32 NumPoints = Points->GetNumPoints();
		if (NumPoints == 0)
		{
			continue;
		}

		const FPCGAttributePropertyInputSelector Selector =
			FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(Settings->MeshAttributeName);
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Points, Selector, /*bQuiet=*/true);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Points, Selector);
		if (!Accessor || !Keys)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnpackNoAttribute",
				"DynMesh | Unpack (point input {0}): the points have no attribute '{1}' (Mesh Attribute Name). Make them with DynMesh | Pack or GC | Pack, or set the name those used."),
				FText::AsNumber(DataIndex), FText::FromName(Settings->MeshAttributeName)), Context);
			continue;
		}
		TArray<FSoftObjectPath> Paths;
		Paths.SetNum(NumPoints);
		if (!Accessor->GetRange<FSoftObjectPath>(Paths, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnpackWrongType",
				"DynMesh | Unpack (point input {0}): the attribute '{1}' is {2}, not a Soft Object Path."),
				FText::AsNumber(DataIndex), FText::FromName(Settings->MeshAttributeName),
				FText::FromString(PCG::Private::GetTypeName(Accessor->GetUnderlyingType()))), Context);
			continue;
		}

		TArray<int32> Valid;
		TArray<const UDynamicMesh*> Objects;
		int32 NumMissing = 0;
		int32 FirstMissing = INDEX_NONE;
		FString MissingReason;
		for (int32 Point = 0; Point < NumPoints; ++Point)
		{
			const UObject* Object = Paths[Point].ResolveObject();
			if (const UDynamicMesh* Mesh = Cast<const UDynamicMesh>(Object))
			{
				Valid.Add(Point);
				Objects.Add(Mesh);
			}
			else if (++NumMissing == 1)
			{
				FirstMissing = Point;
				MissingReason = Paths[Point].IsNull() ? FString(TEXT("is empty"))
					: Object ? FString::Printf(TEXT("refers to '%s', a %s, not a UDynamicMesh"), *Paths[Point].ToString(), *Object->GetClass()->GetName())
					: FString::Printf(TEXT("refers to '%s', which does not exist (a packed mesh lasts until its PCG component generates again or is cleaned up, and is not saved)"), *Paths[Point].ToString());
			}
		}
		if (NumMissing > 0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnpackMissing",
				"DynMesh | Unpack (point input {0}): {1} of {2} points have no mesh and were skipped. The first is point {3}: its '{4}' {5}."),
				FText::AsNumber(DataIndex), FText::AsNumber(NumMissing), FText::AsNumber(NumPoints), FText::AsNumber(FirstMissing),
				FText::FromName(Settings->MeshAttributeName), FText::FromString(MissingReason)), Context);
		}

		const auto Transforms = Points->GetConstTransformValueRange();
		TArray<FDynamicMesh3> Unpacked;
		Unpacked.SetNum(Valid.Num());
		ParallelFor(Valid.Num(), [&](int32 Index)
		{
			Unpacked[Index] = Objects[Index]->GetMeshRef();
			PCGUtilsDynMeshSpaceHelpers::TransformMeshBetweenSpaces(Unpacked[Index], Transforms[Valid[Index]], OutputToWorld);
		});

		const FName Excluded[] = {Settings->MeshAttributeName};
		for (int32 Index = 0; Index < Valid.Num(); ++Index)
		{
			TArray<UMaterialInterface*> Materials;
			if (const UPCGUtilsPackedDynMesh* Packed = Cast<const UPCGUtilsPackedDynMesh>(Objects[Index]))
			{
				for (const TObjectPtr<UMaterialInterface>& Material : Packed->Materials)
				{
					Materials.Add(Material);
				}
			}
			UPCGDynamicMeshData* MeshData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(Context);
			MeshData->Initialize(MoveTemp(Unpacked[Index]), Materials);
			if (FPCGMetadataDomain* Domain = PCGUtilsDataDomain::GetMutableDataDomain(MeshData))
			{
				// The points' own @Data first, so a point's value wins over one of the same name.
				PCGUtilsDataDomain::CopyDataAttributes(Points, *Domain, Excluded);
				PCGUtilsDataDomain::CopyElementAttributes(Points, NAME_None, Valid[Index], *Domain);
				if (Domain->HasAttribute(Settings->MeshAttributeName))
				{
					Domain->DeleteAttribute(Settings->MeshAttributeName);
				}
			}
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Data = MeshData;
			Output.Pin = PCGDynMeshPackConstants::MeshPin;
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
