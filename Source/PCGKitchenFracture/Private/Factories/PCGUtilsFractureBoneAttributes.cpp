// Copyright Max Harris

#include "Factories/PCGUtilsFractureBoneAttributes.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsFractureBoneAttributes)

#define LOCTEXT_NAMESPACE "PCGUtilsFractureBoneAttributes"

void FPCGUtilsFractureCommonBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputHasExterior) { Out.Add({EPCGUtilsFractureBoneAttribute::HasExterior, HasExteriorAttributeName}); }
	if (bOutputOperationIndex) { Out.Add({EPCGUtilsFractureBoneAttribute::OperationIndex, OperationIndexAttributeName}); }
}

void FPCGUtilsFractureGroutBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputIsGrout) { Out.Add({EPCGUtilsFractureBoneAttribute::IsGrout, IsGroutAttributeName}); }
}

void FPCGUtilsFractureCutterBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputInsideCutter) { Out.Add({EPCGUtilsFractureBoneAttribute::InsideCutter, InsideCutterAttributeName}); }
}

void FPCGUtilsFractureSiteBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputSiteIndex) { Out.Add({EPCGUtilsFractureBoneAttribute::SiteIndex, SiteIndexAttributeName}); }
	if (bOutputSiteSeed) { Out.Add({EPCGUtilsFractureBoneAttribute::SiteSeed, SiteSeedAttributeName}); }
	if (bOutputDistanceToSite) { Out.Add({EPCGUtilsFractureBoneAttribute::DistanceToSite, DistanceToSiteAttributeName}); }
}

void FPCGUtilsFractureRadialBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputCenterIndex) { Out.Add({EPCGUtilsFractureBoneAttribute::CenterIndex, CenterIndexAttributeName}); }
	if (bOutputRing) { Out.Add({EPCGUtilsFractureBoneAttribute::Ring, RingAttributeName}); }
	if (bOutputWedge) { Out.Add({EPCGUtilsFractureBoneAttribute::Wedge, WedgeAttributeName}); }
	if (bOutputDistanceToCenter) { Out.Add({EPCGUtilsFractureBoneAttribute::DistanceToCenter, DistanceToCenterAttributeName}); }
	if (bOutputRadialSeed) { Out.Add({EPCGUtilsFractureBoneAttribute::RadialSeed, RadialSeedAttributeName}); }
}

void FPCGUtilsFracturePathBoneAttributes::Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const
{
	if (bOutputPathIndex) { Out.Add({EPCGUtilsFractureBoneAttribute::PathIndex, PathIndexAttributeName}); }
	if (bOutputIsIntersection) { Out.Add({EPCGUtilsFractureBoneAttribute::IsIntersection, IsIntersectionAttributeName}); }
}

namespace PCGUtilsFractureBoneAttributes
{
	FText GetLabel(EPCGUtilsFractureBoneAttribute Kind)
	{
		switch (Kind)
		{
		case EPCGUtilsFractureBoneAttribute::HasExterior: return LOCTEXT("HasExterior", "Has Exterior");
		case EPCGUtilsFractureBoneAttribute::OperationIndex: return LOCTEXT("OperationIndex", "Operation Index");
		case EPCGUtilsFractureBoneAttribute::IsGrout: return LOCTEXT("IsGrout", "Is Grout");
		case EPCGUtilsFractureBoneAttribute::InsideCutter: return LOCTEXT("InsideCutter", "Inside Cutter");
		case EPCGUtilsFractureBoneAttribute::SiteIndex: return LOCTEXT("SiteIndex", "Site Index");
		case EPCGUtilsFractureBoneAttribute::SiteSeed: return LOCTEXT("SiteSeed", "Site Seed");
		case EPCGUtilsFractureBoneAttribute::DistanceToSite: return LOCTEXT("DistanceToSite", "Distance To Site");
		case EPCGUtilsFractureBoneAttribute::CenterIndex: return LOCTEXT("CenterIndex", "Center Index");
		case EPCGUtilsFractureBoneAttribute::Ring: return LOCTEXT("Ring", "Ring");
		case EPCGUtilsFractureBoneAttribute::Wedge: return LOCTEXT("Wedge", "Wedge");
		case EPCGUtilsFractureBoneAttribute::DistanceToCenter: return LOCTEXT("DistanceToCenter", "Distance To Center");
		case EPCGUtilsFractureBoneAttribute::RadialSeed: return LOCTEXT("RadialSeed", "Radial Seed");
		case EPCGUtilsFractureBoneAttribute::PathIndex: return LOCTEXT("PathIndex", "Path Index");
		case EPCGUtilsFractureBoneAttribute::IsIntersection: return LOCTEXT("IsIntersection", "Is Intersection");
		default: return FText::GetEmpty();
		}
	}

