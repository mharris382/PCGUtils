// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"

#include "Elements/Creation/PrimitiveBuilder/PCGDynMeshSourcePrimitive.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "GameFramework/Actor.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshRealizeBuilders"

namespace
{
	/**
	 * Rebases a freshly-built Builder result's material IDs onto the combined output material array. A no-op
	 * for the usual case of one Builder, or of Builders that carry no materials at all.
	 */
	void ShiftMaterialIDs(UDynamicMesh* Mesh, int32 Offset)
	{
		if (Offset == 0 || !Mesh)
		{
			return;
		}
		Mesh->EditMesh([Offset](UE::Geometry::FDynamicMesh3& EditMesh)
		{
			if (!EditMesh.HasAttributes() || !EditMesh.Attributes()->HasMaterialID())
			{
				return;
			}
			UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = EditMesh.Attributes()->GetMaterialID();
			for (const int32 TriangleID : EditMesh.TriangleIndicesItr())
			{
				int32 MaterialID = 0;
				MaterialIDs->GetValue(TriangleID, &MaterialID);
				MaterialIDs->SetValue(TriangleID, MaterialID + Offset);
			}
		});
	}

	/** A realized mesh represents geometry, not seed points, so only the dataset-wide @Data domain transfers. */
	void InheritSeedDataDomain(UPCGDynamicMeshData* OutputData, const UPCGSpatialData* SeedData)
	{
		if (!OutputData || !SeedData || !OutputData->MutableMetadata() || !SeedData->ConstMetadata())
		{
			return;
		}

		if (FPCGMetadataDomain* OutputDomain = PCGUtilsDataDomain::GetMutableDataDomain(OutputData))
		{
			PCGUtilsDataDomain::CopyDataAttributes(SeedData, *OutputDomain);
		}
	}
}

