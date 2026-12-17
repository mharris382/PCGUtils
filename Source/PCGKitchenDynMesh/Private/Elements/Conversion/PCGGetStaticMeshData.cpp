#include "Elements/Conversion/PCGGetStaticMeshData.h"

#include "Algo/Transform.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Data/PCGPointData.h"
#include "Points/PCGUtilsPointArray.h"
#include "Data/PCGPointArrayData.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Geometry/PCGUtilsStaticMeshDynMeshOutput.h"
#include "Helpers/PCGHelpers.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Types/StaticMeshBrushTypes.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGetStaticMeshDataElement"

namespace PCGGetStaticMeshDataLocal
{
	bool MatchesStaticMeshCollisionFilter(const UStaticMeshComponent* Component, const UPCGGetStaticMeshDataSettings* Settings)
	{
		if (!Settings->bFilterByCollision)
		{
			return true;
		}

		const bool bCollisionMatches = [Component, Settings]()
		{
			switch (Settings->CollisionRequirement)
			{
			case EPCGUtilsMeshCollisionRequirement::AnyEnabled:
				return Component->IsCollisionEnabled();
			case EPCGUtilsMeshCollisionRequirement::Query:
				return Component->IsQueryCollisionEnabled();
			case EPCGUtilsMeshCollisionRequirement::Physics:
				return Component->IsPhysicsCollisionEnabled();
			case EPCGUtilsMeshCollisionRequirement::QueryAndPhysics:
				return Component->IsQueryCollisionEnabled() && Component->IsPhysicsCollisionEnabled();
			default:
				return false;
			}
		}();

		return bCollisionMatches
			&& (!Settings->bMatchCollisionProfile || Component->GetCollisionProfileName() == Settings->CollisionProfileName)
			&& (!Settings->bMatchObjectType || Component->GetCollisionObjectType() == Settings->ObjectType)
			&& (!Settings->bMatchTraceResponse || (Component->IsQueryCollisionEnabled()
				&& Component->GetCollisionResponseToChannel(Settings->TraceChannel) == Settings->TraceResponse));
	}
}

const FName UPCGGetStaticMeshDataSettings::PointsPinLabel(TEXT("Points"));
const FName UPCGGetStaticMeshDataSettings::DynMeshPinLabel(TEXT("DynMesh"));

UPCGGetStaticMeshDataSettings::UPCGGetStaticMeshDataSettings()
{
	Mode = EPCGGetDataFromActorMode::ParseActorComponents;
	ComponentSettings.bOutputActorReference = true;
	// Emit the standard "ComponentReference" soft-object-path by default so Paint Static Mesh Vertex Colors
	// (and any component-targeting node) works straight off this node with no attribute setup.
	ComponentSettings.bOutputComponentReference = true;
	// PCG-generated instances are useful source data; the debug tag has its own narrower filter.
	bIgnorePCGGeneratedComponents = false;
	bAlwaysRequeryActors = true;
}

#if WITH_EDITOR
FText UPCGGetStaticMeshDataSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Get Static Mesh Data");
}

FText UPCGGetStaticMeshDataSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Collects static mesh components and/or instanced static mesh components from actors. The Points output (Enable Points Output) gives one point per static mesh component or one point per ISM instance, in a separate point data per component. The DynMesh output (Enable DynMesh Output) gives the meshes themselves as DynMesh data, read at the chosen Source Quality, grouped by Merge Behavior and optionally self-unioned. Either, both or neither can be on; the meshes are found once for both. Each Static Mesh is read (and simplified) once and cached, and unioned results are reused between runs until a mesh, its placement or its asset changes.");
}
#endif

void UPCGGetStaticMeshDataSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Merge Behavior's default became All. A node saved before then never wrote its default (None), so None is put back
	// here, before the saved properties are read; a value the node did save then overrides it. Only for real loads of
	// saved data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::GetStaticMeshDataMergeAll)
	{
		MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::None;
	}
	Super::Serialize(Ar);
}

