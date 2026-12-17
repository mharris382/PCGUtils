// Copyright Max Harris

#include "Elements/Conversion/PCGGeometryCollectionSeams.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGUtilsClusterInterop.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionSeams.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGGeometryCollectionSeams)

#define LOCTEXT_NAMESPACE "PCGGeometryCollectionSeams"

namespace
{
	namespace Seams = PCGUtilsGeometryCollectionSeams;

	/** The collection facts every seam point carries, so it can select its bone. */
	struct FSeamIdentity
	{
		int64 SourceId = 0;
		int32 SourceRevision = INDEX_NONE;
		int64 SourceStateId = 0;
		int64 DataId = 0;
	};

	/** Writes the per-point attributes of one output. A null attribute was not asked for. */
	struct FSeamPointWriter
	{
		FPCGMetadataDomain* Domain = nullptr;
		FPCGMetadataAttribute<int32>* BoneIndex = nullptr;
		FPCGMetadataAttribute<int64>* SourceId = nullptr;
		FPCGMetadataAttribute<int32>* SourceRevision = nullptr;
		FPCGMetadataAttribute<int64>* SourceStateId = nullptr;
		FPCGMetadataAttribute<int64>* DataId = nullptr;
		FPCGMetadataAttribute<int32>* OtherBone = nullptr;
		FPCGMetadataAttribute<int32>* BoneCount = nullptr;
		FPCGMetadataAttribute<FVector>* Normal = nullptr;
		FPCGMetadataAttribute<int32>* Degree = nullptr;

		void Init(UPCGPointArrayData* Data, const UPCGGeometryCollectionSeamsSettingsBase& Settings, bool bWithOtherBone)
		{
			Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
			BoneIndex = Domain->FindOrCreateAttribute<int32>(Settings.BoneIndexAttributeName, INDEX_NONE, false, true);
			SourceId = Domain->FindOrCreateAttribute<int64>(Settings.SourceIdAttributeName, int64(0), false, true);
			SourceRevision = Domain->FindOrCreateAttribute<int32>(Settings.SourceRevisionAttributeName, INDEX_NONE, false, true);
			SourceStateId = Domain->FindOrCreateAttribute<int64>(Settings.SourceStateIdAttributeName, int64(0), false, true);
			DataId = Domain->FindOrCreateAttribute<int64>(Settings.DataIdAttributeName, int64(0), false, true);
			if (Settings.bMergeCoincidentSeams)
			{
				if (bWithOtherBone && Settings.bOutputOtherBoneIndex && !Settings.OtherBoneIndexAttributeName.IsNone())
				{
					OtherBone = Domain->FindOrCreateAttribute<int32>(Settings.OtherBoneIndexAttributeName, INDEX_NONE, false, true);
				}
				if (Settings.bOutputBoneCount && !Settings.BoneCountAttributeName.IsNone())
				{
					BoneCount = Domain->FindOrCreateAttribute<int32>(Settings.BoneCountAttributeName, 1, false, true);
				}
			}
			if (Settings.bOutputNormal && !Settings.NormalAttributeName.IsNone())
			{
				Normal = Domain->FindOrCreateAttribute<FVector>(Settings.NormalAttributeName, FVector::ZeroVector, true, true);
			}
			if (Settings.bOutputDegree && !Settings.DegreeAttributeName.IsNone())
			{
				Degree = Domain->FindOrCreateAttribute<int32>(Settings.DegreeAttributeName, 0, false, true);
			}
		}

		void Write(int64& Entry, const FSeamIdentity& Identity, int32 InBone, int32 InOtherBone, int32 InBoneCount,
			const FVector& InNormal, int32 InDegree) const
		{
			Entry = PCGInvalidEntryKey;
			Domain->InitializeOnSet(Entry);
			BoneIndex->SetValue(Entry, InBone);
			SourceId->SetValue(Entry, Identity.SourceId);
			SourceRevision->SetValue(Entry, Identity.SourceRevision);
			SourceStateId->SetValue(Entry, Identity.SourceStateId);
			DataId->SetValue(Entry, Identity.DataId);
			if (OtherBone) { OtherBone->SetValue(Entry, InOtherBone); }
			if (BoneCount) { BoneCount->SetValue(Entry, InBoneCount); }
			if (Normal) { Normal->SetValue(Entry, InNormal); }
			if (Degree) { Degree->SetValue(Entry, InDegree); }
		}
	};

