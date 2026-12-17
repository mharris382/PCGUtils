// Copyright Max Harris

#include "Elements/Conversion/PCGGeometryCollectionPack.h"

#include "Async/ParallelFor.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMeshPresentation.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGeometryCollectionPack"

#if WITH_EDITOR
FText UPCGGeometryCollectionPackSettings::GetDefaultNodeTitle() const { return LOCTEXT("Title", "GC | Pack"); }

FText UPCGGeometryCollectionPackSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"One point per piece, exactly where GC | Bones To Points puts it, with the piece's own mesh stored behind an attribute. "
		"One point data per GC.\n\n"
		"Simulate or move the points, then either apply them to the GC (GC | Transform Bones), or turn them into meshes "
		"(DynMesh | Unpack).");
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionPackSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGGeometryCollectionPackConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionPackSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGGeometryCollectionPackConstants::PointsOutputPin, EPCGDataType::Point, true, true);
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionPackSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionPackElement>();
}

bool FPCGGeometryCollectionPackElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::Geometry;
	namespace Presentation = PCGUtilsGeometryCollectionMeshPresentation;

	check(Context);
	const UPCGGeometryCollectionPackSettings* Settings = Context->GetInputSettings<UPCGGeometryCollectionPackSettings>();
	check(Settings);

	if (Settings->MeshAttributeName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoMeshName", "GC | Pack: Mesh Attribute Name is None. Give the attribute a name."), Context);
		return true;
	}
	if (Settings->bKeepInteriorMaterial && Settings->InteriorMaterialAttributeName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoInteriorName",
			"GC | Pack: Keep Interior Material is on but Interior Material Attribute Name is None. Give the attribute a name."), Context);
		return true;
	}

	const FTransform LocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		Context, /*MeshData=*/nullptr, Settings->bConvertWorldToLocal);

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGGeometryCollectionPackConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* CollectionData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!CollectionData || !CollectionData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("InvalidInput", "GC | Pack: GC input {0} holds no Geometry Collection and was skipped."), FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *CollectionData, DataIndex))
		{
			continue;
		}
		const FGeometryCollection& Collection = CollectionData->GetCollection();

		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
		Presentation::FPresentationOptions Options;
		Options.bWeldVertices = Settings->bWeldVertices;
		TArray<FDynamicMesh3> Presented;
		TArray<Presentation::FCombinedPieceRange> Identities;
		Presentation::PresentCollectionPieces(*CollectionData, Pieces, Options, /*bPieceLocal=*/true, Presented, Identities);

		// Only the pieces that have a mesh, so points, bones and meshes stay in step.
		TArray<int32> Bones;
		TArray<PCGUtilsPackedDynMesh::FItem> Items;
		for (int32 Index = 0; Index < Identities.Num(); ++Index)
		{
			if (Presented[Index].TriangleCount() > 0)
			{
				Bones.Add(Identities[Index].TransformIndex);
				Items.AddDefaulted_GetRef().Mesh = MoveTemp(Presented[Index]);
			}
		}
		if (Bones.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("NoPieces", "GC | Pack: GC input {0} has no piece with visible faces and was skipped."), FText::AsNumber(DataIndex)), Context);
			continue;
		}
		ParallelFor(Bones.Num(), [&](int32 Index)
		{
			// The centre Build places the point at. Both must come from the same bounds.
			const FBox Bounds = PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(Collection, Bones[Index]);
			if (Bounds.IsValid)
			{
				MeshTransforms::Translate(Items[Index].Mesh, -Bounds.GetCenter());
			}
			// Every face handed out is visible, so this layer would say nothing.
			Presentation::RemovePolygroupLayer(Items[Index].Mesh, PCGUtilsGeometryCollectionPieceMesh::VisibleFacePolygroupLayerName());
		});

		UPCGPointArrayData* Points = PCGUtilsGeometryCollectionBonePoints::Build(
			Context, *CollectionData, Bones, LocalToWorld, Settings->BoneAttributes, LOCTEXT("Title", "GC | Pack"));
		if (!Points)
		{
			continue;
		}

		const TArray<TObjectPtr<UMaterialInterface>>& Materials = CollectionData->GetMaterials();
		for (PCGUtilsPackedDynMesh::FItem& Item : Items)
		{
			Item.Materials = Materials;
		}
		const TArray<FSoftObjectPath> Paths = PCGUtilsPackedDynMesh::Store(Context, Points, MoveTemp(Items));
		if (!PCGUtilsPackedDynMesh::WritePaths(*Points, Settings->MeshAttributeName, Paths))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshNameRefused",
				"GC | Pack (GC input {0}): Mesh Attribute Name '{1}' is not a valid attribute name, or one of Bone Attributes already uses it."),
				FText::AsNumber(DataIndex), FText::FromName(Settings->MeshAttributeName)), Context);
			continue;
		}
		if (Settings->bKeepInteriorMaterial && PCGUtilsGeometryCollectionMaterials::HasInteriorSlots(Collection))
		{
			TArray<FSoftObjectPath> InteriorPaths;
			for (const int32 Bone : Bones)
			{
				const int32 Slot = PCGUtilsGeometryCollectionMaterials::GetInteriorSlot(Collection, Bone);
				InteriorPaths.Emplace(Materials.IsValidIndex(Slot) ? Materials[Slot].Get() : nullptr);
			}
			if (!PCGUtilsPackedDynMesh::WritePaths(*Points, Settings->InteriorMaterialAttributeName, InteriorPaths))
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InteriorNameRefused",
					"GC | Pack (GC input {0}): Interior Material Attribute Name '{1}' is not a valid attribute name, or the points already have one of that name, so it was not written."),
					FText::AsNumber(DataIndex), FText::FromName(Settings->InteriorMaterialAttributeName)), Context);
			}
		}

		TArray<FName> Skipped;
		if (Settings->bCopyBoneAttributes)
		{
			PCGUtilsGeometryCollectionBones::CopyToPoints(*CollectionData, Bones, *Points, Skipped);
		}
		PCGUtilsGeometryCollectionBones::CopyToDataDomain(*CollectionData, INDEX_NONE, Points->MutableMetadata(), Skipped);
		PCGUtilsGeometryCollectionBones::WarnSkippedAttributes(Context, DataIndex, Skipped);

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = Points;
		Output.Pin = PCGGeometryCollectionPackConstants::PointsOutputPin;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