bool UPCGGetStaticMeshDataSettings::UsesLegacyOutputMode() const
{
	return !HasAnyFlags(RF_ClassDefaultObject)
		&& GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::GetStaticMeshDataOutputSwitches;
}

void UPCGGetStaticMeshDataSettings::PostLoad()
{
	Super::PostLoad();
	if (UsesLegacyOutputMode())
	{
		ApplyLegacyOutputMode();
	}
}

void UPCGGetStaticMeshDataSettings::ApplyLegacyOutputMode()
{
	bOutputPoints = OutputMode == EPCGUtilsStaticMeshOutput::Points;
	bOutputDynMesh = OutputMode == EPCGUtilsStaticMeshOutput::DynMesh;
}

FStaticMeshBrushProcessing UPCGGetStaticMeshDataSettings::MakeSourceProcessing(int32 ClampedLODIndex) const
{
	// Full Detail is the default processing: the cache key and the mesh are exactly what they were before this setting.
	FStaticMeshBrushProcessing Processing;
	switch (SourceQuality)
	{
	case EPCGUtilsStaticMeshSourceQuality::NaniteFallback:
		Processing.SourceLOD.LODType = EGeometryScriptLODType::RenderData;
		Processing.SourceLOD.LODIndex = 0;
		Processing.bWeldEdges = bWeldRenderDataSeams;
		break;
	case EPCGUtilsStaticMeshSourceQuality::RenderLOD:
		Processing.SourceLOD.LODType = EGeometryScriptLODType::RenderData;
		Processing.SourceLOD.LODIndex = FMath::Max(0, ClampedLODIndex);
		Processing.bWeldEdges = bWeldRenderDataSeams;
		break;
	case EPCGUtilsStaticMeshSourceQuality::Simplified:
		Processing.bSimplify = true;
		Processing.Simplify = Simplify;
		Processing.SimplifyAboveTriangleCount = FMath::Max(0, SimplifyAboveTriangleCount);
		break;
	case EPCGUtilsStaticMeshSourceQuality::FullDetail:
	default:
		break;
	}
	return Processing;
}

TArray<FPCGPinProperties> UPCGGetStaticMeshDataSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	if (bOutputPoints)
	{
		PinProperties.Emplace(PointsPinLabel, EPCGDataType::Point);
	}
	if (bOutputDynMesh)
	{
		PinProperties.Emplace(DynMeshPinLabel, EPCGDataType::DynamicMesh);
	}
	return PinProperties;
}

FPCGElementPtr UPCGGetStaticMeshDataSettings::CreateElement() const
{
	return MakeShared<FPCGGetStaticMeshDataElement>();
}

#if WITH_EDITOR
EPCGChangeType UPCGGetStaticMeshDataSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	// Each switch adds or removes its pin.
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGGetStaticMeshDataSettings, bOutputPoints)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGGetStaticMeshDataSettings, bOutputDynMesh))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}

void UPCGGetStaticMeshDataSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
	TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (UsesLegacyOutputMode())
	{
		RenameLegacyOutputPin(InOutNode);
	}
}

void UPCGGetStaticMeshDataSettings::RenameLegacyOutputPin(UPCGNode* InOutNode) const
{
	if (InOutNode)
	{
		// The one "Out" pin becomes the pin of the output it carried, so its wires stay connected.
		InOutNode->RenameOutputPin(PCGPinConstants::DefaultOutputLabel,
			OutputMode == EPCGUtilsStaticMeshOutput::DynMesh ? DynMeshPinLabel : PointsPinLabel, /*bInBroadcastUpdate=*/false);
	}
}
#endif

