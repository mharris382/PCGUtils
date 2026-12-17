// Copyright Max Harris

#include "Elements/Conversion/PCGGeometryCollectionToDynMesh.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Geometry/PCGUtilsDynMeshShells.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionFaceLayers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePaint.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMeshPresentation.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCToDynMesh"

namespace
{
	using namespace UE::Geometry;
	namespace Presentation = PCGUtilsGeometryCollectionMeshPresentation;

	/** Strips the layers the settings did not ask for, after everything that needed them has run. */
	void ApplyLayerSettings(
		FDynamicMesh3& InOutMesh, const UPCGGeometryCollectionToDynMeshSettings* InSettings)
	{
		if (!InSettings->bTagInternalFaces)
		{
			Presentation::RemovePolygroupLayer(
				InOutMesh, PCGUtilsGeometryCollectionPieceMesh::InternalFacePolygroupLayerName());
		}
		else if (InOutMesh.HasAttributes())
		{
			for (int32 Index = 0; Index < InOutMesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				FDynamicMeshPolygroupAttribute* Layer = InOutMesh.Attributes()->GetPolygroupLayer(Index);
				if (Layer->GetName() == PCGUtilsGeometryCollectionPieceMesh::InternalFacePolygroupLayerName())
				{
					Layer->SetName(InSettings->InternalFacesLayerName);
					break;
				}
			}
		}

		if (!InSettings->bIncludeHiddenFaces)
		{
			// Every remaining face is visible, so the layer would say nothing. Kept when hidden faces were
			// emitted, because then it is the only way to tell them apart.
			Presentation::RemovePolygroupLayer(
				InOutMesh, PCGUtilsGeometryCollectionPieceMesh::VisibleFacePolygroupLayerName());
		}
	}

