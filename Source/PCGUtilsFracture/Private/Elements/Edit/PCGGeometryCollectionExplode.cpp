// Copyright Max Harris

#include "Elements/Edit/PCGGeometryCollectionExplode.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionTransforms.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsFracture.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCExplode"

namespace PCGGeometryCollectionExplodeLocal
{
	/**
	 * Each bone's centre in collection space, as Fracture Mode computes it for its explode view
	 * (FFractureEngineFracturing::GenerateExplodedViewAttribute): a piece uses the centre of its bounds under its
	 * global transform, an embedded bone its parent's centre, a cluster the mean of its children's centres.
	 * OutValid is false for a bone with nothing beneath it to take a centre from.
	 */
	void ComputeBoneCenters(const FGeometryCollection& Collection, const TArray<FTransform>& Globals,
		TArray<FVector>& OutCenters, TArray<bool>& OutValid)
	{
		using namespace PCGUtilsGeometryCollectionHierarchy;
		const int32 NumBones = Collection.NumElements(FGeometryCollection::TransformGroup);
		OutCenters.Init(FVector::ZeroVector, NumBones);
		OutValid.Init(false, NumBones);

		TArray<TArray<int32>> Children;
		Children.SetNum(NumBones);
		TArray<int32> Order;
		Order.Reserve(NumBones);
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const int32 Parent = GetParent(Collection, Bone);
			if (Children.IsValidIndex(Parent))
			{
				Children[Parent].Add(Bone);
			}
			Order.Add(Bone);
		}
		// Deepest first, so a cluster's children are known before it.
		Order.Sort([&Collection](int32 A, int32 B) { return GetLevel(Collection, A) > GetLevel(Collection, B); });

		for (const int32 Bone : Order)
		{
			if (IsEmbedded(Collection, Bone))
			{
				continue;
			}
			if (IsPiece(Collection, Bone))
			{
				const FBox Local = PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(Collection, Bone);
				if (Local.IsValid && Globals.IsValidIndex(Bone))
				{
					OutCenters[Bone] = Globals[Bone].TransformPosition(Local.GetCenter());
					OutValid[Bone] = true;
				}
				continue;
			}
			FVector Sum = FVector::ZeroVector;
			int32 Count = 0;
			for (const int32 Child : Children[Bone])
			{
				if (OutValid[Child])
				{
					Sum += OutCenters[Child];
					++Count;
				}
			}
			if (Count > 0)
			{
				OutCenters[Bone] = Sum / Count;
				OutValid[Bone] = true;
			}
		}

		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			if (IsEmbedded(Collection, Bone))
			{
				const int32 Parent = GetParent(Collection, Bone);
				if (OutValid.IsValidIndex(Parent) && OutValid[Parent])
				{
					OutCenters[Bone] = OutCenters[Parent];
					OutValid[Bone] = true;
				}
			}
		}
	}

	bool IsSelfOrAncestorSelected(const FGeometryCollection& Collection, const TSet<int32>& Selected, int32 Bone)
	{
		for (int32 Walk = Bone, Guard = 0; Walk != INDEX_NONE && Guard < 4096; ++Guard)
		{
			if (Selected.Contains(Walk))
			{
				return true;
			}
			Walk = PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, Walk);
		}
		return false;
	}
}

#if WITH_EDITOR
FText UPCGGeometryCollectionExplodeSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Explode");
}

FText UPCGGeometryCollectionExplodeSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Pushes pieces away from a centre like Fracture Mode's Explode slider, by changing the bones' real "
		"transforms. Each moving bone is offset by (its centre - Center) x Amount x Axis Scale. Amount can be a "
		"constant, a Bones attribute (one value per bone) or an @Data attribute. A Selection limits which bones "
		"move. All attributes and tags are kept; amount 0 changes nothing.");
}

TArray<FPCGSettingsOverridableParam> UPCGGeometryCollectionExplodeSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}