bool PCGUtilsDynMeshBuilderRealization::Realize(
	FPCGContext* Context,
	bool bConvertSeedsToLocalSpace,
	EPCGUtilsDynMeshBuilderOutputMode OutputMode,
	const FText& NodeNameForMessages,
	const FSeedBuilderFilter& SeedBuilderFilter,
	EPCGUtilsDynMeshSeedScaleHandling SeedScale,
	bool bRerunBuilderChain)
{
	TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> Factories;
	if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin, Factories,
		PCGUtilsDynMeshFactories::GetBuilderFactoryTypes(), /*bRequired=*/true))
	{
		return true;
	}

	// This is the materialization point: every connected Builder expression is evaluated here, once per seed.
	// Nothing upstream of this node has touched geometry.
	TArray<TSharedPtr<FPCGUtilsDynMeshBuilderOperation>> Operations;
	Operations.Reserve(Factories.Num());
	for (const UPCGUtilsDynMeshBuilderFactoryData* Factory : Factories)
	{
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation =
			bRerunBuilderChain ? Factory->CreateOperation(Context) : Factory->CreatePlacementOperation(Context);
		if (!Operation)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BuilderOperationFailed",
				"{0} could not create an operation from one of its Builder inputs."), NodeNameForMessages), Context);
			return true;
		}
		Operations.Add(MoveTemp(Operation));
	}

	const bool bSplitByBuilder =
		OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilder ||
		OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilderPerSeed;

	FTransform ActorTransform = FTransform::Identity;
	if (bConvertSeedsToLocalSpace)
	{
		if (const AActor* TargetActor = Context->GetTargetActor(nullptr))
		{
			ActorTransform = TargetActor->GetActorTransform();
		}
		else
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MissingTargetActor",
				"{0} could not resolve a target actor; seed positions remain in their original space."),
				NodeNameForMessages), Context);
		}
	}

	auto EmitMesh = [Context](UDynamicMesh* Mesh, const TArray<UMaterialInterface*>& Materials,
		const FPCGTaggedData* SourceSeedInput, const UPCGSpatialData* SeedMetadataSource)
	{
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(Mesh, /*bCanTakeOwnership=*/true, Materials);
		InheritSeedDataDomain(OutputData, SeedMetadataSource);
		FPCGTaggedData& Output = SourceSeedInput
			? Context->OutputData.TaggedData.Emplace_GetRef(*SourceSeedInput)
			: Context->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutputData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	};

	// When several Builders share one output mesh, their material IDs must be rebased onto a concatenated
	// array. When the output is split per Builder that never arises, so each output just carries its own
	// Builder's materials verbatim.
	TArray<UMaterialInterface*> ComposedMaterials;
	TArray<int32> ComposedMaterialOffsets;
	ComposedMaterialOffsets.Init(0, Operations.Num());
	TArray<TArray<UMaterialInterface*>> PerBuilderMaterials;
	PerBuilderMaterials.SetNum(Operations.Num());

	// Resolved the first time each Builder actually builds, not once after the first seed: with a filter in
	// play the first seed need not have evaluated every Builder, and a Builder that has not built yet has
	// contributed no triangles, so claiming its slice of the composed array later is still correct.
	TBitArray<> bBuilderMaterialsResolved(false, Operations.Num());

	// Only meaningful under a filter, and only to suppress outputs a filter emptied.
	TBitArray<> bBuilderWasSelected(false, Operations.Num());
	int32 UnselectedSeedCount = 0;

	// Accumulators for the modes that span seeds.
	UDynamicMesh* SingleTarget = (OutputMode == EPCGUtilsDynMeshBuilderOutputMode::Single)
		? PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Context) : nullptr;
	TArray<UDynamicMesh*> PerBuilderTargets;
	if (OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilder)
	{
		PerBuilderTargets.Reserve(Operations.Num());
		for (int32 Index = 0; Index < Operations.Num(); ++Index)
		{
			PerBuilderTargets.Add(PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Context));
		}
	}

	int32 SeedCount = 0;
	const UPCGSpatialData* AggregateSeedMetadataSource = nullptr;
	bool bAggregateSeedMetadataIsAmbiguous = false;

	for (const FPCGTaggedData& SeedInput :
		Context->InputData.GetInputsByPin(PCGDynMeshRealizeBuildersConstants::SeedsPin))
	{
		const UPCGBasePointData* SeedPointData = Cast<const UPCGBasePointData>(SeedInput.Data);
		if (!SeedPointData)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidSeedInput",
				"{0} skipped a Seeds input that was not Point Data."), NodeNameForMessages), Context);
			continue;
		}

		if (!AggregateSeedMetadataSource)
		{
			AggregateSeedMetadataSource = SeedPointData;
		}
		else if (AggregateSeedMetadataSource != SeedPointData)
		{
			bAggregateSeedMetadataIsAmbiguous = true;
		}

		const int32 NumPoints = SeedPointData->GetNumPoints();
		const auto TransformRange = SeedPointData->GetConstTransformValueRange();
		const auto BoundsMinRange = SeedPointData->GetConstBoundsMinValueRange();
		const auto BoundsMaxRange = SeedPointData->GetConstBoundsMaxValueRange();

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			FPCGUtilsDynMeshBuildContext BuildContext;
			BuildContext.Context = Context;
			FTransform PointTransform = TransformRange[PointIndex];
			FBox PointBounds(BoundsMinRange[PointIndex], BoundsMaxRange[PointIndex]);
			if (SeedScale == EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds)
			{
				// The point's own scale, before any conversion to the actor's space, exactly as an Apply Scale To Bounds
				// node in front of this one would do it. Built from both corners so a negative scale keeps a valid box.
				const FVector Scale = PointTransform.GetScale3D();
				const FVector ScaledA = PointBounds.Min * Scale;
				const FVector ScaledB = PointBounds.Max * Scale;
				PointBounds = FBox(ScaledA.ComponentMin(ScaledB), ScaledA.ComponentMax(ScaledB));
				PointTransform.SetScale3D(FVector::OneVector);
				// Only a fitted axis reads the bounds' size, so the scale also travels on its own for the others.
				BuildContext.UnfittedSeedScale = Scale.GetAbs();
			}
			BuildContext.SeedTransform = bConvertSeedsToLocalSpace
				? PointTransform.GetRelativeTransform(ActorTransform)
				: PointTransform;
			BuildContext.SeedLocalBounds = PointBounds;
			BuildContext.SeedData = SeedPointData;
			BuildContext.SeedIndex = PointIndex;

			++SeedCount;

			UDynamicMesh* SeedTarget = (OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerSeed)
				? PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Context) : nullptr;

			bool bAnyBuilderSelected = false;

			for (int32 OperationIndex = 0; OperationIndex < Operations.Num(); ++OperationIndex)
			{
				if (SeedBuilderFilter && !SeedBuilderFilter(BuildContext, *Factories[OperationIndex]))
				{
					continue;
				}
				bAnyBuilderSelected = true;
				bBuilderWasSelected[OperationIndex] = true;

				FPCGUtilsDynMeshBuildResult BuildResult;
				if (!Operations[OperationIndex]->Build(BuildContext, BuildResult) || !BuildResult.IsValid())
				{
					continue;
				}

				if (!bBuilderMaterialsResolved[OperationIndex])
				{
					bBuilderMaterialsResolved[OperationIndex] = true;
					ComposedMaterialOffsets[OperationIndex] = ComposedMaterials.Num();
					for (UMaterialInterface* Material : BuildResult.MeshData->GetMaterials())
					{
						ComposedMaterials.Add(Material);
						PerBuilderMaterials[OperationIndex].Add(Material);
					}
				}

				UDynamicMesh* SeedMesh = BuildResult.MeshData->GetMutableDynamicMesh();

				if (OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilderPerSeed)
				{
					// The Builder's result already *is* this output; no append or ID rebasing needed.
					EmitMesh(SeedMesh, PerBuilderMaterials[OperationIndex], &SeedInput, SeedPointData);
					continue;
				}

				UDynamicMesh* Target = SeedTarget ? SeedTarget
					: (SingleTarget ? SingleTarget : PerBuilderTargets[OperationIndex]);

				if (!bSplitByBuilder)
				{
					ShiftMaterialIDs(SeedMesh, ComposedMaterialOffsets[OperationIndex]);
				}
				UGeometryScriptLibrary_MeshBasicEditFunctions::AppendMeshTransformed(
					Target, SeedMesh, TArray<FTransform>{FTransform::Identity}, FTransform::Identity);
			}

			if (!bAnyBuilderSelected)
			{
				// A seed the filter matched to nothing is not a seed that produced an empty shape.
				++UnselectedSeedCount;
				continue;
			}

			if (SeedTarget)
			{
				EmitMesh(SeedTarget, ComposedMaterials, &SeedInput, SeedPointData);
			}
		}
	}

	if (SeedCount == 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoSeeds",
			"{0} received no seed points."), NodeNameForMessages), Context);
	}
	else if (UnselectedSeedCount > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnselectedSeeds",
			"{0} matched no Builder to {1} of its {2} seed points, which produced no output."),
			NodeNameForMessages, FText::AsNumber(UnselectedSeedCount), FText::AsNumber(SeedCount)), Context);
	}

	if (SingleTarget)
	{
		EmitMesh(SingleTarget, ComposedMaterials, /*SourceSeedInput=*/nullptr,
			bAggregateSeedMetadataIsAmbiguous ? nullptr : AggregateSeedMetadataSource);
	}
	for (int32 Index = 0; Index < PerBuilderTargets.Num(); ++Index)
	{
		if (SeedBuilderFilter && !bBuilderWasSelected[Index])
		{
			// Same reasoning as the unselected seed above, on the other axis.
			continue;
		}
		// Spans every seed, so no single seed input's tags apply.
		EmitMesh(PerBuilderTargets[Index], PerBuilderMaterials[Index], /*SourceSeedInput=*/nullptr,
			bAggregateSeedMetadataIsAmbiguous ? nullptr : AggregateSeedMetadataSource);
	}

	return true;
}