	EPCGMetadataTypes GetType(EPCGUtilsFractureBoneAttribute Kind)
	{
		switch (Kind)
		{
		case EPCGUtilsFractureBoneAttribute::OperationIndex:
		case EPCGUtilsFractureBoneAttribute::SiteIndex:
		case EPCGUtilsFractureBoneAttribute::SiteSeed:
		case EPCGUtilsFractureBoneAttribute::CenterIndex:
		case EPCGUtilsFractureBoneAttribute::Ring:
		case EPCGUtilsFractureBoneAttribute::Wedge:
		case EPCGUtilsFractureBoneAttribute::RadialSeed:
		case EPCGUtilsFractureBoneAttribute::PathIndex:
			return EPCGMetadataTypes::Integer32;
		case EPCGUtilsFractureBoneAttribute::DistanceToSite:
		case EPCGUtilsFractureBoneAttribute::DistanceToCenter:
			return EPCGMetadataTypes::Double;
		default:
			return EPCGMetadataTypes::Boolean;
		}
	}

	void Validate(TArray<FPCGUtilsFractureBoneAttributeRequest>& InOutRequests, FPCGContext* InContext)
	{
		const FText Node = PCGUtilsGeometryCollectionBones::NodeLabel(InContext);
		for (int32 Index = 0; Index < InOutRequests.Num(); ++Index)
		{
			const FPCGUtilsFractureBoneAttributeRequest Request = InOutRequests[Index];
			const FText Label = GetLabel(Request.Kind);
			FText Error;
			if (Request.Name.IsNone())
			{
				Error = FText::Format(LOCTEXT("NoName", "{0}: {1} is on but its attribute name is None; give it a name."), Node, Label);
			}
			else if (!FPCGMetadataAttributeBase::IsValidName(Request.Name))
			{
				Error = FText::Format(LOCTEXT("BadName", "{0}: {1} Attribute Name '{2}' is not a valid attribute name."),
					Node, Label, FText::FromName(Request.Name));
			}
			else
			{
				for (int32 Earlier = 0; Earlier < Index; ++Earlier)
				{
					if (InOutRequests[Earlier].Name == Request.Name)
					{
						Error = FText::Format(LOCTEXT("SameName", "{0}: {1} and {2} both write the attribute '{3}'; {2} was not written. Rename one of them."),
							Node, GetLabel(InOutRequests[Earlier].Kind), Label, FText::FromName(Request.Name));
						break;
					}
				}
			}
			if (!Error.IsEmpty())
			{
				PCGLog::LogErrorOnGraph(Error, InContext);
				InOutRequests.RemoveAt(Index--);
			}
		}
	}
}

void FPCGUtilsFractureBoneRecorder::Begin(
	FGeometryCollection& InOutCollection, TConstArrayView<TObjectPtr<const UPCGUtilsFractureFactoryData>> InOperations)
{
	Columns.Reset();
	bActive = InOperations.ContainsByPredicate(
		[](const TObjectPtr<const UPCGUtilsFractureFactoryData>& Operation) { return Operation && !Operation->BoneAttributes.IsEmpty(); });
	if (bActive)
	{
		PCGUtilsGeometryCollectionIdentity::EnsureBoneIds(InOutCollection);
	}
}