	template <typename T>
	void SeamSetDataAttribute(UPCGPointArrayData* Data, FName Name, const T& Value)
	{
		if (Name.IsNone())
		{
			return;
		}
		// The value is the attribute's default, which is what an @Data read returns.
		Data->MutableMetadata()->FindOrCreateAttribute<T>(FPCGAttributeIdentifier(Name, PCGMetadataDomainID::Data), Value,
			/*bAllowsInterpolation=*/false, /*bOverrideParent=*/true, /*bOverwriteIfTypeMismatch=*/true);
	}

	/** The bones' own attributes on the points, and the collection's (plus one bone's, for a path) on @Data. */
	void SeamCopyAttributes(const UPCGGeometryCollectionData& Collection, const UPCGGeometryCollectionSeamsSettingsBase& Settings,
		TConstArrayView<int32> BonePerPoint, int32 DataBone, UPCGPointArrayData* Data, TArray<FName>& OutSkipped)
	{
		if (Settings.bCopyBoneAttributes)
		{
			PCGUtilsGeometryCollectionBones::CopyToPoints(Collection, BonePerPoint, *Data, OutSkipped);
		}
		PCGUtilsGeometryCollectionBones::CopyToDataDomain(
			Collection, Settings.bCopyBoneAttributes ? DataBone : INDEX_NONE, Data->MutableMetadata(), OutSkipped);
	}

	FQuat SeamRotation(const FVector& Tangent, const FVector& Normal)
	{
		const bool bHasTangent = !Tangent.IsNearlyZero();
		const bool bHasNormal = !Normal.IsNearlyZero();
		if (bHasTangent && bHasNormal)
		{
			return FRotationMatrix::MakeFromXZ(Tangent, Normal).ToQuat();
		}
		if (bHasTangent)
		{
			return FRotationMatrix::MakeFromX(Tangent).ToQuat();
		}
		return bHasNormal ? FRotationMatrix::MakeFromZ(Normal).ToQuat() : FQuat::Identity;
	}

	void EmitSeamPaths(FPCGContext* Context, const UPCGGeometryCollectionSeamsToPathsSettings& Settings, const FPCGTaggedData& Input,
		const UPCGGeometryCollectionData& Collection, const Seams::FGraph& Graph, TConstArrayView<int32> Degrees,
		const FSeamIdentity& Identity, TArray<FName>& OutSkipped)
	{
		TArray<Seams::FPath> Paths;
		Seams::SplitIntoPaths(Graph, Paths);

		for (int32 PathIndex = 0; PathIndex < Paths.Num(); ++PathIndex)
		{
			const Seams::FPath& Path = Paths[PathIndex];
			const int32 Num = Path.Vertices.Num();

			UPCGPointArrayData* Data = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
			Data->SetNumPoints(Num, /*bInitializeValues=*/true);
			auto Transforms = Data->GetTransformValueRange();
			auto Entries = Data->GetMetadataEntryValueRange();
			FSeamPointWriter Writer;
			Writer.Init(Data, Settings, /*bWithOtherBone=*/true);

			for (int32 Index = 0; Index < Num; ++Index)
			{
				const int32 Vertex = Path.Vertices[Index];
				const int32 Previous = Path.bClosed ? (Index + Num - 1) % Num : FMath::Max(Index - 1, 0);
				const int32 Next = Path.bClosed ? (Index + 1) % Num : FMath::Min(Index + 1, Num - 1);
				const FVector Tangent = Graph.Positions[Path.Vertices[Next]] - Graph.Positions[Path.Vertices[Previous]];
				Transforms[Index] = FTransform(SeamRotation(Tangent, Graph.Normals[Vertex]), Graph.Positions[Vertex]);
				Writer.Write(Entries[Index], Identity, Path.Bone, Path.OtherBone, Path.BoneCount, Graph.Normals[Vertex], Degrees[Vertex]);
			}

			SeamSetDataAttribute<bool>(Data, Settings.IsClosedAttributeName, Path.bClosed);
			if (Settings.bOutputSeamIndex)
			{
				SeamSetDataAttribute<int32>(Data, Settings.SeamIndexAttributeName, PathIndex);
			}
			SeamSetDataAttribute<int32>(Data, Settings.BoneIndexAttributeName, Path.Bone);
			if (Settings.bMergeCoincidentSeams)
			{
				if (Settings.bOutputOtherBoneIndex)
				{
					SeamSetDataAttribute<int32>(Data, Settings.OtherBoneIndexAttributeName, Path.OtherBone);
				}
				if (Settings.bOutputBoneCount)
				{
					SeamSetDataAttribute<int32>(Data, Settings.BoneCountAttributeName, Path.BoneCount);
				}
			}

			TArray<int32> BonePerPoint;
			BonePerPoint.Init(Path.Bone, Num);
			SeamCopyAttributes(Collection, Settings, BonePerPoint, Path.Bone, Data, OutSkipped);

			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Data = Data;
			Output.Pin = PCGGeometryCollectionSeamsConstants::PathsOutputPin;
		}
	}

