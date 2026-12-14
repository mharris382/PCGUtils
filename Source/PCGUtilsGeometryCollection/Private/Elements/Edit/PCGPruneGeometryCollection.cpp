// Copyright Max Harris

#include "Elements/Edit/PCGPruneGeometryCollection.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FractureEngineEdit.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGPruneGC"

#if WITH_EDITOR
FText UPCGPruneGeometryCollectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Prune");
}

FText UPCGPruneGeometryCollectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Removes the selected bones and all their children from the Geometry Collection, cleaning up any "
		"clusters left empty. The geometry is genuinely deleted from the collection, so converting back to "
		"DynMesh yields a real cavity with the fracture-generated interior surfaces intact. Root bones are "
		"never deleted.");
}
#endif

TArray<FPCGPinProperties> UPCGPruneGeometryCollectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGPruneGeometryCollectionConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	Pins.Emplace_GetRef(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false)
		.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGPruneGeometryCollectionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGPruneGeometryCollectionConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGPruneGeometryCollectionSettings::CreateElement() const
{
	return MakeShared<FPCGPruneGeometryCollectionElement>();
}

bool FPCGPruneGeometryCollectionElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGPruneGeometryCollectionSettings* Settings = Context->GetInputSettings<UPCGPruneGeometryCollectionSettings>();
	check(Settings);

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGPruneGeometryCollectionConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidInput", "Prune GC skipped an input with no valid Geometry Collection."), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		if (InputData->NumTransforms() == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("EmptyCollection", "Prune GC received an empty Geometry Collection."), Context);
			continue;
		}

		TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();
		const int32 BonesBefore = Collection->NumElements(FGeometryCollection::TransformGroup);

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, *Collection);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, EvaluationContext,
				/*bRequired=*/true, Selection, bHasSelection) || !bHasSelection)
			{
				continue;
			}
		}

		if (Settings->bInvertSelection)
		{
			Selection.Invert();
		}

		if (!Selection.AnySelected())
		{
			// An empty, valid selection is a successful no-op. Preserve object identity and revision so downstream
			// selection data remains tied to exactly the state it was authored against.
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = PCGPruneGeometryCollectionConstants::CollectionOutputPin;
			continue;
		}

		TArray<int32> BoneIndices = Selection.AsArrayValidated(*Collection);
		const int32 NumRequested = BoneIndices.Num();

		// Mirrors FPruneInCollectionDataflowNode::Evaluate. DeleteBranch does the whole job: it drops root
		// nodes from the request, sanitizes, recursively gathers children, calls
		// FGeometryCollection::RemoveElements (which cascades to the geometry/faces/vertices groups and fixes
		// up every dependent index), removes dangling clusters, and invalidates Proximity.
		FFractureEngineEdit::DeleteBranch(*Collection, BoneIndices);

		const int32 BonesAfter = Collection->NumElements(FGeometryCollection::TransformGroup);
		const int32 NumRemoved = BonesBefore - BonesAfter;

		if (NumRemoved == 0)
		{
			// Epic's node is silent here. The overwhelmingly common cause is selecting only root bones, which
			// DeleteBranch refuses to delete - worth saying out loud rather than returning an unchanged result.
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("NothingPruned",
					"Prune GC removed no bones from a selection of {0}. Root bones are never deleted; select "
					"the geometry-bearing child bones instead."),
				FText::AsNumber(NumRequested)), Context);
		}

		if (BonesAfter > 0 && Collection->NumElements(FGeometryCollection::GeometryGroup) == 0)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("AllGeometryPruned",
					"Prune GC removed every geometry-bearing bone; the result has no geometry left."), Context);
		}

		// Prune reindexes every bone, so this must be a new state - otherwise a selection authored against the
		// pre-prune collection would silently address different pieces. DeleteBranch also removes transforms
		// and collapses emptied clusters, so Level and the material sections both need rebuilding, which the
		// publisher does for a structural mutation.
		UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(
			Context, InputData, Collection, FPCGUtilsGeometryCollectionMutationResult::Structural());
		if (!OutputData)
		{
			continue;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGPruneGeometryCollectionConstants::CollectionOutputPin;

		UE_LOG(LogPCGUtilsGeometryCollection, Log,
			TEXT("Prune GC: selected %d, pruned %d, remaining %d. Result %s (revision %d)"),
			NumRequested, NumRemoved, BonesAfter,
			*PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection), OutputData->GetRevision());
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