FBox PCGUtilsDynMeshBuilderRealization::GetAuthoredFallbackBounds()
{
	return FBox(FVector(-50.0), FVector(50.0));
}

FPCGUtilsDynMeshBuildContext PCGUtilsDynMeshBuilderRealization::MakeAuthoredBuildContext(
	FPCGContext* Context, EPCGUtilsDynMeshBuilderSpace Space, const FText& NodeNameForMessages)
{
	FPCGUtilsDynMeshBuildContext BuildContext;
	BuildContext.Context = Context;
	BuildContext.bAuthored = true;
	BuildContext.AuthoredSpace = Space;
	BuildContext.SeedLocalBounds = GetAuthoredFallbackBounds();
	BuildContext.SeedIndex = 0;
	if (Space == EPCGUtilsDynMeshBuilderSpace::World)
	{
		// A seed at the world origin, converted exactly as Seed Points mode converts every seed.
		if (const AActor* TargetActor = Context ? Context->GetTargetActor(nullptr) : nullptr)
		{
			BuildContext.SeedTransform = FTransform::Identity.GetRelativeTransform(TargetActor->GetActorTransform());
		}
		else
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("AuthoredWorldNoActor",
				"{0}: Space is World but no target actor could be resolved, so the Builder origin is the identity (as Actor Local)."),
				NodeNameForMessages), Context);
		}
	}
	return BuildContext;
}

