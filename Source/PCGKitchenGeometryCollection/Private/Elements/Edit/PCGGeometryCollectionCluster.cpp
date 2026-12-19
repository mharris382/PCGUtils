// Copyright Max Harris

#include "Elements/Edit/PCGGeometryCollectionCluster.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FractureEngineClustering.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionUtility.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGeometryCollectionCluster"

namespace PCGGeometryCollectionClusterPrivate
{
	using EOperation = EPCGGeometryCollectionClusterOperation;

	/** Preset index -> operation. Indices are saved in graphs: append, never reorder. */
	const EOperation PresetOperations[] =
	{
		EOperation::Auto,
		EOperation::ClusterSelected,
		EOperation::Merge,
		EOperation::Magnet,
		EOperation::Flatten,
		EOperation::Uncluster,
		EOperation::MoveUp,
	};

	FText OperationName(EOperation InOperation)
	{
		const UEnum* Enum = StaticEnum<EOperation>();
		return Enum ? Enum->GetDisplayNameTextByValue(static_cast<int64>(InOperation)) : FText::GetEmpty();
	}

	/** Each target bone, or its parent cluster when it is not a cluster: what Fracture Mode does before Auto Cluster. */
	TArray<int32> ToClusters(const FGeometryCollection& InCollection, const TArray<int32>& InBones)
	{
		TArray<int32> Result;
		for (const int32 Bone : InBones)
		{
			int32 Cluster = Bone;
			while (Cluster != INDEX_NONE && !PCGUtilsGeometryCollectionHierarchy::IsCluster(InCollection, Cluster))
			{
				Cluster = InCollection.Parent[Cluster];
			}
			if (Cluster != INDEX_NONE)
			{
				Result.AddUnique(Cluster);
			}
		}
		return Result;
	}

	TArray<int32> OnlyClusters(const FGeometryCollection& InCollection, const TArray<int32>& InBones)
	{
		TArray<int32> Result;
		for (const int32 Bone : InBones)
		{
			if (PCGUtilsGeometryCollectionHierarchy::IsCluster(InCollection, Bone))
			{
				Result.AddUnique(Bone);
			}
		}
		return Result;
	}

	/** Auto Cluster with no Selection: as if every piece were selected in Fracture Mode, i.e. each piece's parent cluster. */
	TArray<int32> ParentsOfPieces(const FGeometryCollection& InCollection)
	{
		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(InCollection, Pieces);
		return ToClusters(InCollection, Pieces);
	}

	/** UFractureToolUncluster: the selection as clusters (a piece stands for its parent), roots dropped. */
	TArray<int32> UnclusterTargets(const FGeometryCollection& InCollection, const TArray<int32>& InBones)
	{
		TArray<int32> Result = ToClusters(InCollection, InBones);
		Result.RemoveAll([&InCollection](int32 Bone) { return PCGUtilsGeometryCollectionHierarchy::IsRoot(InCollection, Bone); });
		return Result;
	}

	/**
	 * UFractureToolMoveUp: embedded geometry stands for its parent, and a bone whose ancestor is also selected is
	 * dropped (moving the ancestor moves it).
	 */
	TArray<int32> MoveUpTargets(const FGeometryCollection& InCollection, const TArray<int32>& InBones)
	{
		TSet<int32> Set;
		for (const int32 Bone : InBones)
		{
			const bool bEmbedded = PCGUtilsGeometryCollectionHierarchy::IsEmbedded(InCollection, Bone);
			const int32 Target = bEmbedded ? InCollection.Parent[Bone] : Bone;
			if (Target != INDEX_NONE)
			{
				Set.Add(Target);
			}
		}
		TArray<int32> Result;
		for (const int32 Bone : Set)
		{
			bool bAncestorSelected = false;
			for (int32 Parent = InCollection.Parent[Bone]; Parent != INDEX_NONE && !bAncestorSelected; Parent = InCollection.Parent[Parent])
			{
				bAncestorSelected = Set.Contains(Parent);
			}
			if (!bAncestorSelected)
			{
				Result.Add(Bone);
			}
		}
		Result.Sort();
		return Result;
	}

	TArray<int32> Roots(const FGeometryCollection& InCollection)
	{
		TArray<int32> Result;
		FGeometryCollectionClusteringUtility::GetRootBones(&InCollection, Result);
		return Result;
	}

	void RunAuto(const UPCGGeometryCollectionClusterSettings& InSettings, FGeometryCollection& InOutCollection, const TArray<int32>& InTargets)
	{
		const bool bGrid = InSettings.ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::ByGrid;
		for (const int32 Cluster : InTargets)
		{
			// The same call and the same argument rules as UFractureToolAutoCluster::Execute.
			FFractureEngineClustering::AutoCluster(InOutCollection, Cluster,
				static_cast<EFractureEngineClusterSizeMethod>(InSettings.ClusterSizeMethod),
				static_cast<uint32>(FMath::Max(1, InSettings.SiteCount)),
				InSettings.SiteCountFraction,
				InSettings.SiteSize,
				InSettings.bEnforceConnectivity,
				InSettings.bAvoidIsolated,
				InSettings.bEnforceSiteParameters,
				FMath::Max(1, InSettings.Grid.X), FMath::Max(1, InSettings.Grid.Y), FMath::Max(1, InSettings.Grid.Z),
				InSettings.MinimumSize,
				bGrid ? FMath::Max(0, InSettings.DriftIterations) : 500,
				InSettings.bPreferConvexity && !bGrid,
				static_cast<float>(InSettings.ConcavityTolerance));
		}
	}