	/** Writes one piece's identity onto its output data's data domain. */
	void WritePieceAttributes(
		UPCGDynamicMeshData* InOutData,
		const UPCGGeometryCollectionToDynMeshSettings* InSettings,
		const UPCGGeometryCollectionData* InCollectionData,
		int32 InBoneIndex,
		int32 InGeometryIndex,
		FPCGContext* InContext)
	{
		UPCGMetadata* Metadata = InOutData->MutableMetadata();
		FPCGMetadataDomain* DataDomain =
			Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (!DataDomain)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("NoDataDomain", "GC To DynMesh could not write per-piece attributes."), InContext);
			return;
		}

		// The data domain holds one entry, standing for the data itself.
		if (DataDomain->GetItemCountForChild() == 0)
		{
			DataDomain->AddEntry();
		}

		bool bAllNamed = true;
		auto Write = [DataDomain, InContext, &bAllNamed]<typename ValueType>(
			bool bEnabled, FName Name, ValueType Value, const TCHAR* Label)
		{
			if (!bEnabled)
			{
				return;
			}
			if (Name.IsNone())
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("UnnamedAttribute",
						"GC To DynMesh has {0} enabled but its attribute name is empty."),
					FText::FromString(Label)), InContext);
				bAllNamed = false;
				return;
			}
			if (FPCGMetadataAttribute<ValueType>* Attribute =
				DataDomain->FindOrCreateAttribute<ValueType>(Name, Value, false, true))
			{
				Attribute->SetValue(PCGFirstEntryKey, Value);
			}
		};

		const FGeometryCollection& Collection = InCollectionData->GetCollection();

		// Identity is unconditional: it is the contract that lets a downstream selection be resolved against
		// the collection this piece came from.
		Write(true, InSettings->BoneIndexAttributeName, InBoneIndex, TEXT("Bone Index"));
		Write(true, InSettings->SourceIdAttributeName,
			PCGUtilsGeometryCollectionIdentity::FoldGuid(InCollectionData->GetCollectionId()), TEXT("Source Id"));
		Write(true, InSettings->SourceRevisionAttributeName,
			InCollectionData->GetRevision(), TEXT("Source Revision"));
		Write(true, InSettings->SourceStateIdAttributeName,
			PCGUtilsGeometryCollectionIdentity::FoldGuid(InCollectionData->GetStateId()), TEXT("Source State Id"));
		Write(true, InSettings->DataIdAttributeName, InCollectionData->GetDataId(), TEXT("Data Id"));

		Write(InSettings->bOutputGeometryIndex, InSettings->GeometryIndexAttributeName,
			InGeometryIndex, TEXT("Geometry Index"));
		Write(InSettings->bOutputParentIndex, InSettings->ParentIndexAttributeName,
			PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, InBoneIndex), TEXT("Parent Index"));
		Write(InSettings->bOutputHierarchyLevel, InSettings->HierarchyLevelAttributeName,
			PCGUtilsGeometryCollectionHierarchy::GetLevel(Collection, InBoneIndex), TEXT("Hierarchy Level"));

		Write(InSettings->bOutputIsGrout, InSettings->IsGroutAttributeName,
			PCGUtilsGeometryCollectionIdentity::IsGrout(Collection, InBoneIndex), TEXT("Is Grout"));
		Write(InSettings->bOutputBoneColor, InSettings->BoneColorAttributeName,
			FVector4(PCGUtilsGeometryCollectionBonePaint::GetColor(Collection, InBoneIndex)), TEXT("Bone Color"));
		Write(InSettings->bOutputBoneDensity, InSettings->BoneDensityAttributeName,
			PCGUtilsGeometryCollectionBonePaint::GetDensity(Collection, InBoneIndex), TEXT("Bone Density"));

		if (InSettings->NeedsSurfaceInfo())
		{
			// Measured from the collection's own per-face flags rather than from the emitted mesh, so the
			// value describes the piece and matches what GC Bones To Points reports for the same bone.
			TArray<FTransform> GlobalTransforms;
			PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Collection, GlobalTransforms);
			const FTransform BoneToCollection = GlobalTransforms.IsValidIndex(InBoneIndex)
				? GlobalTransforms[InBoneIndex] : FTransform::Identity;

			const PCGUtilsGeometryCollectionHelpers::FBoneSurfaceInfo Surface =
				PCGUtilsGeometryCollectionHelpers::GetBoneSurfaceInfo(Collection, InBoneIndex, BoneToCollection);

			Write(InSettings->bOutputIsExterior, InSettings->IsExteriorAttributeName,
				Surface.IsExterior(), TEXT("Is Exterior"));
			Write(InSettings->bOutputExposureRatio, InSettings->ExposureRatioAttributeName,
				Surface.ExposureRatio(), TEXT("Exposure Ratio"));
		}
	}

	/**
	 * By Internal Flag on InOutMesh: removes the triangles the internal-face layer marks (value 2, the engine's
	 * 1 + flag encoding), then merges the coincident open edges they leave. Returns an empty text when the result is
	 * as closed as the input was, otherwise the exact reason it is not.
	 */
	FText RemoveGeometryCollectionFlaggedFaces(FDynamicMesh3& InOutMesh, int32 InNumPieces, double InTolerance, int32& OutNumRemoved)
	{
		OutNumRemoved = 0;
		// What the pieces themselves leave open once their own seams are welded: anything the removal adds beyond
		// this is a hole where a partner face is missing.
		int32 OpenBefore = 0;
		{
			FDynamicMesh3 Pieces = InOutMesh;
			OpenBefore = PCGUtilsDynMeshShells::WeldOpenSeams(Pieces, InTolerance);
		}
		const FName LayerName = PCGUtilsGeometryCollectionPieceMesh::InternalFacePolygroupLayerName();
		const FDynamicMeshPolygroupAttribute* Layer = nullptr;
		if (InOutMesh.HasAttributes())
		{
			for (int32 Index = 0; Index < InOutMesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				if (InOutMesh.Attributes()->GetPolygroupLayer(Index)->GetName() == LayerName)
				{
					Layer = InOutMesh.Attributes()->GetPolygroupLayer(Index);
				}
			}
		}
		if (!Layer)
		{
			return FText::Format(LOCTEXT("FlagNoLayer", "the mesh has no '{0}' PolyGroup layer, so no face is known to be internal"),
				FText::FromName(LayerName));
		}

		TArray<int32> Internal;
		for (const int32 TriangleID : InOutMesh.TriangleIndicesItr())
		{
			if (Layer->GetValue(TriangleID) == 2)
			{
				Internal.Add(TriangleID);
			}
		}
		if (Internal.IsEmpty())
		{
			return InNumPieces > 1
				? FText::Format(LOCTEXT("FlagNone",
					"none of the faces of the {0} pieces is flagged internal (the collection was not cut by a fracture node, or its flags were lost on the way through DynMesh), so the faces where pieces touch cannot be told apart"),
					FText::AsNumber(InNumPieces))
				: FText::GetEmpty();
		}
		for (const int32 TriangleID : Internal)
		{
			InOutMesh.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
		}
		OutNumRemoved = Internal.Num();

		const int32 OpenAfter = PCGUtilsDynMeshShells::WeldOpenSeams(InOutMesh, InTolerance);
		if (OpenAfter > OpenBefore)
		{
			return FText::Format(LOCTEXT("FlagOpen",
				"{0} open edges remain after removing {1} internal faces (the pieces had {2}): a piece has been moved, exploded or removed since it was cut, so its neighbours' internal faces no longer have a partner, or neighbouring cuts were triangulated differently"),
				FText::AsNumber(OpenAfter), FText::AsNumber(OutNumRemoved), FText::AsNumber(OpenBefore));
		}
		return FText::GetEmpty();
	}

	/** Interior-face removal and bubble removal on the combined mesh, per the settings. */
	void ProcessGeometryCollectionInterior(FDynamicMesh3& InOutMesh, const UPCGGeometryCollectionToDynMeshSettings* InSettings,
		int32 InNumPieces, int32 InDataIndex, FPCGContext* InContext)
	{
		const EPCGGeometryCollectionInteriorFaces Mode = InSettings->InteriorFaces;
		auto Union = [&]()
		{
			// The union keeps whatever seams the pieces arrive with; weld the ones that are geometrically closed.
			PCGUtilsDynMeshShells::WeldOpenSeams(InOutMesh, InSettings->SeamWeldTolerance);
			const bool bUnited = PCGUtilsDynMeshShells::SelfUnion(InOutMesh);
			PCGUtilsDynMeshShells::WeldOpenSeams(InOutMesh, InSettings->SeamWeldTolerance);
			if (!bUnited)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnionFailed",
					"GC | To DynMesh (GC input {0}): Interior Faces By Union produced an empty mesh."), FText::AsNumber(InDataIndex)), InContext);
			}
		};

		if (Mode == EPCGGeometryCollectionInteriorFaces::ByInternalFlag)
		{
			int32 NumRemoved = 0;
			const FText Problem = RemoveGeometryCollectionFlaggedFaces(InOutMesh, InNumPieces, InSettings->SeamWeldTolerance, NumRemoved);
			if (!Problem.IsEmpty())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("FlagUnsafe",
					"GC | To DynMesh (GC input {0}): Interior Faces By Internal Flag is not reliable here: {1}. Use By Union (or Auto)."),
					FText::AsNumber(InDataIndex), Problem), InContext);
			}
		}
		else if (Mode == EPCGGeometryCollectionInteriorFaces::ByUnion)
		{
			Union();
		}
		else if (Mode == EPCGGeometryCollectionInteriorFaces::Auto)
		{
			FDynamicMesh3 Trial = InOutMesh;
			int32 NumRemoved = 0;
			const FText Problem = RemoveGeometryCollectionFlaggedFaces(Trial, InNumPieces, InSettings->SeamWeldTolerance, NumRemoved);
			if (Problem.IsEmpty())
			{
				InOutMesh = MoveTemp(Trial);
				UE_LOG(LogPCGUtilsGeometryCollection, Log, TEXT("GC | To DynMesh (GC input %d): Interior Faces Auto chose By Internal Flag (%d internal faces removed, result closed)."),
					InDataIndex, NumRemoved);
			}
			else
			{
				UE_LOG(LogPCGUtilsGeometryCollection, Log, TEXT("GC | To DynMesh (GC input %d): Interior Faces Auto chose By Union because %s."),
					InDataIndex, *Problem.ToString());
				Union();
			}
		}

		if (InSettings->bRemoveBubbles)
		{
			const PCGUtilsDynMeshShells::FEnclosedShellsResult Bubbles = PCGUtilsDynMeshShells::RemoveEnclosedShells(InOutMesh);
			UE_LOG(LogPCGUtilsGeometryCollection, Verbose, TEXT("GC | To DynMesh (GC input %d): Remove Bubbles removed %d of %d closed shell(s) (%d triangles)."),
				InDataIndex, Bubbles.NumRemoved, Bubbles.NumClosedShells, Bubbles.NumTrianglesRemoved);
		}
	}

	float BlendGeometryCollectionVertexColor(EPCGGeometryCollectionVertexColorBlend InBlend, float InVertex, float InBone)
	{
		switch (InBlend)
		{
		case EPCGGeometryCollectionVertexColorBlend::Multiply: return InVertex * InBone;
		case EPCGGeometryCollectionVertexColorBlend::Add: return InVertex + InBone;
		case EPCGGeometryCollectionVertexColorBlend::Average: return 0.5f * (InVertex + InBone);
		case EPCGGeometryCollectionVertexColorBlend::Min: return FMath::Min(InVertex, InBone);
		case EPCGGeometryCollectionVertexColorBlend::Max: return FMath::Max(InVertex, InBone);
		default: return InBone;
		}
	}

	/** Blends a bone's color and density into every color element of its piece, as the settings ask. */
	void BlendBoneIntoVertexColors(FDynamicMesh3& InOutPiece, const FGeometryCollection& InCollection, int32 InBone,
		const UPCGGeometryCollectionToDynMeshSettings* InSettings)
	{
		if (!InSettings->bBlendBoneColor && !InSettings->bBlendBoneDensity)
		{
			return;
		}
		FDynamicMeshColorOverlay* Colors = InOutPiece.HasAttributes() ? InOutPiece.Attributes()->PrimaryColors() : nullptr;
		if (!ensure(Colors))
		{
			return;
		}
		const FVector4f BoneColor(PCGUtilsGeometryCollectionBonePaint::GetColor(InCollection, InBone));
		const float Density = PCGUtilsGeometryCollectionBonePaint::GetDensity(InCollection, InBone);
		const int32 DensityChannel = static_cast<int32>(InSettings->BoneDensityChannel);
		for (const int32 Element : Colors->ElementIndicesItr())
		{
			FVector4f Color = Colors->GetElement(Element);
			for (int32 Channel = 0; InSettings->bBlendBoneColor && Channel < 4; ++Channel)
			{
				Color[Channel] = BlendGeometryCollectionVertexColor(InSettings->BoneColorBlend, Color[Channel], BoneColor[Channel]);
			}
			if (InSettings->bBlendBoneDensity)
			{
				Color[DensityChannel] = BlendGeometryCollectionVertexColor(InSettings->BoneDensityBlend, Color[DensityChannel], Density);
			}
			Colors->SetElement(Element, Color);
		}
	}

	/** Writes the interior material these bones remember on the mesh's @Data. Nothing when they remember none. */
	void WriteInteriorMaterial(UPCGDynamicMeshData* InOutData, const UPCGGeometryCollectionData& InCollectionData,
		TConstArrayView<int32> InBones, const UPCGGeometryCollectionToDynMeshSettings* InSettings, int32 InDataIndex, FPCGContext* InContext)
	{
		if (!InSettings->bKeepInteriorMaterial || InBones.IsEmpty()
			|| !PCGUtilsGeometryCollectionMaterials::HasInteriorSlots(InCollectionData.GetCollection()))
		{
			return;
		}
		const int32 Slot = PCGUtilsGeometryCollectionMaterials::GetInteriorSlot(InCollectionData.GetCollection(), InBones[0]);
		for (const int32 Bone : InBones)
		{
			if (PCGUtilsGeometryCollectionMaterials::GetInteriorSlot(InCollectionData.GetCollection(), Bone) != Slot)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MixedInteriorMaterials",
					"GC | To DynMesh (GC input {0}): GC | Set Materials gave its pieces different interior materials, and one combined mesh can only pass on one for later cuts, so '{1}' was not written. The faces keep their materials. Use Output Mode Per Piece to pass on each piece's own."),
					FText::AsNumber(InDataIndex), FText::FromName(InSettings->InteriorMaterialAttributeName)), InContext);
				return;
			}
		}
		const TArray<TObjectPtr<UMaterialInterface>>& Materials = InCollectionData.GetMaterials();
		FPCGMetadataDomain* Domain = PCGUtilsDataDomain::GetMutableDataDomain(InOutData);
		if (Domain && Materials.IsValidIndex(Slot) && Materials[Slot])
		{
			PCGUtilsDataDomain::WriteValue(*Domain, InSettings->InteriorMaterialAttributeName, FSoftObjectPath(Materials[Slot].Get()));
		}
	}

	TArray<UMaterialInterface*> ResolveMaterials(const UPCGGeometryCollectionData* InCollectionData)
	{
		// Face MaterialIDs index the collection's array absolutely, so every output carries the whole array
		// rather than a per-piece subset - remapping would invalidate the ids the pieces already hold.
		TArray<UMaterialInterface*> Materials;
		Materials.Reserve(InCollectionData->GetMaterials().Num());
		for (const TObjectPtr<UMaterialInterface>& Material : InCollectionData->GetMaterials())
		{
			Materials.Add(Material);
		}
		return Materials;
	}
}