FString UPCGGeometryCollectionExplodeSettings::GetAdditionalTitleInformation() const
{
	FString AmountText = Amount.IsConstant()
		? FString::SanitizeFloat(Amount.Constant)
		: Amount.Attribute.ToString();
	if (ExplodeLevel == EPCGGeometryCollectionExplodeLevel::AllLevels)
	{
		AmountText += TEXT(", All Levels");
	}
	else if (ExplodeLevel == EPCGGeometryCollectionExplodeLevel::Level)
	{
		AmountText += FString::Printf(TEXT(", Level %d"), Level);
	}
	return AmountText;
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionExplodeSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionExplodeConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	Pins.Emplace(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(),
		/*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionExplodeSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGGeometryCollectionExplodeConstants::CollectionOutputPin, FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionExplodeSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionExplodeElement>();
}

bool FPCGGeometryCollectionExplodeElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGGeometryCollectionExplodeLocal;
	using namespace PCGUtilsGeometryCollectionHierarchy;

	check(Context);
	const UPCGGeometryCollectionExplodeSettings* Settings = Context->GetInputSettings<UPCGGeometryCollectionExplodeSettings>();
	check(Settings);

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGGeometryCollectionExplodeConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidInput",
				"GC | Explode skipped GC input {0}: it holds no Geometry Collection."), FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		auto PassThrough = [Context, &Input]()
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = PCGGeometryCollectionExplodeConstants::CollectionOutputPin;
		};

		const FGeometryCollection& Source = InputData->GetCollection();
		const int32 NumBones = InputData->NumTransforms();
		if (NumBones == 0)
		{
			PassThrough();
			continue;
		}

		TPCGUtilsPointValues<double> Amounts;
		FText AmountError;
		if (!Settings->Amount.TryReadElements(InputData, NumBones, Amounts, AmountError,
			LOCTEXT("BoneNoun", "bone"), LOCTEXT("BonesNoun", "bones"), LOCTEXT("AmountLabel", "Amount"), DataIndex))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AmountFailed", "GC | Explode: {0}"), AmountError), Context);
			continue;
		}

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, Source);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
				EvaluationContext, /*bRequired=*/false, Selection, bHasSelection))
			{
				continue;
			}
		}
		TSet<int32> Selected;
		if (bHasSelection)
		{
			Selected.Append(Selection.AsArrayValidated(Source));
		}

		TArray<FTransform> Globals;
		PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Source, Globals);
		TArray<FVector> Centers;
		TArray<bool> bValid;
		ComputeBoneCenters(Source, Globals, Centers, bValid);

		// The bones that take their own offset, before the selection narrows them (Fracture Mode's centre is the
		// mean of every bone at the view level, whatever is selected).
		TArray<int32> Candidates;
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			if (!bValid[Bone] || IsEmbedded(Source, Bone))
			{
				continue;
			}
			bool bTakes = false;
			switch (Settings->ExplodeLevel)
			{
			case EPCGGeometryCollectionExplodeLevel::Pieces: bTakes = IsPiece(Source, Bone); break;
			case EPCGGeometryCollectionExplodeLevel::AllLevels: bTakes = true; break;
			case EPCGGeometryCollectionExplodeLevel::Level: bTakes = GetLevel(Source, Bone) == Settings->Level; break;
			}
			if (bTakes)
			{
				Candidates.Add(Bone);
			}
		}

		if (Candidates.IsEmpty())
		{
			if (Settings->ExplodeLevel == EPCGGeometryCollectionExplodeLevel::Level)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoBonesAtLevel",
					"GC | Explode (GC input {0}): no bone is at Level {1}, so nothing moved."),
					FText::AsNumber(DataIndex), FText::AsNumber(Settings->Level)), Context);
			}
			PassThrough();
			continue;
		}

		FVector ExplodeCenter = FVector::ZeroVector;
		switch (Settings->Center)
		{
		case EPCGGeometryCollectionExplodeCenter::BoundsCenter:
			ExplodeCenter = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(Source).GetCenter();
			break;
		case EPCGGeometryCollectionExplodeCenter::MovingBonesAverage:
			for (const int32 Bone : Candidates)
			{
				ExplodeCenter += Centers[Bone];
			}
			ExplodeCenter /= Candidates.Num();
			break;
		case EPCGGeometryCollectionExplodeCenter::Custom:
			ExplodeCenter = Settings->CustomCenter;
			break;
		}

		TArray<int32> Bones;
		TArray<FTransform> Desired;
		for (const int32 Bone : Candidates)
		{
			if (bHasSelection && !IsSelfOrAncestorSelected(Source, Selected, Bone))
			{
				continue;
			}
			const FVector Offset = (Centers[Bone] - ExplodeCenter) * Settings->AxisScale * Amounts.Get(Bone);
			if (Offset.IsZero())
			{
				continue;
			}
			FTransform Target = Globals[Bone];
			Target.AddToTranslation(Offset);
			Bones.Add(Bone);
			Desired.Add(Target);
		}

		// Nothing to move (amount 0, a centre on every bone, or an empty selection): the input itself, so StateId
		// and every downstream selection survive and the result is bit-identical.
		if (Bones.IsEmpty())
		{
			PassThrough();
			continue;
		}

		TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();
		FPCGUtilsGeometryCollectionBoneTransformResult ApplyResult;
		// Independent: each bone ends where its own offset puts it (Fracture Mode adds every offset to each bone's
		// global position on its own). Under Pieces and Level no target is nested inside another anyway.
		PCGUtilsGeometryCollectionTransforms::SetBoneGlobalTransforms(
			*Collection, Bones, Desired, EPCGGeometryCollectionNestedBoneHandling::Independent, ApplyResult);

		if (!ApplyResult.UnrepresentableBones.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("Unrepresentable",
				"GC | Explode (GC input {0}): {1} bone(s) could not be moved (zero or sheared parent scale) and were left in place; first is bone {2}."),
				FText::AsNumber(DataIndex), FText::AsNumber(ApplyResult.UnrepresentableBones.Num()),
				FText::AsNumber(ApplyResult.UnrepresentableBones[0])), Context);
		}
		if (ApplyResult.NumApplied == 0)
		{
			PassThrough();
			continue;
		}

		FPCGUtilsGeometryCollectionMutationResult Mutation;
		Mutation.bTransformsChanged = true;
		UPCGGeometryCollectionData* OutputData =
			PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(Context, InputData, Collection, Mutation);
		if (!OutputData)
		{
			continue;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionExplodeConstants::CollectionOutputPin;

		UE_LOG(LogPCGUtilsFracture, Verbose, TEXT("GC | Explode: moved %d bone(s) (revision %d)"),
			ApplyResult.NumApplied, OutputData->GetRevision());
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