bool PCGUtilsDynMeshBuilderRealization::BuildAuthored(
	FPCGContext* Context, const UPCGUtilsDynMeshBuilderFactoryData& Builder, EPCGUtilsDynMeshBuilderSpace Space,
	const FText& NodeNameForMessages, FPCGUtilsDynMeshBuildResult& OutResult)
{
	const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder.CreateOperation(Context);
	if (!Operation)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AuthoredOperationFailed",
			"{0} could not create an operation from one of its Builder inputs."), NodeNameForMessages), Context);
		return false;
	}
	return Operation->Build(MakeAuthoredBuildContext(Context, Space, NodeNameForMessages), OutResult) && OutResult.IsValid();
}

bool PCGUtilsDynMeshBuilderRealization::RealizeWithoutSeeds(
	FPCGContext* Context,
	EPCGUtilsDynMeshBuilderSpace Space,
	EPCGUtilsDynMeshBuilderOutputMode OutputMode,
	const FText& NodeNameForMessages)
{
	TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> Factories;
	if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin, Factories,
		PCGUtilsDynMeshFactories::GetBuilderFactoryTypes(), /*bRequired=*/true))
	{
		return true;
	}

	if (!Context->InputData.GetInputsByPin(PCGDynMeshRealizeBuildersConstants::SeedsPin).IsEmpty())
	{
		// Only reachable when Mode is overridden to No Seeds: the pin is not there otherwise.
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("SeedsIgnored",
			"{0}: Mode is No Seeds, so the data on the Seeds pin was ignored."), NodeNameForMessages), Context);
	}

	// Each Builder's tags, from the first connection that carried it (GetInputFactories keeps one entry per object).
	TMap<const UPCGData*, TSet<FString>> BuilderTags;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin))
	{
		if (Input.Data && !BuilderTags.Contains(Input.Data))
		{
			BuilderTags.Add(Input.Data, Input.Tags);
		}
	}

	TArray<TSharedPtr<FPCGUtilsDynMeshBuilderOperation>> Operations;
	Operations.Reserve(Factories.Num());
	for (const UPCGUtilsDynMeshBuilderFactoryData* Factory : Factories)
	{
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Factory->CreateOperation(Context);
		if (!Operation)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BuilderOperationFailedNoSeeds",
				"{0} could not create an operation from one of its Builder inputs."), NodeNameForMessages), Context);
			return true;
		}
		Operations.Add(MoveTemp(Operation));
	}

	const FPCGUtilsDynMeshBuildContext BuildContext = MakeAuthoredBuildContext(Context, Space, NodeNameForMessages);

	struct FAuthoredBuild
	{
		UDynamicMesh* Mesh = nullptr;
		TArray<UMaterialInterface*> Materials;
		TSet<FString> Tags;
	};
	TArray<FAuthoredBuild> Builds;
	TSet<FString> AllTags;
	for (int32 Index = 0; Index < Operations.Num(); ++Index)
	{
		const TSet<FString>* Tags = BuilderTags.Find(Factories[Index].Get());
		if (Tags)
		{
			AllTags.Append(*Tags);
		}

		FPCGUtilsDynMeshBuildResult BuildResult;
		if (!Operations[Index]->Build(BuildContext, BuildResult) || !BuildResult.IsValid())
		{
			// The Builder logged why. As in Seed Points mode, a failed Builder contributes nothing.
			continue;
		}
		FAuthoredBuild& Build = Builds.AddDefaulted_GetRef();
		Build.Mesh = BuildResult.MeshData->GetMutableDynamicMesh();
		for (UMaterialInterface* Material : BuildResult.MeshData->GetMaterials())
		{
			Build.Materials.Add(Material);
		}
		if (Tags)
		{
			Build.Tags = *Tags;
		}
	}

	auto EmitAuthoredMesh = [Context](UDynamicMesh* Mesh, const TArray<UMaterialInterface*>& Materials, const TSet<FString>& Tags)
	{
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(Mesh, /*bCanTakeOwnership=*/true, Materials);
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutputData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
		Output.Tags = Tags;
	};

	const bool bSplitByBuilder =
		OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilder ||
		OutputMode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilderPerSeed;
	if (bSplitByBuilder)
	{
		// The realised mesh is emitted as built, so its vertex and triangle IDs are the ones the chain made.
		for (const FAuthoredBuild& Build : Builds)
		{
			EmitAuthoredMesh(Build.Mesh, Build.Materials, Build.Tags);
		}
		return true;
	}

	if (Builds.Num() == 1)
	{
		// One Builder: the same mesh as Per Builder, element IDs included (appending would compact them).
		EmitAuthoredMesh(Builds[0].Mesh, Builds[0].Materials, AllTags);
		return true;
	}

	// Several Builders in one mesh, composed exactly as Seed Points mode composes them for one seed. With none built
	// this is an empty mesh, as Per Seed emits for a seed whose Builders all failed.
	UDynamicMesh* Target = PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Context);
	TArray<UMaterialInterface*> ComposedMaterials;
	for (const FAuthoredBuild& Build : Builds)
	{
		ShiftMaterialIDs(Build.Mesh, ComposedMaterials.Num());
		ComposedMaterials.Append(Build.Materials);
		UGeometryScriptLibrary_MeshBasicEditFunctions::AppendMeshTransformed(
			Target, Build.Mesh, TArray<FTransform>{FTransform::Identity}, FTransform::Identity);
	}
	EmitAuthoredMesh(Target, ComposedMaterials, AllTags);
	return true;
}

void UPCGDynMeshRealizeBuildersSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bConvertSeedsToLocalSpace, /*bOldDefault=*/true);
}

#if WITH_EDITOR
FText UPCGDynMeshRealizeBuildersSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Copy Builders");
}

EPCGChangeType UPCGDynMeshRealizeBuildersSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGDynMeshRealizeBuildersSettings, Mode) ||
		InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGDynMeshRealizeBuildersSettings, Output))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}

FText UPCGDynMeshRealizeBuildersSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Places every connected Builder on each seed point and outputs the resulting geometry as DynMesh data. Each "
		"Builder is a finished mesh, scaled and aligned to the seed's bounds by its own Fitting settings. "
		"Several Builders on the pin compose one shape per seed; Output Mode decides how the results are "
		"split across output data. Mode No Seeds needs no points: each Builder becomes a DynMesh as authored, "
		"its origin at the actor (Actor Local) or the world origin (World). Output Builder gives each result as "
		"a Builder instead of a DynMesh, so the copies can be copied again or used in a larger Builder chain.");
}
#endif

void UPCGDynMeshRealizeBuildersSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Seed Scale is new and defaults to Apply To Bounds. A node saved before it existed scaled the built mesh, and has
	// no saved value to say so, so that is set here before the saved properties are read. Only for real loads of saved
	// data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject))
	{
		if (Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::RealizeBuildersScaleToBounds)
		{
			SeedScale = EPCGUtilsDynMeshSeedScaleHandling::ScaleMesh;
		}
		if (Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BuildersPlaceFinishedMesh)
		{
			bRerunBuilderChain = true;
		}
	}
	Super::Serialize(Ar);
}