void FPCGGetStaticMeshDataElement::GatherPlacements(const FPCGContext* Context, const UPCGGetStaticMeshDataSettings* GetSettings,
	AActor* FoundActor, TArray<FPCGUtilsStaticMeshPlacement>& OutPlacements)
{
	check(Context && GetSettings);
	if (!IsValid(FoundActor))
	{
		return;
	}

	const FPCGDataFromActorContext* ActorContext = static_cast<const FPCGDataFromActorContext*>(Context);

	TInlineComponentArray<UStaticMeshComponent*, 4> MeshComponents;
	FoundActor->GetComponents(MeshComponents);

	for (UStaticMeshComponent* MeshComponent : MeshComponents)
	{
		if (!IsValid(MeshComponent) || !ActorContext->ComponentSelector.FilterComponent(MeshComponent))
		{
			continue;
		}

		const UInstancedStaticMeshComponent* InstancedComponent = Cast<UInstancedStaticMeshComponent>(MeshComponent);
		if ((InstancedComponent && GetSettings->MeshSource == EPCGUtilsStaticMeshSource::StaticMeshComponents)
			|| (!InstancedComponent && GetSettings->MeshSource == EPCGUtilsStaticMeshSource::InstancedStaticMeshComponents)
			|| (GetSettings->bFilterPCGDebugComponents && MeshComponent->ComponentHasTag(PCGHelpers::DefaultPCGDebugTag))
			|| (GetSettings->bIgnorePCGGeneratedComponents && MeshComponent->ComponentHasTag(PCGHelpers::DefaultPCGTag))
			|| (GetSettings->bFilterHiddenComponents && (!MeshComponent->IsVisible() || MeshComponent->bHiddenInGame))
			|| !PCGGetStaticMeshDataLocal::MatchesStaticMeshCollisionFilter(MeshComponent, GetSettings))
		{
			continue;
		}

		UStaticMesh* StaticMesh = MeshComponent->GetStaticMesh();
		if (!IsValid(StaticMesh))
		{
			continue;
		}

		if (InstancedComponent)
		{
			const int32 InstanceCount = InstancedComponent->GetInstanceCount();
			for (int32 InstanceIndex = 0; InstanceIndex < InstanceCount; ++InstanceIndex)
			{
				FTransform InstanceTransform;
				if (InstancedComponent->GetInstanceTransform(InstanceIndex, InstanceTransform, true))
				{
					OutPlacements.Add({StaticMesh, MeshComponent, InstanceTransform});
				}
			}
		}
		else
		{
			OutPlacements.Add({StaticMesh, MeshComponent, MeshComponent->GetComponentTransform()});
		}
	}
}

void FPCGGetStaticMeshDataElement::ProcessActors(FPCGContext* Context, const UPCGDataFromActorSettings* Settings,
	const TArray<AActor*>& FoundActors, TArray<FPCGTaskId>& OutDynamicDependencies) const
{
	check(Context && Settings);
	const UPCGGetStaticMeshDataSettings* GetSettings = CastChecked<UPCGGetStaticMeshDataSettings>(Settings);
	if (!GetSettings->bOutputPoints && !GetSettings->bOutputDynMesh)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoOutputEnabled",
			"Get Static Mesh Data: Enable Points Output and Enable DynMesh Output are both off, so the node has no output pin and does nothing. Turn one of them on."),
			Context);
		return;
	}

	// The meshes are found once and feed both outputs. Points stay per actor; the DynMesh output takes every found
	// mesh at once, because merging looks across actors.
	TArray<FPCGUtilsStaticMeshPlacement> AllPlacements;
	TArray<FPCGUtilsStaticMeshPlacement> ActorPlacements;
	for (AActor* FoundActor : FoundActors)
	{
		if (!IsValid(FoundActor))
		{
			continue;
		}
		ActorPlacements.Reset();
		GatherPlacements(Context, GetSettings, FoundActor, ActorPlacements);
		if (GetSettings->bOutputPoints)
		{
			EmitPoints(Context, GetSettings, FoundActor, ActorPlacements);
		}
		if (GetSettings->bOutputDynMesh)
		{
			AllPlacements.Append(ActorPlacements);
		}
	}

	if (GetSettings->bOutputDynMesh && !AllPlacements.IsEmpty())
	{
		PCGUtilsStaticMeshDynMeshOutput::Emit(Context, GetSettings, AllPlacements);
	}
}

