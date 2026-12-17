// Copyright Max Harris

#include "Elements/Fracture/PCGFractureGeometryCollection.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Elements/Fracture/PCGUtilsFractureGrout.h"
#include "Factories/PCGUtilsFractureBoneAttributes.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "Factories/PCGUtilsFractureProvider.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionFaceLayers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePaint.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/Facades/CollectionTransformSelectionFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsFracture.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGFractureGC"

namespace
{
	/**
	 * The default fracture target when no Selection is connected: everything.
	 *
	 * Deliberately not "geometry-bearing leaf bones computed here". Every FFractureEngineFracturing entry
	 * point already narrows a selection to leaves internally (ConvertToLeafSelection + AsArrayValidated), and
	 * Epic's own Voronoi node passes SelectAll for exactly this reason. Duplicating the hierarchy logic would
	 * add a second place for it to be wrong, and would be incorrect for a future operation that legitimately
	 * targets clusters.
	 */
	void SelectAllBones(const FGeometryCollection& InCollection, FDataflowTransformSelection& OutSelection)
	{
		const FManagedArrayCollection& AsManagedArray = static_cast<const FManagedArrayCollection&>(InCollection);
		GeometryCollection::Facades::FCollectionTransformSelectionFacade SelectionFacade(AsManagedArray);

		OutSelection.InitializeFromCollection(AsManagedArray, false);
		OutSelection.SetFromArray(SelectionFacade.SelectAll());
	}
}

#if WITH_EDITOR
FText UPCGFractureGeometryCollectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Fracture");
}

FText UPCGFractureGeometryCollectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Runs the connected Fracture operations against a copy of the incoming Geometry Collection. Connect a "
		"Selection to restrict which bones are fractured; with nothing connected, every bone is targeted and "
		"the fracture backend narrows that to leaves. Several Fracture operations on the pin run in order.");
}
#endif

TArray<FPCGPinProperties> UPCGFractureGeometryCollectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGFractureGeometryCollectionConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();

	// Multi-connection: the shared factory resolver already de-duplicates and priority-orders, so ordered
	// multi-operation fracture chains cost nothing extra here.
	Pins.Emplace_GetRef(
		PCGUtilsFractureFactoryConstants::FracturesInputPin,
		FPCGUtilsFractureFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();

	Pins.Add(FPCGPinProperties(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false));
	return Pins;
}

TArray<FPCGPinProperties> UPCGFractureGeometryCollectionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGFractureGeometryCollectionConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	if (bOutputResultSelector)
	{
		Pins.Add(FPCGPinProperties(
			PCGUtilsFractureProviderConstants::ResultOutputPin,
			FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), true, true));
	}
	return Pins;
}

FPCGElementPtr UPCGFractureGeometryCollectionSettings::CreateElement() const
{
	return MakeShared<FPCGFractureGeometryCollectionElement>();
}

bool FPCGFractureGeometryCollectionElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGFractureGeometryCollectionSettings* Settings = Context->GetInputSettings<UPCGFractureGeometryCollectionSettings>();
	check(Settings);

	const FName CutLayerName = Settings->bNameInteriorFaces ? Settings->InteriorFacesLayerName : NAME_None;
	if (Settings->bNameInteriorFaces && CutLayerName.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("CutLayerNone",
			"GC | Fracture: Name Interior Faces is on but Interior Faces Layer Name is None. Give the layer a name."), Context);
		return true;
	}
	if (PCGUtilsGeometryCollectionFaceLayers::IsReservedName(CutLayerName))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CutLayerReserved",
			"GC | Fracture: Interior Faces Layer Name is '{0}', which GC | To DynMesh writes from the GC's own flags for every cut. Use another name."),
			FText::FromName(CutLayerName)), Context);
		return true;
	}

	TArray<TObjectPtr<const UPCGUtilsFractureFactoryData>> FractureOperations;
	if (!PCGUtilsGeometryCollectionFactories::GetInputFactories<UPCGUtilsFractureFactoryData>(
		Context, PCGUtilsFractureFactoryConstants::FracturesInputPin, FractureOperations,
		PCGUtilsFractureFactories::GetFractureFactoryTypes(), /*bRequired=*/true))
	{
		return true;
	}

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGFractureGeometryCollectionConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidInput", "Fracture GC skipped an input with no valid Geometry Collection."),
				Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		if (InputData->NumTransforms() == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("EmptyCollection", "Fracture GC received an empty Geometry Collection."), Context);
			continue;
		}

		// Work on a private copy. The input is never touched, so any other consumer of it is unaffected.
		TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();
		const int32 BonesBefore = Collection->NumElements(FGeometryCollection::TransformGroup);
		TSet<FGuid> BonesBeforeIds;
		if (Settings->bOutputResultSelector)
		{
			PCGUtilsGeometryCollectionIdentity::EnsureBoneIds(*Collection);
			for (int32 Bone = 0; Bone < BonesBefore; ++Bone)
			{
				BonesBeforeIds.Add(PCGUtilsGeometryCollectionIdentity::GetBoneId(*Collection, Bone));
			}
		}

		FDataflowTransformSelection TargetBones;
		bool bHasAuthoredSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, *Collection);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, EvaluationContext,
				/*bRequired=*/false, TargetBones, bHasAuthoredSelection))
			{
				// The selector already logged; failing the whole input is safer than fracturing the wrong bones.
				continue;
			}
		}

		if (!bHasAuthoredSelection)
		{
			SelectAllBones(*Collection, TargetBones);
		}
		else if (!TargetBones.AnySelected())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("EmptySelection", "Fracture GC's Selection resolved to zero bones; nothing to fracture."),
				Context);
			continue;
		}

		FPCGUtilsFractureBoneRecorder BoneRecorder;
		BoneRecorder.Begin(*Collection, FractureOperations);

		int32 NumApplied = 0;
		FPCGUtilsGeometryCollectionMutationResult Mutation;
		for (int32 OperationIndex = 0; OperationIndex < FractureOperations.Num(); ++OperationIndex)
		{
			const UPCGUtilsFractureFactoryData* Operation = FractureOperations[OperationIndex];

			// Every fracture reindexes and grows the transform group, so a selection authored against the
			// previous state cannot address the new one. Rather than silently applying stale bits, fall back
			// to the whole (new) collection for subsequent operations and say so.
			if (TargetBones.Num() != Collection->NumElements(FGeometryCollection::TransformGroup))
			{
				if (bHasAuthoredSelection)
				{
					PCGLog::LogWarningOnGraph(FText::Format(
						LOCTEXT("SelectionInvalidatedByFracture",
							"Fracture GC: the authored Selection no longer matches the collection after the "
							"previous operation, so operation {0} targets the whole collection instead."),
						FText::AsNumber(OperationIndex + 1)), Context);
				}
				SelectAllBones(*Collection, TargetBones);
			}

			const int32 FirstNewBone = Collection->NumElements(FGeometryCollection::TransformGroup);
			FPCGUtilsFractureCutRecord Cut;
			if (!Operation->BoneAttributes.IsEmpty())
			{
				Operation->DescribeCut(*Collection, TargetBones, Cut);
			}
			FPCGUtilsGeometryCollectionMutationResult OperationMutation;
			FPCGUtilsGeometryCollectionFaceLayerCarrier FaceLayers;
			FaceLayers.Begin(*Collection, CutLayerName);
			const bool bFractured = Operation->Fracture(*Collection, TargetBones, Context, OperationMutation);
			FaceLayers.End(*Collection, FirstNewBone, Operation->GetForcedInteriorMaterial());
			if (bFractured)
			{
				if (!Operation->LabelsGrout())
				{
					PCGUtilsFractureGrout::Inherit(*Collection, FirstNewBone);
				}
				PCGUtilsGeometryCollectionBonePaint::InheritDensity(*Collection, FirstNewBone);
				BoneRecorder.Record(*Operation, OperationIndex, *Collection, FirstNewBone, Cut, Context);
				Mutation.Accumulate(OperationMutation);
				++NumApplied;
			}
		}

		if (NumApplied == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("NoOperationSucceeded", "Fracture GC applied no fracture operations successfully."),
				Context);
			continue;
		}

		int32 NumRetaggedFaces = 0;
		if (Settings->bOverrideInternalMaterial)
		{
			NumRetaggedFaces =
				PCGUtilsGeometryCollectionHelpers::SetInternalFaceMaterialID(*Collection, Settings->InternalMaterialID);
			Mutation.bGeometryChanged = true;
		}

		const int32 BonesAfter = Collection->NumElements(FGeometryCollection::TransformGroup);

		// A revision, not a new lineage: same CollectionId, Revision + 1, fresh StateId. Any bone selection
		// authored against the input is now correctly rejected by Select Bones From Points. The publisher also
		// regenerates Level (the cutters leave it stale), assigns ids to the new bones, and - unless the user
		// asked to keep it - discards the hidden pre-fracture geometry the cutters leave behind.
		FPCGUtilsGeometryCollectionPublishOptions PublishOptions;
		PublishOptions.bCompactHiddenGeometry = !Settings->bKeepHiddenSourceGeometry;

		UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(
			Context, InputData, Collection, Mutation, PublishOptions);
		if (!OutputData)
		{
			continue;
		}

		BoneRecorder.Write(*OutputData, DataIndex, Context);

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGFractureGeometryCollectionConstants::CollectionOutputPin;

		if (Settings->bOutputResultSelector)
		{
			UPCGUtilsFractureResultSelectionFactoryData* ResultSelector =
				FPCGContext::NewObject_AnyThread<UPCGUtilsFractureResultSelectionFactoryData>(Context);
			ResultSelector->CollectionId = OutputData->GetCollectionId();
			const FGeometryCollection& PublishedCollection = OutputData->GetCollection();
			for (int32 Bone = 0; Bone < OutputData->NumTransforms(); ++Bone)
			{
				const FGuid BoneId = PCGUtilsGeometryCollectionIdentity::GetBoneId(PublishedCollection, Bone);
				if (BoneId.IsValid() && !BonesBeforeIds.Contains(BoneId))
				{
					ResultSelector->BoneIds.Add(BoneId);
				}
			}

			FPCGTaggedData& ResultOutput = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			ResultOutput.Data = ResultSelector;
			ResultOutput.Pin = PCGUtilsFractureProviderConstants::ResultOutputPin;
		}

		UE_LOG(LogPCGUtilsFracture, Log,
			TEXT("Fracture GC: %d operation(s), target bones: %d, bones %d -> %d%s. Result %s (revision %d)"),
			NumApplied,
			TargetBones.NumSelected(),
			BonesBefore,
			BonesAfter,
			Settings->bOverrideInternalMaterial
				? *FString::Printf(TEXT(", internal faces retagged: %d"), NumRetaggedFaces) : TEXT(""),
			*PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection),
			OutputData->GetRevision());
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