	void EmitSeamCluster(FPCGContext* Context, const UPCGGeometryCollectionSeamsToClusterSettings& Settings, const FPCGTaggedData& Input,
		const UPCGGeometryCollectionData& Collection, const Seams::FGraph& Graph, TConstArrayView<int32> Degrees,
		const FSeamIdentity& Identity, TArray<FName>& OutSkipped)
	{
		using namespace PCGUtilsClusterInterop;
		const int32 NumVertices = Graph.Positions.Num();

		UPCGPointArrayData* VtxData = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		VtxData->SetNumPoints(NumVertices, /*bInitializeValues=*/true);
		{
			auto Transforms = VtxData->GetTransformValueRange();
			auto Entries = VtxData->GetMetadataEntryValueRange();
			FSeamPointWriter Writer;
			Writer.Init(VtxData, Settings, /*bWithOtherBone=*/false);
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				Transforms[Vertex] = FTransform(SeamRotation(FVector::ZeroVector, Graph.Normals[Vertex]), Graph.Positions[Vertex]);
				Writer.Write(Entries[Vertex], Identity, Graph.VertexBone[Vertex], INDEX_NONE, Graph.VertexBoneCount[Vertex],
					Graph.Normals[Vertex], Degrees[Vertex]);
			}
		}

		TArray<int32> VtxIds;
		VtxIds.Reserve(NumVertices);
		for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			VtxIds.Add(Vertex);
		}
		WriteVtxData(VtxData, VtxIds, Graph.Edges);

		TArray<FVector> EdgePositions;
		EdgePositions.Reserve(Graph.Edges.Num());
		for (const FIntPoint& Edge : Graph.Edges)
		{
			EdgePositions.Add((Graph.Positions[Edge.X] + Graph.Positions[Edge.Y]) * 0.5);
		}
		UPCGPointArrayData* EdgesData = MakeEdgesData(Context, Graph.Edges, EdgePositions);
		check(EdgesData);

		if (FPCGMetadataDomain* EdgeDomain = EdgesData->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements))
		{
			FPCGMetadataAttribute<int32>* BoneIndex = EdgeDomain->FindOrCreateAttribute<int32>(Settings.BoneIndexAttributeName, INDEX_NONE, false, true);
			FPCGMetadataAttribute<int32>* OtherBone = (Settings.bMergeCoincidentSeams && Settings.bOutputOtherBoneIndex && !Settings.OtherBoneIndexAttributeName.IsNone())
				? EdgeDomain->FindOrCreateAttribute<int32>(Settings.OtherBoneIndexAttributeName, INDEX_NONE, false, true) : nullptr;
			FPCGMetadataAttribute<int32>* BoneCount = (Settings.bMergeCoincidentSeams && Settings.bOutputBoneCount && !Settings.BoneCountAttributeName.IsNone())
				? EdgeDomain->FindOrCreateAttribute<int32>(Settings.BoneCountAttributeName, 1, false, true) : nullptr;
			FPCGMetadataAttribute<double>* Length = (Settings.bOutputEdgeLength && !Settings.EdgeLengthAttributeName.IsNone())
				? EdgeDomain->FindOrCreateAttribute<double>(Settings.EdgeLengthAttributeName, 0.0, true, true) : nullptr;

			const auto EdgeEntries = EdgesData->GetConstMetadataEntryValueRange();
			for (int32 Edge = 0; Edge < Graph.Edges.Num(); ++Edge)
			{
				const PCGMetadataEntryKey Entry = EdgeEntries[Edge];
				BoneIndex->SetValue(Entry, Graph.EdgeBone[Edge]);
				if (OtherBone) { OtherBone->SetValue(Entry, Graph.EdgeOtherBone[Edge]); }
				if (BoneCount) { BoneCount->SetValue(Entry, Graph.EdgeBoneCount[Edge]); }
				if (Length)
				{
					Length->SetValue(Entry, FVector::Dist(Graph.Positions[Graph.Edges[Edge].X], Graph.Positions[Graph.Edges[Edge].Y]));
				}
			}
		}

		SeamCopyAttributes(Collection, Settings, Graph.VertexBone, INDEX_NONE, VtxData, OutSkipped);
		SeamCopyAttributes(Collection, Settings, Graph.EdgeBone, INDEX_NONE, EdgesData, OutSkipped);

		const int64 PairId = MakePairId(VtxData);
		FPCGTaggedData& VtxOutput = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		VtxOutput.Data = VtxData;
		VtxOutput.Pin = PCGGeometryCollectionSeamsConstants::PointsOutputPin;
		TagVtx(VtxOutput, PairId);

		FPCGTaggedData& EdgesOutput = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		EdgesOutput.Data = EdgesData;
		EdgesOutput.Pin = PCGGeometryCollectionSeamsConstants::EdgesOutputPin;
		TagEdges(EdgesOutput, PairId);
	}
}