void FPCGUtilsFractureBoneRecorder::Record(const UPCGUtilsFractureFactoryData& InOperation, int32 InOperationIndex,
	FGeometryCollection& InOutCollection, int32 InFirstNewBone, const FPCGUtilsFractureCutRecord& InCut, FPCGContext* InContext)
{
	if (!bActive)
	{
		return;
	}

	const int32 NumBones = InOutCollection.NumElements(FGeometryCollection::TransformGroup);
	PCGUtilsGeometryCollectionIdentity::EnsureBoneIds(InOutCollection, InFirstNewBone);
	const int32 NumNew = FMath::Max(0, NumBones - InFirstNewBone);
	const UEnum* Types = StaticEnum<EPCGMetadataTypes>();

	// What only the operation knows, asked for in one go so it measures its pieces once.
	FPCGUtilsFractureBoneValues OperationValues;
	for (const FPCGUtilsFractureBoneAttributeRequest& Request : InOperation.BoneAttributes)
	{
		OperationValues.FindOrAdd(Request.Kind).SetNum(NumNew);
	}
	InOperation.ComputeBoneAttributes(InOutCollection, InFirstNewBone, InCut, OperationValues);

	for (const FPCGUtilsFractureBoneAttributeRequest& Request : InOperation.BoneAttributes)
	{
		const EPCGMetadataTypes Type = PCGUtilsFractureBoneAttributes::GetType(Request.Kind);
		FColumn* Column = Columns.FindByPredicate([&Request](const FColumn& Other) { return Other.Name == Request.Name; });
		const EPCGMetadataTypes ColumnType = Column ? PCGUtilsFractureBoneAttributes::GetType(Column->Kind) : Type;
		if (ColumnType != Type)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TypeClash",
				"{0}: operation {1} writes {2} ({3}) to the attribute '{4}', but operation {5} already writes {6} ({7}) to it; {2} was not written. Rename one of them."),
				PCGUtilsGeometryCollectionBones::NodeLabel(InContext), FText::AsNumber(InOperationIndex),
				PCGUtilsFractureBoneAttributes::GetLabel(Request.Kind), Types->GetDisplayNameTextByValue(static_cast<int64>(Type)),
				FText::FromName(Request.Name), FText::AsNumber(Column->OperationIndex), PCGUtilsFractureBoneAttributes::GetLabel(Column->Kind),
				Types->GetDisplayNameTextByValue(static_cast<int64>(ColumnType))), InContext);
			continue;
		}
		if (!Column)
		{
			Column = &Columns.AddDefaulted_GetRef();
			Column->Name = Request.Name;
			Column->Kind = Request.Kind;
			Column->OperationIndex = InOperationIndex;
		}

		if (Request.Kind == EPCGUtilsFractureBoneAttribute::HasExterior)
		{
			// A later cut can bury part of a piece, so this is measured on the finished collection.
			Column->bHasExterior = true;
			continue;
		}

		TArray<TOptional<double>>& Values = OperationValues.FindChecked(Request.Kind);
		for (int32 Index = 0; Index < NumNew; ++Index)
		{
			const int32 Bone = InFirstNewBone + Index;
			if (Request.Kind == EPCGUtilsFractureBoneAttribute::OperationIndex)
			{
				Values[Index] = InOperationIndex;
			}
			else if (Request.Kind == EPCGUtilsFractureBoneAttribute::IsGrout)
			{
				Values[Index] = PCGUtilsGeometryCollectionIdentity::IsGrout(InOutCollection, Bone) ? 1.0 : 0.0;
			}
			// A piece the value does not apply to is not recorded, so it keeps its source's value.
			if (Values[Index].IsSet())
			{
				Column->Values.Add(PCGUtilsGeometryCollectionIdentity::GetBoneId(InOutCollection, Bone), Values[Index].GetValue());
			}
		}
	}
}

