// Copyright Max Harris

#include "Elements/Conversion/PCGDynMeshToGeometryCollection.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshEditor.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionFaceLayers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "PCGUtilsGeometryCollection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "VertexConnectedComponents.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshToGC"

namespace
{
	using namespace UE::Geometry;

	/** Adds an empty cluster root and returns its transform index. Mirrors GeometryCollectionMeshNodes.cpp. */
	int32 AddClusterRoot(FGeometryCollection& InOutCollection)
	{
		const int32 Index = InOutCollection.AddElements(1, FGeometryCollection::TransformGroup);
		InOutCollection.Parent[Index] = INDEX_NONE;
		InOutCollection.BoneColor[Index] = FLinearColor::White;
		return Index;
	}

	/**
	 * Splits one mesh into connected components when requested. Lifted from
	 * FMeshToCollectionDataflowNode_v2::Evaluate so the behaviour matches Epic's own node exactly.
	 */
	void SplitIntoIslands(
		const FDynamicMesh3& InMesh,
		const UPCGDynMeshToGeometryCollectionSettings* Settings,
		TArray<TUniquePtr<FDynamicMesh3>>& OutMeshes)
	{
		FVertexConnectedComponents Components(InMesh.MaxVertexID());
		Components.ConnectTriangles(InMesh);
		if (Settings->SplitIslands.bConnectIslandsByVertexOverlap)
		{
			Components.ConnectCloseVertices(InMesh, Settings->SplitIslands.ConnectVerticesThreshold, 2);
		}
		if (Settings->SplitIslands.VertexToSurfaceBridgeDistance > 0.0f)
		{
			TMeshAABBTree3<FDynamicMesh3> Spatial(&InMesh);
			Components.ConnectVerticesToNearestDifferentComponent(
				Spatial, static_cast<double>(Settings->SplitIslands.VertexToSurfaceBridgeDistance));
		}
		FDynamicMeshEditor::SplitMesh(&InMesh, OutMeshes, false, [&Components, &InMesh](int32 TID)
		{
			return Components.GetComponent(InMesh.GetTriangle(TID).A);
		});
	}

	/**
	 * Offsets every MaterialID on a mesh so it indexes into a combined material array. Needed because each
	 * input DynMesh numbers its own materials from zero, and the collection stores only integer IDs.
	 */
	void OffsetMaterialIDs(FDynamicMesh3& InOutMesh, int32 InOffset)
	{
		if (InOffset == 0 || !InOutMesh.HasAttributes())
		{
			return;
		}
		FDynamicMeshMaterialAttribute* MaterialIDs = InOutMesh.Attributes()->GetMaterialID();
		if (!MaterialIDs)
		{
			return;
		}
		for (const int32 TID : InOutMesh.TriangleIndicesItr())
		{
			const int32 MaterialID = MaterialIDs->GetValue(TID);
			MaterialIDs->SetValue(TID, FMath::Max(0, MaterialID) + InOffset);
		}
	}

	/** Appends every prepared mesh under a fresh cluster root, returning the number of geometry bones added. */
	int32 BuildCollection(
		FGeometryCollection& OutCollection,
		const TArray<TUniquePtr<FDynamicMesh3>>& InMeshes,
		TConstArrayView<int32> InInteriorSlots)
	{
		FGeometryCollectionToDynamicMeshes Convert;
		FGeometryCollectionToDynamicMeshes::FToCollectionOptions Options;

		// D3: always parent geometry under an explicit cluster root. FFractureEngineEdit::DeleteBranch calls
		// RemoveRootNodes and will never delete a root bone, so a geometry bone that *is* the root would be
		// silently unprunable. Costs one transform element and makes every graph behave the same way.
		Options.NewMeshParentIndex = AddClusterRoot(OutCollection);
		Options.bAllowAppendAsRoot = false;

		int32 NumAdded = 0;
		for (int32 MeshIndex = 0; MeshIndex < InMeshes.Num(); ++MeshIndex)
		{
			const TUniquePtr<FDynamicMesh3>& Mesh = InMeshes[MeshIndex];
			if (!Mesh || Mesh->TriangleCount() == 0)
			{
				continue;
			}
			// Identity transform: this is the whole transform-space policy. Vertices land in the collection
			// verbatim, the bone transform is identity, and nothing is re-pivoted anywhere in the round trip.
			const int32 TransformIndex =
				FGeometryCollectionToDynamicMeshes::AppendMeshToCollection(
					OutCollection, *Mesh, FTransform::Identity, Options);
			if (TransformIndex != INDEX_NONE)
			{
				// The engine's converter reads only its own interior and visible layers.
				PCGUtilsGeometryCollectionFaceLayers::CopyFromMesh(
					*Mesh, OutCollection, OutCollection.TransformToGeometryIndex[TransformIndex]);
				PCGUtilsGeometryCollectionMaterials::SetInteriorSlot(OutCollection, TransformIndex, InInteriorSlots[MeshIndex]);
				++NumAdded;
			}
		}
		return NumAdded;
	}