// --- Settings --------------------------------------------------------------------------------------------

TArray<FPCGPinProperties> UPCGGeometryCollectionSeamsSettingsBase::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGGeometryCollectionSeamsConstants::CollectionInputPin, FPCGGeometryCollectionDataTypeInfo::AsId(),
		/*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true).SetRequiredPin();
	Pins.Emplace(PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false,
		LOCTEXT("SelectionTooltip", "Optional. The bones whose seams are wanted; a selected cluster stands for every piece beneath "
			"it. Without it, every piece's seams are put out."));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionSeamsSettingsBase::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionSeamsElement>();
}

#if WITH_EDITOR
FText UPCGGeometryCollectionSeamsToPathsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("PathsTitle", "GC | Seams To Paths");
}

FText UPCGGeometryCollectionSeamsToPathsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("PathsTooltip",
		"Puts out the fracture seams of a Geometry Collection as paths. A seam is where a piece's original surface meets a "
		"surface a cut made, so an unfractured collection gives nothing. Each run of seam that does not branch is one "
		"path; loops are marked closed. Points face along the seam with the original surface's normal as their up axis, "
		"and carry the bone that owns the seam.");
}

FText UPCGGeometryCollectionSeamsToClusterSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("ClusterTitle", "GC | Seams To Cluster");
}

FText UPCGGeometryCollectionSeamsToClusterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("ClusterTooltip",
		"Puts out the fracture seams of a Geometry Collection as a cluster: seam points and the edges between them, in the "
		"form PCGEx reads. Use it when junctions and connectivity matter; use GC | Seams To Paths for sweeping or placing "
		"along a seam. A seam is where a piece's original surface meets a surface a cut made.");
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionSeamsToPathsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGGeometryCollectionSeamsConstants::PathsOutputPin, EPCGDataType::Point, true, true,
		LOCTEXT("PathsPinTooltip", "One point data per seam path, points in path order."));
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionSeamsToClusterSettings::OutputPinProperties() const
{
	// Plain point pins: a cluster is point data with tags and attributes, as PCGEx declares its own.
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGGeometryCollectionSeamsConstants::PointsOutputPin, EPCGDataType::Point, true, true,
		LOCTEXT("PointsPinTooltip", "The seam points (cluster vtx), one data per GC input."));
	Pins.Emplace(PCGGeometryCollectionSeamsConstants::EdgesOutputPin, EPCGDataType::Point, true, true,
		LOCTEXT("EdgesPinTooltip", "The seam edges (cluster edges), paired with the points by tag."));
	return Pins;
}

// --- Element ---------------------------------------------------------------------------------------------

bool FPCGGeometryCollectionSeamsElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGGeometryCollectionSeamsSettingsBase* Settings = Context->GetInputSettings<UPCGGeometryCollectionSeamsSettingsBase>();
	check(Settings);

	const FText NodeName = Settings->EmitsCluster() ? LOCTEXT("ClusterName", "GC | Seams To Cluster") : LOCTEXT("PathsName", "GC | Seams To Paths");

	// The identity attributes are the contract with GC | Select | Bones From Points, so each needs a name.
	const TPair<FName, FText> RequiredNames[] = {
		{Settings->BoneIndexAttributeName, LOCTEXT("BoneIndexLabel", "Bone Index Attribute Name")},
		{Settings->SourceIdAttributeName, LOCTEXT("SourceIdLabel", "Source Id Attribute Name")},
		{Settings->SourceRevisionAttributeName, LOCTEXT("SourceRevisionLabel", "Source Revision Attribute Name")},
		{Settings->SourceStateIdAttributeName, LOCTEXT("SourceStateIdLabel", "Source State Id Attribute Name")},
		{Settings->DataIdAttributeName, LOCTEXT("DataIdLabel", "Data Id Attribute Name")}};
	bool bNamesValid = true;
	for (const TPair<FName, FText>& Required : RequiredNames)
	{
		if (Required.Key.IsNone())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingName", "{0}: {1} is None; it is always written and needs a name."),
				NodeName, Required.Value), Context);
			bNamesValid = false;
		}
	}
	if (!bNamesValid)
	{
		return true;
	}

	const FTransform LocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		Context, /*MeshData=*/nullptr, Settings->bOutputToWorldSpace);

	Seams::FOptions Options;
	Options.WeldTolerance = Settings->WeldTolerance;
	Options.bVisibleFacesOnly = Settings->bVisibleFacesOnly;
	Options.bMergeCoincident = Settings->bMergeCoincidentSeams;
	Options.MergeTolerance = Settings->MergeTolerance;

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGGeometryCollectionSeamsConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* CollectionData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!CollectionData || !CollectionData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidInput", "{0}: GC input {1} has no valid Geometry Collection; it was skipped."),
				NodeName, FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *CollectionData, DataIndex))
		{
			continue;
		}
		const FGeometryCollection& Collection = CollectionData->GetCollection();

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*CollectionData, Collection);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
				EvaluationContext, /*bRequired=*/false, Selection, bHasSelection))
			{
				continue;
			}
		}

		// The pieces to read, each once, in bone order. A selected cluster stands for the pieces beneath it.
		TArray<int32> Pieces;
		if (bHasSelection)
		{
			TSet<int32> Unique;
			for (const int32 Bone : Selection.AsArrayValidated(Collection))
			{
				TArray<int32> Under;
				PCGUtilsGeometryCollectionHierarchy::GatherPiecesUnder(Collection, Bone, Under);
				Unique.Append(Under);
			}
			Pieces = Unique.Array();
			Pieces.Sort();
		}
		else
		{
			PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
		}

		TArray<FTransform> GlobalTransforms;
		PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Collection, GlobalTransforms);

		Seams::FGraph Graph;
		Seams::Build(Collection, Pieces, GlobalTransforms, Options, Graph);
		UE_LOG(LogPCGUtilsGeometryCollection, Verbose, TEXT("GC Seams: GC input %d, %d piece(s), %d seam point(s), %d seam edge(s)"),
			DataIndex, Pieces.Num(), Graph.Positions.Num(), Graph.Edges.Num());
		if (Graph.IsEmpty())
		{
			// No cut surface next to an original one: an unfractured collection, or pieces from inside it. Nothing to put out.
			continue;
		}

		for (FVector& Position : Graph.Positions)
		{
			Position = LocalToWorld.TransformPosition(Position);
		}
		for (FVector& Normal : Graph.Normals)
		{
			Normal = PCGUtilsDynMeshSpaceHelpers::TransformNormalToWorld(LocalToWorld, Normal).GetSafeNormal();
		}

		TArray<int32> Degrees;
		Degrees.Init(0, Graph.Positions.Num());
		for (const FIntPoint& Edge : Graph.Edges)
		{
			++Degrees[Edge.X];
			++Degrees[Edge.Y];
		}

		FSeamIdentity Identity;
		Identity.SourceId = PCGUtilsGeometryCollectionIdentity::FoldGuid(CollectionData->GetCollectionId());
		Identity.SourceRevision = CollectionData->GetRevision();
		Identity.SourceStateId = PCGUtilsGeometryCollectionIdentity::FoldGuid(CollectionData->GetStateId());
		Identity.DataId = CollectionData->GetDataId();

		TArray<FName> Skipped;
		if (const UPCGGeometryCollectionSeamsToClusterSettings* ClusterSettings = Cast<UPCGGeometryCollectionSeamsToClusterSettings>(Settings))
		{
			EmitSeamCluster(Context, *ClusterSettings, Input, *CollectionData, Graph, Degrees, Identity, Skipped);
		}
		else if (const UPCGGeometryCollectionSeamsToPathsSettings* PathSettings = Cast<UPCGGeometryCollectionSeamsToPathsSettings>(Settings))
		{
			EmitSeamPaths(Context, *PathSettings, Input, *CollectionData, Graph, Degrees, Identity, Skipped);
		}
		PCGUtilsGeometryCollectionBones::WarnSkippedAttributes(Context, DataIndex, Skipped);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