FString UPCGDynMeshRealizeBuildersSettings::GetAdditionalTitleInformation() const
{
	FString Info;
	if (Mode == EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds)
	{
		Info = Space == EPCGUtilsDynMeshBuilderSpace::World ? TEXT("No Seeds, World") : TEXT("No Seeds");
	}
	if (Output == EPCGUtilsDynMeshCopyBuildersOutput::Builder)
	{
		Info += Info.IsEmpty() ? TEXT("To Builder") : TEXT(", To Builder");
	}
	return Info;
}

TArray<FPCGPinProperties> UPCGDynMeshRealizeBuildersSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (Mode != EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds)
	{
		Pins.Emplace_GetRef(PCGDynMeshRealizeBuildersConstants::SeedsPin,
			EPCGDataType::Point, true, true).SetRequiredPin();
	}
	// Multiple connections: every Builder on this pin is evaluated for every seed and appended, which is
	// how a compound shape (column, frame, window) is expressed.
	Pins.Emplace_GetRef(
		PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin,
		FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshRealizeBuildersSettings::OutputPinProperties() const
{
	if (Output == EPCGUtilsDynMeshCopyBuildersOutput::Builder)
	{
		return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), true, true)};
	}
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true)};
}

FPCGElementPtr UPCGDynMeshRealizeBuildersSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshRealizeBuildersElement>();
}

bool FPCGDynMeshRealizeBuildersElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshRealizeBuildersElement::ExecuteInternal);
	check(Context);

	const UPCGDynMeshRealizeBuildersSettings* Settings =
		Context->GetInputSettings<UPCGDynMeshRealizeBuildersSettings>();
	check(Settings);

	if (Settings->Mode == EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds)
	{
		PCGUtilsDynMeshBuilderRealization::RealizeWithoutSeeds(
			Context, Settings->Space, Settings->OutputMode, LOCTEXT("NodeNameNoSeeds", "Copy Builders"));
	}
	else
	{
		PCGUtilsDynMeshBuilderRealization::Realize(
			Context, Settings->bConvertWorldToLocal, Settings->OutputMode,
			LOCTEXT("NodeName", "Copy Builders"), nullptr, Settings->SeedScale, Settings->bRerunBuilderChain);
	}

	if (Settings->Output == EPCGUtilsDynMeshCopyBuildersOutput::Builder)
	{
		// The copies are made above, exactly as for a DynMesh output; each becomes a Builder holding that mesh as one
		// shape. Tags stay on the output; the Builder depends on every input, as a Builder node's output does.
		TArray<FPCGTaggedData> Meshes = MoveTemp(Context->OutputData.TaggedData);
		Context->OutputData.TaggedData.Reset();
		for (int32 Index = 0; Index < Meshes.Num(); ++Index)
		{
			UPCGPrimitiveBuilderFactoryData* Builder = PCGUtilsDynMeshSourceBuilder::Make(
				Context, Cast<const UPCGDynamicMeshData>(Meshes[Index].Data), Settings->Fitting);
			if (!Builder)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("EmptyCopy",
					"Copy Builders: output {0} has 0 triangles, so no Builder was made for it."), FText::AsNumber(Index)), Context);
				continue;
			}
			if (!Builder->Prepare(Context))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CopyPrepareFailed",
					"Copy Builders: the Builder for output {0} could not be prepared."), FText::AsNumber(Index)), Context);
				continue;
			}
			for (const FPCGTaggedData& Input : Context->InputData.TaggedData)
			{
				Builder->AddDataDependency(Input.Data);
			}
			FPCGTaggedData& Out = Context->OutputData.TaggedData.Add_GetRef(Meshes[Index]);
			Out.Data = Builder;
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