	/**
	 * The slot of the interior material the mesh carries on @Data, in InOutMaterials (added when missing). INDEX_NONE when
	 * it carries none.
	 */
	int32 ReadInteriorMaterialSlot(const UPCGDynamicMeshData* InMeshData, const UPCGDynMeshToGeometryCollectionSettings* Settings,
		int32 InFirstOwnSlot, TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials, int32 InInputIndex, FPCGContext* InContext)
	{
		const FPCGMetadataDomain* Domain = InMeshData->ConstMetadata()
			? InMeshData->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (!Settings->bKeepInteriorMaterial || !Domain || !Domain->HasAttribute(Settings->InteriorMaterialAttributeName))
		{
			return INDEX_NONE;
		}
		FPCGAttributePropertyInputSelector Selector;
		Selector.SetAttributeName(Settings->InteriorMaterialAttributeName);
		Selector.SetDomainName(PCGDataConstants::DataDomainName);
		FSoftObjectPath Path;
		FText Error;
		if (!PCGUtilsInputShorthands::ReadDataDomainValue(InMeshData, Selector, Path, Error))
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InteriorMaterialUnreadable",
				"GC | From DynMesh (DynMesh input {0}): Interior Material Attribute Name '{1}' could not be read, so later cuts choose the interior material themselves. {2}"),
				FText::AsNumber(InInputIndex), FText::FromName(Settings->InteriorMaterialAttributeName), Error), InContext);
			return INDEX_NONE;
		}
		// The mesh's own materials first: the path names one of them unless a node replaced the list.
		for (int32 Slot = InFirstOwnSlot; Slot < InOutMaterials.Num(); ++Slot)
		{
			if (InOutMaterials[Slot] && FSoftObjectPath(InOutMaterials[Slot].Get()) == Path)
			{
				return Slot;
			}
		}
		UMaterialInterface* Material = Cast<UMaterialInterface>(Path.ResolveObject());
		if (!Material)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InteriorMaterialMissing",
				"GC | From DynMesh (DynMesh input {0}): the interior material '{1}' (@Data.{2}) is neither in the mesh's material list nor loaded, so later cuts choose the interior material themselves."),
				FText::AsNumber(InInputIndex), FText::FromString(Path.ToString()), FText::FromName(Settings->InteriorMaterialAttributeName)), InContext);
			return INDEX_NONE;
		}
		return InOutMaterials.Add(Material);
	}
}

#if WITH_EDITOR
FText UPCGDynMeshToGeometryCollectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | From DynMesh");
}

FText UPCGDynMeshToGeometryCollectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Converts DynMesh data into a transient Geometry Collection so Unreal's fracture backend can be used as "
		"a procedural modelling step. Geometry is placed under a cluster root at identity, preserving the "
		"DynMesh's own local space with no re-pivoting. Named PolyGroup layers are kept on the collection's faces, "
		"through later fractures too. No asset, actor or component is created.");
}
#endif

void UPCGDynMeshToGeometryCollectionSettings::Serialize(FArchive& Ar)
{
	// Registers the version on save, so PostLoad can tell a node saved before the Split Islands row from one saved after.
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
}

void UPCGDynMeshToGeometryCollectionSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject)
		&& GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::GCSplitIslandsToggle)
	{
		MigrateDeprecatedSplitIslandsSettings();
	}
}