#if WITH_EDITOR
FText UPCGGeometryCollectionToDynMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | To DynMesh");
}

FText UPCGGeometryCollectionToDynMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Converts the surviving Geometry Collection pieces back to DynMesh, in the collection's own local "
		"space with no re-pivoting. Combined appends every piece into one mesh - the round-trip form, a solid "
		"with a real cavity in it. Per Piece emits one mesh per fracture piece, each carrying the identity of "
		"the bone it came from. Either way a PolyGroup layer per bone and the interior/exterior face tagging "
		"survive, so pieces and cut surfaces stay selectable via Select by PolyGroup.");
}

FString UPCGGeometryCollectionToDynMeshSettings::GetAdditionalTitleInformation() const
{
	return OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece ? TEXT("Per Piece") : FString();
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionToDynMeshSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionToDynMeshConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionToDynMeshSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGGeometryCollectionToDynMeshConstants::MeshOutputPin, EPCGDataType::DynamicMesh, true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionToDynMeshSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionToDynMeshElement>();
}

bool FPCGGeometryCollectionToDynMeshElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::Geometry;

	check(Context);
	const UPCGGeometryCollectionToDynMeshSettings* Settings = Context->GetInputSettings<UPCGGeometryCollectionToDynMeshSettings>();
	check(Settings);

	if (Settings->bTagInternalFaces && Settings->InternalFacesLayerName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("InternalLayerNone",
			"GC | To DynMesh: Tag Internal Faces is on but Internal Faces Layer Name is None. Give the layer a name."), Context);
		return true;
	}

	if (Settings->bKeepInteriorMaterial && Settings->InteriorMaterialAttributeName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("InteriorMaterialNone",
			"GC | To DynMesh: Keep Interior Material is on but Interior Material Attribute Name is None. Give the attribute a name."), Context);
		return true;
	}

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGGeometryCollectionToDynMeshConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* CollectionData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!CollectionData || !CollectionData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidInput", "GC To DynMesh skipped an input with no valid Geometry Collection."),
				Context);
			continue;
		}

		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *CollectionData, DataIndex))
		{
			continue;
		}

		const FGeometryCollection& Collection = CollectionData->GetCollection();
		if (Settings->bTagInternalFaces
			&& PCGUtilsGeometryCollectionFaceLayers::Find(Collection, Settings->InternalFacesLayerName))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InternalLayerTaken",
				"GC | To DynMesh (GC input {0}): Internal Faces Layer Name is '{1}', but the GC already keeps a PolyGroup layer of that name. Use another name, or turn Tag Internal Faces off to get only the kept layer."),
				FText::AsNumber(DataIndex), FText::FromName(Settings->InternalFacesLayerName)), Context);
			continue;
		}

		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
		if (Pieces.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("EmptyCollection", "GC To DynMesh received a collection with no fracture pieces."),
				Context);
			continue;
		}

		Presentation::FPresentationOptions PresentationOptions;
		PresentationOptions.bSkipHiddenFaces = !Settings->bIncludeHiddenFaces;
		PresentationOptions.bWeldVertices = Settings->bWeldVertices;
		PresentationOptions.bPreserveIsolatedVertices = Settings->bPreserveIsolatedVertices;

		const bool bPerPiece = Settings->OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece;
		const bool bPieceLocal =
			bPerPiece && Settings->Space == EPCGGeometryCollectionToDynMeshSpace::PieceLocal;

		// Shared with the editor's GC preview, so what Inspect shows is what this node emits.
		TArray<FDynamicMesh3> PresentedMeshes;
		TArray<Presentation::FCombinedPieceRange> Identities;
		const int32 NumConverted = Presentation::PresentCollectionPieces(
			*CollectionData, Pieces, PresentationOptions, bPieceLocal, PresentedMeshes, Identities);

		if (NumConverted == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ConversionFailed", "GC To DynMesh could not convert the Geometry Collection."), Context);
			continue;
		}

		for (int32 Index = 0; Index < Identities.Num(); ++Index)
		{
			BlendBoneIntoVertexColors(PresentedMeshes[Index], Collection, Identities[Index].TransformIndex, Settings);
		}

		const TArray<UMaterialInterface*> Materials = ResolveMaterials(CollectionData);

		if (bPerPiece)
		{
			if (Settings->InteriorFaces != EPCGGeometryCollectionInteriorFaces::Keep || Settings->bRemoveBubbles)
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("InteriorPerPiece",
					"GC | To DynMesh: Interior Faces and Remove Bubbles apply to Combined output only; with Output Mode Per Piece they were ignored."), Context);
			}
			int32 NumEmitted = 0;
			TArray<FName> Skipped;
			for (int32 Index = 0; Index < Identities.Num(); ++Index)
			{
				FDynamicMesh3& PieceMesh = PresentedMeshes[Index];
				if (PieceMesh.TriangleCount() == 0)
				{
					continue;
				}

				// One range covering the whole mesh: the layer is redundant with one piece per output, but
				// keeping it means a later Combine or Merge does not lose which bone a triangle came from.
				if (Settings->bSetPolygroupPerBone)
				{
					Presentation::WriteBonePolygroupLayer(
						PieceMesh, Settings->BonePolygroupLayerName,
						{Presentation::FCombinedPieceRange{
							Identities[Index].TransformIndex, Identities[Index].GeometryIndex,
							0, PieceMesh.MaxTriangleID()}});
				}
				ApplyLayerSettings(PieceMesh, Settings);

				UPCGDynamicMeshData* OutputData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(Context);
				OutputData->Initialize(MoveTemp(PieceMesh), Materials);

				WritePieceAttributes(
					OutputData, Settings, CollectionData,
					Identities[Index].TransformIndex, Identities[Index].GeometryIndex, Context);
				PCGUtilsGeometryCollectionBones::CopyToDataDomain(*CollectionData,
					Settings->bCopyBoneAttributes ? Identities[Index].TransformIndex : INDEX_NONE,
					OutputData->MutableMetadata(), Skipped);
				WriteInteriorMaterial(OutputData, *CollectionData, {Identities[Index].TransformIndex}, Settings, DataIndex, Context);

				FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
				Output.Data = OutputData;
				Output.Pin = PCGGeometryCollectionToDynMeshConstants::MeshOutputPin;
				++NumEmitted;
			}

			PCGUtilsGeometryCollectionBones::WarnSkippedAttributes(Context, DataIndex, Skipped);

			UE_LOG(LogPCGUtilsGeometryCollection, Verbose,
				TEXT("GC To DynMesh: %d piece(s) -> %d mesh(es), space: %s"),
				NumConverted, NumEmitted, bPieceLocal ? TEXT("piece local") : TEXT("collection"));
			continue;
		}

		TArray<const FDynamicMesh3*> PresentedPointers;
		PresentedPointers.Reserve(Identities.Num());
		for (int32 Index = 0; Index < Identities.Num(); ++Index)
		{
			PresentedPointers.Add(&PresentedMeshes[Index]);
		}

		FDynamicMesh3 CombinedMesh;
		TArray<Presentation::FCombinedPieceRange> Ranges;
		Presentation::CombinePieces(PresentedPointers, Identities, CombinedMesh, Ranges);

		if (Settings->bSetPolygroupPerBone
			&& !Presentation::WriteBonePolygroupLayer(CombinedMesh, Settings->BonePolygroupLayerName, Ranges))
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("BoneLayerFailed", "GC To DynMesh could not create the PolyGroup layer '{0}'."),
				FText::FromName(Settings->BonePolygroupLayerName)), Context);
		}
		if (Settings->InteriorFaces != EPCGGeometryCollectionInteriorFaces::Keep || Settings->bRemoveBubbles)
		{
			ProcessGeometryCollectionInterior(CombinedMesh, Settings, NumConverted, DataIndex, Context);
		}
		ApplyLayerSettings(CombinedMesh, Settings);

		const int32 CombinedTriangles = CombinedMesh.TriangleCount();
		const int32 CombinedVertices = CombinedMesh.VertexCount();

		UPCGDynamicMeshData* OutputData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(MoveTemp(CombinedMesh), Materials);
		{
			TArray<FName> Skipped;
			PCGUtilsGeometryCollectionBones::CopyToDataDomain(*CollectionData, INDEX_NONE, OutputData->MutableMetadata(), Skipped);
			PCGUtilsGeometryCollectionBones::WarnSkippedAttributes(Context, DataIndex, Skipped);
		}
		WriteInteriorMaterial(OutputData, *CollectionData, Pieces, Settings, DataIndex, Context);

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionToDynMeshConstants::MeshOutputPin;

		UE_LOG(LogPCGUtilsGeometryCollection, Verbose,
			TEXT("GC To DynMesh: %d piece(s) -> vertices: %d, triangles: %d"),
			NumConverted, CombinedVertices, CombinedTriangles);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