void FPCGUtilsFractureBoneRecorder::Write(UPCGGeometryCollectionData& InOutData, int32 InDataIndex, FPCGContext* InContext) const
{
	FPCGMetadataDomain* Domain = Columns.IsEmpty() ? nullptr : PCGUtilsGeometryCollectionBones::GetMutableBonesDomain(InOutData);
	if (!Domain)
	{
		return;
	}

	const FGeometryCollection& Collection = InOutData.GetCollection();
	const int32 NumBones = InOutData.NumTransforms();
	const FText Node = PCGUtilsGeometryCollectionBones::NodeLabel(InContext);

	TArray<FGuid> BoneIds;
	BoneIds.Reserve(NumBones);
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		BoneIds.Add(PCGUtilsGeometryCollectionIdentity::GetBoneId(Collection, Bone));
	}

	TArray<bool> HasExterior;
	if (Columns.ContainsByPredicate([](const FColumn& Column) { return Column.bHasExterior; }))
	{
		HasExterior.Init(false, NumBones);
		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
		for (const int32 Piece : Pieces)
		{
			if (!PCGUtilsGeometryCollectionHelpers::GetBoneSurfaceInfo(Collection, Piece).IsExterior())
			{
				continue;
			}
			for (int32 Walk = Piece; HasExterior.IsValidIndex(Walk) && !HasExterior[Walk];
				Walk = PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, Walk))
			{
				HasExterior[Walk] = true;
			}
		}
	}

	for (const FColumn& Column : Columns)
	{
		if (Column.Name == PCGUtilsGeometryCollectionBones::GetGuardAttribute(InOutData))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GuardName",
				"{0} (GC input {1}): {2} cannot be written to '{3}', the attribute this collection keeps its bone order in; it was not written. Rename it."),
				Node, FText::AsNumber(InDataIndex), PCGUtilsFractureBoneAttributes::GetLabel(Column.Kind), FText::FromName(Column.Name)), InContext);
			continue;
		}

		const EPCGMetadataTypes Type = PCGUtilsFractureBoneAttributes::GetType(Column.Kind);
		FPCGMetadataAttributeBase* Attribute = Domain->GetMutableAttribute(Column.Name);
		if (Attribute && Attribute->GetTypeId() != static_cast<int16>(Type))
		{
			const UEnum* Types = StaticEnum<EPCGMetadataTypes>();
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CarriedType",
				"{0} (GC input {1}): {2} writes {3} to '{4}', but the incoming collection already has a Bones attribute with that name that is {5}; it was not written. Rename it, or delete the old attribute first."),
				Node, FText::AsNumber(InDataIndex), PCGUtilsFractureBoneAttributes::GetLabel(Column.Kind),
				Types->GetDisplayNameTextByValue(static_cast<int64>(Type)), FText::FromName(Column.Name),
				Types->GetDisplayNameTextByValue(Attribute->GetTypeId())), InContext);
			continue;
		}
		if (!Attribute)
		{
			switch (Type)
			{
			case EPCGMetadataTypes::Integer32:
				Attribute = Domain->CreateAttribute<int32>(Column.Name, INDEX_NONE, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
				break;
			case EPCGMetadataTypes::Double:
				Attribute = Domain->CreateAttribute<double>(Column.Name, -1.0, /*bAllowsInterpolation=*/true, /*bOverrideParent=*/true);
				break;
			default:
				Attribute = Domain->CreateAttribute<bool>(Column.Name, false, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
				break;
			}
		}
		if (!Attribute)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotCreated", "{0} (GC input {1}): the Bones attribute '{2}' could not be created."),
				Node, FText::AsNumber(InDataIndex), FText::FromName(Column.Name)), InContext);
			continue;
		}

		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const double* Found = nullptr;
			int32 Walk = Bone;
			for (int32 Guard = 0; !Found && BoneIds.IsValidIndex(Walk) && Guard <= NumBones; ++Guard)
			{
				Found = Column.Values.Find(BoneIds[Walk]);
				Walk = PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, Walk);
			}
			if (!Found && !Column.bHasExterior)
			{
				continue;
			}
			const double Value = Found ? *Found : (HasExterior[Bone] ? 1.0 : 0.0);
			switch (Type)
			{
			case EPCGMetadataTypes::Integer32:
				// Every int32 is exact in a double.
				static_cast<FPCGMetadataAttribute<int32>*>(Attribute)->SetValue(Bone, static_cast<int32>(Value));
				break;
			case EPCGMetadataTypes::Double:
				static_cast<FPCGMetadataAttribute<double>*>(Attribute)->SetValue(Bone, Value);
				break;
			default:
				static_cast<FPCGMetadataAttribute<bool>*>(Attribute)->SetValue(Bone, Value != 0.0);
				break;
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