	void RunFlatten(FGeometryCollection& InOutCollection, const TArray<int32>& InTargets)
	{
		// UFractureToolFlattenAll::Execute: every leaf piece straight under the cluster, then drop emptied clusters.
		for (const int32 Cluster : InTargets)
		{
			TArray<int32> Leaves;
			FGeometryCollectionClusteringUtility::GetLeafBones(&InOutCollection, Cluster, true, Leaves);
			FGeometryCollectionClusteringUtility::ClusterBonesUnderExistingNode(&InOutCollection, Cluster, Leaves);
		}
		FGeometryCollectionClusteringUtility::RemoveDanglingClusters(&InOutCollection);
	}
}

#if WITH_EDITOR
FText UPCGGeometryCollectionClusterSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Cluster");
}

FText UPCGGeometryCollectionClusterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Fracture Mode's cluster tools: Auto Cluster, Cluster Selected, Merge, Magnet, Flatten, Uncluster and Move Up "
		"A Level. Each calls the same engine function as the Fracture Mode button, so the hierarchy is the one the "
		"editor would make. Only the hierarchy changes; no piece moves.\n\n"
		"With the Selection pin empty, Auto Cluster groups every piece (each piece's parent cluster is split up) and "
		"Flatten flattens every root; the other operations need a Selection.");
}

FString UPCGGeometryCollectionClusterSettings::GetAdditionalTitleInformation() const
{
	FString Info = PCGGeometryCollectionClusterPrivate::OperationName(Operation).ToString();
	if (Operation == EPCGGeometryCollectionClusterOperation::Auto)
	{
		switch (ClusterSizeMethod)
		{
		case EPCGGeometryCollectionClusterSizeMethod::ByNumber:
			Info += FString::Printf(TEXT(": %d"), SiteCount);
			break;
		case EPCGGeometryCollectionClusterSizeMethod::ByGrid:
			Info += FString::Printf(TEXT(": %dx%dx%d"), Grid.X, Grid.Y, Grid.Z);
			break;
		default:
			break;
		}
	}
	else if (Operation == EPCGGeometryCollectionClusterOperation::Magnet && MagnetIterations != 1)
	{
		Info += FString::Printf(TEXT(" x%d"), MagnetIterations);
	}
	return Info;
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGGeometryCollectionClusterSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		FPCGPreConfiguredSettingsInfo(0, LOCTEXT("AutoTitle", "GC | Auto Cluster")),
		FPCGPreConfiguredSettingsInfo(1, LOCTEXT("ClusterTitle", "GC | Cluster")),
		FPCGPreConfiguredSettingsInfo(2, LOCTEXT("MergeTitle", "GC | Merge Clusters")),
		FPCGPreConfiguredSettingsInfo(3, LOCTEXT("MagnetTitle", "GC | Cluster Magnet")),
		FPCGPreConfiguredSettingsInfo(4, LOCTEXT("FlattenTitle", "GC | Flatten")),
		FPCGPreConfiguredSettingsInfo(5, LOCTEXT("UnclusterTitle", "GC | Uncluster")),
		FPCGPreConfiguredSettingsInfo(6, LOCTEXT("MoveUpTitle", "GC | Move Up A Level")),
	});
}

void UPCGGeometryCollectionClusterSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	using namespace PCGGeometryCollectionClusterPrivate;
	if (ensureMsgf(PreconfiguredInfo.PreconfiguredIndex >= 0 && PreconfiguredInfo.PreconfiguredIndex < UE_ARRAY_COUNT(PresetOperations),
		TEXT("Unknown GC | Cluster preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex))
	{
		Operation = PresetOperations[PreconfiguredInfo.PreconfiguredIndex];
	}
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionClusterSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionClusterConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	FPCGPinProperties& SelectionPin = Pins.Emplace_GetRef(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true);
#if WITH_EDITORONLY_DATA
	SelectionPin.Tooltip = LOCTEXT("SelectionPinTooltip",
		"The bones to work on. Optional for Auto Cluster (every piece when empty) and Flatten (every root when empty); required by every other operation.");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionClusterSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGGeometryCollectionClusterConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionClusterSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionClusterElement>();
}

bool FPCGGeometryCollectionClusterElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGGeometryCollectionClusterPrivate;

	check(Context);
	const UPCGGeometryCollectionClusterSettings* Settings = Context->GetInputSettings<UPCGGeometryCollectionClusterSettings>();
	check(Settings);

	const EOperation Operation = Settings->Operation;
	const FText OperationText = OperationName(Operation);

	auto PassThrough = [Context](const FPCGTaggedData& Input)
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Pin = PCGGeometryCollectionClusterConstants::CollectionOutputPin;
	};

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGGeometryCollectionClusterConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("InvalidInput", "GC | Cluster skipped GC input {0}: it holds no Geometry Collection."),
				FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}
		if (InputData->NumTransforms() == 0)
		{
			PassThrough(Input);
			continue;
		}

		TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, *Collection);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, EvaluationContext,
				/*bRequired=*/false, Selection, bHasSelection))
			{
				continue;
			}
		}

		if (!bHasSelection && !Settings->WorksWithoutSelection())
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("SelectionRequired",
					"GC | Cluster ({0}) needs bones to work on, and the Selection pin is empty. Connect a GC selector; "
					"only Auto Cluster and Flatten run on the whole collection without one."),
				OperationText), Context);
			continue;
		}

		const TArray<int32> Selected = bHasSelection ? Selection.AsArrayValidated(*Collection) : TArray<int32>();
		if (bHasSelection && Selected.IsEmpty())
		{
			// An empty, valid selection is a successful no-op, as in GC | Prune.
			PassThrough(Input);
			continue;
		}

		const int32 BonesBefore = Collection->NumElements(FGeometryCollection::TransformGroup);
		const TArray<int32> ParentsBefore(Collection->Parent.GetConstArray());
		const int32 NumRequested = bHasSelection ? Selected.Num() : 0;

		switch (Operation)
		{
		case EOperation::Auto:
			RunAuto(*Settings, *Collection, bHasSelection ? ToClusters(*Collection, Selected) : ParentsOfPieces(*Collection));
			break;
		case EOperation::ClusterSelected:
		{
			TArray<int32> Bones = Selected;
			FFractureEngineClustering::ClusterSelected(*Collection, Bones);
			break;
		}
		case EOperation::Merge:
		{
			TArray<int32> Bones = Selected;
			FFractureEngineClustering::MergeSelectedClusters(*Collection, Bones);
			break;
		}
		case EOperation::Magnet:
		{
			TArray<int32> Bones = Selected;
			FFractureEngineClustering::ClusterMagnet(*Collection, Bones, FMath::Max(1, Settings->MagnetIterations));
			break;
		}
		case EOperation::Flatten:
			RunFlatten(*Collection, bHasSelection ? OnlyClusters(*Collection, Selected) : Roots(*Collection));
			break;
		case EOperation::Uncluster:
		{
			TArray<int32> Clusters = UnclusterTargets(*Collection, Selected);
			FGeometryCollectionClusteringUtility::CollapseHierarchyOneLevel(&Collection.Get(), Clusters);
			FGeometryCollectionClusteringUtility::RemoveDanglingClusters(&Collection.Get());
			break;
		}
		case EOperation::MoveUp:
			FGeometryCollectionClusteringUtility::MoveUpOneHierarchyLevel(&Collection.Get(), MoveUpTargets(*Collection, Selected));
			FGeometryCollectionClusteringUtility::RemoveDanglingClusters(&Collection.Get());
			break;
		}

		const int32 BonesAfter = Collection->NumElements(FGeometryCollection::TransformGroup);
		const bool bChanged = BonesAfter != BonesBefore
			|| TArray<int32>(Collection->Parent.GetConstArray()) != ParentsBefore;
		if (!bChanged)
		{
			// Every operation has inputs it leaves alone (a root, a lone piece, a single child); say so rather than
			// handing back an unchanged collection as if it worked.
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("NothingChanged",
					"GC | Cluster ({0}) left GC input {1} unchanged{2}. Root bones cannot be clustered, merged or moved, "
					"a cluster with one child has nothing to group, and Uncluster and Flatten act on clusters only."),
				OperationText, FText::AsNumber(DataIndex),
				bHasSelection ? FText::Format(LOCTEXT("FromSelection", " (selection of {0} bones)"), FText::AsNumber(NumRequested)) : FText::GetEmpty()),
				Context);
			PassThrough(Input);
			continue;
		}

		// Fracture Mode gives new bones engine GUIDs; follow it only where the collection already carries them,
		// since new GUIDs are random and would make the output differ run to run.
		if (BonesAfter > BonesBefore && Collection->HasAttribute("GUID", FTransformCollection::TransformGroup))
		{
			GeometryCollection::GenerateTemporaryGuids(&Collection.Get(), BonesBefore, true);
		}

		// New clusters are appended and emptied ones removed, so indices can shift; child transforms are
		// re-expressed under their new parents. Report everything rather than under-report.
		UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(
			Context, InputData, Collection, FPCGUtilsGeometryCollectionMutationResult::Everything());
		if (!OutputData)
		{
			continue;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionClusterConstants::CollectionOutputPin;

		UE_LOG(LogPCGUtilsGeometryCollection, Log, TEXT("GC | Cluster (%s): %d -> %d bones. Result %s (revision %d)"),
			*OperationText.ToString(), BonesBefore, BonesAfter,
			*PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection), OutputData->GetRevision());
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