void UPCGDynMeshToGeometryCollectionSettings::MigrateDeprecatedSplitIslandsSettings()
{
	// Saves from before 2026-12-10 hold the island options as top-level properties (now the _DEPRECATED members, matched
	// by name). Only a value that was saved differs from its default, so copy those and leave the rest as they are. The
	// check also protects nodes saved between the struct landing (2026-12-10) and the version (2026-12-11): they carry
	// their values in SplitIslands and nothing in the deprecated members, so nothing is overwritten.
	const FPCGUtilsGCSplitIslandsSettings Defaults;
	if (bConnectIslandsByVertexOverlap_DEPRECATED != Defaults.bConnectIslandsByVertexOverlap)
	{
		SplitIslands.bConnectIslandsByVertexOverlap = bConnectIslandsByVertexOverlap_DEPRECATED;
		bConnectIslandsByVertexOverlap_DEPRECATED = Defaults.bConnectIslandsByVertexOverlap;
	}
	if (ConnectVerticesThreshold_DEPRECATED != Defaults.ConnectVerticesThreshold)
	{
		SplitIslands.ConnectVerticesThreshold = ConnectVerticesThreshold_DEPRECATED;
		ConnectVerticesThreshold_DEPRECATED = Defaults.ConnectVerticesThreshold;
	}
	if (VertexToSurfaceBridgeDistance_DEPRECATED != Defaults.VertexToSurfaceBridgeDistance)
	{
		SplitIslands.VertexToSurfaceBridgeDistance = VertexToSurfaceBridgeDistance_DEPRECATED;
		VertexToSurfaceBridgeDistance_DEPRECATED = Defaults.VertexToSurfaceBridgeDistance;
	}
}

TArray<FPCGPinProperties> UPCGDynMeshToGeometryCollectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGDynMeshToGeometryCollectionConstants::MeshInputPin,
		EPCGDataType::DynamicMesh, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshToGeometryCollectionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGDynMeshToGeometryCollectionConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true));
	return Pins;
}

FPCGElementPtr UPCGDynMeshToGeometryCollectionSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshToGeometryCollectionElement>();
}

bool FPCGDynMeshToGeometryCollectionElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::Geometry;

	check(Context);
	const UPCGDynMeshToGeometryCollectionSettings* Settings = Context->GetInputSettings<UPCGDynMeshToGeometryCollectionSettings>();
	check(Settings);

	FText GuardNameError;
	if (!PCGUtilsGeometryCollectionBones::ValidateGuardAttributeName(Settings->BoneGuardAttributeName,
		PCGUtilsGeometryCollectionBones::NodeLabel(Context), GuardNameError))
	{
		PCGLog::LogErrorOnGraph(GuardNameError, Context);
		return true;
	}
	FPCGUtilsGeometryCollectionPublishOptions PublishOptions;
	PublishOptions.BoneGuardAttributeName = Settings->BoneGuardAttributeName;

	const TArray<FPCGTaggedData> Inputs =
		Context->InputData.GetInputsByPin(PCGDynMeshToGeometryCollectionConstants::MeshInputPin);

	// Prepared meshes plus the combined material array they were remapped against. When merging, one batch;
	// otherwise one batch per input.
	struct FBatch
	{
		TArray<TUniquePtr<FDynamicMesh3>> Meshes;
		/** One per mesh: the slot faces cut from it later get, or INDEX_NONE. */
		TArray<int32> InteriorSlots;
		TArray<TObjectPtr<UMaterialInterface>> Materials;
		const FPCGTaggedData* SourceInput = nullptr;
	};

	TArray<FBatch> Batches;
	if (Settings->bMergeInputsIntoOneCollection)
	{
		Batches.Emplace();
	}

	if (Settings->bKeepInteriorMaterial && Settings->InteriorMaterialAttributeName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("InteriorMaterialNone",
			"GC | From DynMesh: Keep Interior Material is on but Interior Material Attribute Name is None. Give the attribute a name."), Context);
		return true;
	}

	int32 NumSkippedInputs = 0;
	int32 InputIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Inputs)
	{
		++InputIndex;
		const UPCGDynamicMeshData* MeshData = Cast<const UPCGDynamicMeshData>(Input.Data);
		const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const FDynamicMesh3* SourceMesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
		if (!SourceMesh || SourceMesh->TriangleCount() == 0)
		{
			++NumSkippedInputs;
			continue;
		}

		FBatch& Batch = Settings->bMergeInputsIntoOneCollection ? Batches[0] : Batches.Emplace_GetRef();
		if (!Settings->bMergeInputsIntoOneCollection)
		{
			Batch.SourceInput = &Input;
		}

		// Material IDs are per-mesh; shift them so they index the batch's combined array.
		const int32 MaterialOffset = Batch.Materials.Num();
		Batch.Materials.Append(MeshData->GetMaterials());
		const int32 InteriorSlot = ReadInteriorMaterialSlot(MeshData, Settings, MaterialOffset, Batch.Materials, InputIndex, Context);

		TArray<TUniquePtr<FDynamicMesh3>> Prepared;
		if (Settings->bSplitIslands)
		{
			SplitIntoIslands(*SourceMesh, Settings, Prepared);
		}
		if (Prepared.IsEmpty())
		{
			Prepared.Emplace(MakeUnique<FDynamicMesh3>(*SourceMesh));
		}

		for (TUniquePtr<FDynamicMesh3>& Mesh : Prepared)
		{
			OffsetMaterialIDs(*Mesh, MaterialOffset);
			Batch.Meshes.Emplace(MoveTemp(Mesh));
			Batch.InteriorSlots.Add(InteriorSlot);
		}
	}

	if (NumSkippedInputs > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("SkippedEmptyMeshes", "DynMesh To GC skipped {0} input(s) with no valid mesh geometry."),
			FText::AsNumber(NumSkippedInputs)), Context);
	}

	bool bProducedAnything = false;
	int32 BatchIndex = INDEX_NONE;
	for (FBatch& Batch : Batches)
	{
		++BatchIndex;
		if (Batch.Meshes.IsEmpty())
		{
			continue;
		}

		TSharedRef<FGeometryCollection> Collection = MakeShared<FGeometryCollection>();
		const int32 NumBones = BuildCollection(*Collection, Batch.Meshes, Batch.InteriorSlots);
		if (NumBones == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ConversionFailed", "DynMesh To GC produced no geometry bones."), Context);
			continue;
		}

		// A collection that leaves this node must be fracture-ready. The fracture backend guards on these
		// attributes silently and just returns INDEX_NONE, so catching it at the producer is the difference
		// between naming the missing attribute and leaving the user to guess at the far end of the graph.
		TArray<FString> MissingAttributes;
		if (!PCGUtilsGeometryCollectionHelpers::ValidateFractureRequirements(*Collection, MissingAttributes))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("MalformedOutput",
					"DynMesh To GC produced a Geometry Collection missing required attribute(s): {0}. This is a "
					"bug - please report it with the source mesh."),
				FText::FromString(FString::Join(MissingAttributes, TEXT(", ")))), Context);
			continue;
		}

		// Publishing rather than initialising directly is what gives the collection its Level attribute, its
		// per-bone ids and its material sections - the guarantees every downstream selector relies on.
		// The batch index separates two identical meshes on this node, so each still gets its own GC_DataId.
		FPCGUtilsGeometryCollectionPublishOptions BatchPublishOptions = PublishOptions;
		BatchPublishOptions.LineageSeed = static_cast<uint64>(BatchIndex);
		UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishNewLineage(
			Context, Collection, MoveTemp(Batch.Materials), BatchPublishOptions);
		if (!OutputData)
		{
			continue;
		}

		FPCGTaggedData& Output = Batch.SourceInput
			? Context->OutputData.TaggedData.Emplace_GetRef(*Batch.SourceInput)
			: Context->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutputData;
		Output.Pin = PCGDynMeshToGeometryCollectionConstants::CollectionOutputPin;
		bProducedAnything = true;

		UE_LOG(LogPCGUtilsGeometryCollection, Verbose, TEXT("DynMesh To GC: %d input mesh(es) -> %s"),
			Batch.Meshes.Num(), *PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection));
	}

	if (!bProducedAnything && !Inputs.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("NoOutput", "DynMesh To GC produced no Geometry Collection from its inputs."), Context);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