void FPCGGetStaticMeshDataElement::ProcessActor(
	FPCGContext* Context,
	const UPCGDataFromActorSettings* Settings,
	AActor* FoundActor) const
{
	check(Context && Settings);
	if (!IsValid(FoundActor))
	{
		return;
	}

	// ProcessActors does the work; this keeps the single-actor entry point consistent with it for the Points output.
	const UPCGGetStaticMeshDataSettings* GetSettings = CastChecked<UPCGGetStaticMeshDataSettings>(Settings);
	if (!GetSettings->bOutputPoints)
	{
		return;
	}
	TArray<FPCGUtilsStaticMeshPlacement> Placements;
	GatherPlacements(Context, GetSettings, FoundActor, Placements);
	EmitPoints(Context, GetSettings, FoundActor, Placements);
}

void FPCGGetStaticMeshDataElement::EmitPoints(FPCGContext* Context, const UPCGGetStaticMeshDataSettings* GetSettings,
	AActor* FoundActor, TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements)
{
	check(Context && GetSettings);
	const auto NameToString = [](const FName& Name) { return Name.ToString(); };
	TSet<FString> ActorTags;
	if (FoundActor)
	{
		Algo::Transform(FoundActor->Tags, ActorTags, NameToString);
	}

	// One point data per component: an instanced component's placements are consecutive.
	for (int32 First = 0; First < Placements.Num();)
	{
		UStaticMeshComponent* MeshComponent = Placements[First].Component;
		UStaticMesh* StaticMesh = Placements[First].StaticMesh;
		int32 End = First;
		while (End < Placements.Num() && Placements[End].Component == MeshComponent)
		{
			++End;
		}

		UPCGPointData* PointData = FPCGContext::NewObject_AnyThread<UPCGPointData>(Context);
		const FBox MeshBounds = StaticMesh->GetBoundingBox();
		for (int32 Index = First; Index < End; ++Index)
		{
			FPCGPoint& Point = PointData->GetMutablePoints().Emplace_GetRef();
			Point.Transform = Placements[Index].WorldTransform;
			Point.Density = 1.0f;
			Point.BoundsMin = MeshBounds.Min;
			Point.BoundsMax = MeshBounds.Max;
		}
		First = End;

		if (UPCGMetadata* Metadata = PointData->MutableMetadata())
		{
			if (!GetSettings->MeshOutputAttributeName.IsNone())
			{
				Metadata->FindOrCreateAttribute<FSoftObjectPath>(
					GetSettings->MeshOutputAttributeName, FSoftObjectPath(StaticMesh), false, false, true);
			}

			if (GetSettings->bExtractMeshMaterials && !GetSettings->MaterialOutputAttributeName.IsNone())
			{
				const int32 MaterialCount = FMath::Max(1, GetSettings->MaxMaterialCount);
				for (int32 MaterialIndex = 0; MaterialIndex < MaterialCount; ++MaterialIndex)
				{
					const FName AttributeName = MaterialCount == 1
						? GetSettings->MaterialOutputAttributeName
						: FName(*FString::Printf(TEXT("%s%d"), *GetSettings->MaterialOutputAttributeName.ToString(), MaterialIndex));
					UMaterialInterface* Material = MeshComponent ? MeshComponent->GetMaterial(MaterialIndex) : nullptr;
					Metadata->FindOrCreateAttribute<FSoftObjectPath>(
						AttributeName, FSoftObjectPath(Material), false, false, true);
				}
			}

			if (MeshComponent)
			{
				UPCGUtilPathDataLibrary::GetComponentDataFromSettings(
					Metadata, &GetSettings->ComponentSettings, MeshComponent);
			}
		}

		FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
		TaggedData.Data = PCGUtilsPointArray::ToPointArray(Context, PointData);
		TaggedData.Pin = UPCGGetStaticMeshDataSettings::PointsPinLabel;
		if (MeshComponent)
		{
			Algo::Transform(MeshComponent->ComponentTags, TaggedData.Tags, NameToString);
		}
		TaggedData.Tags.Append(ActorTags);
	}
}

#undef LOCTEXT_NAMESPACE
