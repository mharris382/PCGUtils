#include "PCGActorBase.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Settings/PCGUtilsSettings.h"

#include "PCGGraph.h"
#include "PCGComponent.h"
#include "PCGUtilsAutoRegen.h"
#include "PCGUtilsHelpers.h"
#include "PCGUtilsComponentHelpers.h"
#include "PCGUtilsComponents.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif



APCGActorBase::APCGActorBase()
{
    PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

    BoundsBox = CreateDefaultSubobject<UBoxComponent>(TEXT("BoundsBox"));
    BoundsBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoundsBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    BoundsBox->SetLineThickness(0.0f);
    
	BoundsBox->SetupAttachment(RootComponent);
    
    ///PCGKitchen/PCG/Templates/Template_PostBake_DynMesh.Template_PostBake_DynMesh
    ///PCGKitchen/PCG/Templates/Template_PreBake_DynMesh.Template_PreBake_DynMesh
    const UPCGUtilsSettings* Settings = GetDefault<UPCGUtilsSettings>();
    
    PCGComponent = CreateDefaultSubobject<UPCGComponent>(TEXT("PCGComponent"));
    
    PCGComponent->GenerationTrigger = Settings->DefaultGenerationTrigger;
#if WITH_EDITORONLY_DATA
    PCGComponent->bRegenerateInEditor = Settings->bRegenerateInEditorByDefault;
#endif
    PCGComponent->bGenerateOnDropWhenTriggerOnDemand = Settings->bGenerateOnDropByDefault;
    PCGComponent->bOverrideGenerationRadii = Settings->bOverrideGenerationRadiiByDefault;
    PCGComponent->GenerationRadii = Settings->DefaultGenerationRadii;
    
	BakeSettings.BakedAssetSavePath = Settings->DefaultAssetSavePath;
	BakeSettings.SaveFolderMode = Settings->DefaultBakeFolderMode;
	BakedAssetSavePath = Settings->DefaultAssetSavePath;
}

void APCGActorBase::PostLoad()
{
	Super::PostLoad();

	if (!bBakeSettingsMigrated)
	{
		BakeSettings.BakedAssetSaveName = BakedAssetSaveName;
		BakeSettings.BakedAssetSavePath = BakedAssetSavePath;
		BakeSettings.BakedAssetGroupLabel = BakedAssetGroupLabel;
		// These actors predate Save Folder Mode and always baked to Baked Asset Save Path.
		BakeSettings.SaveFolderMode = EPCGUtilsBakeFolderMode::GlobalFolder;
		BakeSettings.PreBakeGraph = PreBakeGraph;
		BakeSettings.PostBakeGraph = PostBakeGraph;
		bBakeSettingsMigrated = true;
	}
}

void APCGActorBase::PostActorCreated()
{
	Super::PostActorCreated();
	// Newly created actors already use BakeSettings and must never be treated as
	// legacy assets on their first reload.
	bBakeSettingsMigrated = true;
}

void APCGActorBase::OnConstruction(const FTransform& Transform)
{
    // Seed is the PCG component's seed, shown on the actor: it is written through, not a second seed.
    if (PCGComponent)
    {
        PCGComponent->Seed = Seed;
    }
#if WITH_EDITOR
    Super::OnConstruction(Transform);
    BoundsBox->ShapeColor = GetBoxEditorColor();
    ApplyBoundsToBox();
	BakeSettings.BakedAssetSaveName = BakeSettings.WithGroupLabel(GetActorGuid().ToString());
#endif
}

void APCGActorBase::ComputeLocalBounds_Implementation(FVector& OutMin, FVector& OutMax) const
{
    OutMin = FVector(-50.f);
    OutMax = FVector( 50.f);
}

FBox APCGActorBase::GetPCGBounds() const
{
	if (!BoundsBox)
		return FBox();
	FVector extents = BoundsBox->GetScaledBoxExtent();
	FVector origin = BoundsBox->GetComponentLocation();
	return FBox(origin, extents);
}

void APCGActorBase::TriggerRegeneratePCGOnComponentEdits(UActorComponent* TriggeringComponent)
{
#if WITH_EDITOR
	if (!TriggeringComponent)
	{
		// No component edit behind it: an explicit request (a tool that finished changing the actor), so not gated.
		RefreshBounds();
		if (PCGComponent)
		{
			PCGComponent->GenerateLocal(true);
		}
		return;
	}
	UPCGUtilsHelpers::TryRefreshPCGGeneration(TriggeringComponent, true);
#endif
}

void APCGActorBase::TriggerRegenerateOnActorEdits(AActor* OtherActor)
{
#if WITH_EDITOR
	if (FPCGUtilsAutoRegen::IsSuppressedFor(this))
	{
		FPCGUtilsAutoRegen::NoteSuppressedEdit(this);
		return;
	}
    if (PCGComponent && bAllowComponentEditsToTriggerGeneration)
        PCGComponent->GenerateLocal(true);
#endif
}

void APCGActorBase::RefreshBounds()
{
	ApplyBoundsToBox();
}

FBox APCGActorBase::ComputeCombinedLocalBounds() const
{
    // Base bounds from the virtual/BP-overridable hook.
    FVector LocalMin, LocalMax;
    ComputeLocalBounds(LocalMin, LocalMax);  // polymorphic — calls BP override if present
    FBox CombinedBox(LocalMin, LocalMax);

    // Expand by the splines, markers, volumes and other bounds providers on this actor (actor space).
    const FBox ComponentBox = UPCGUtilsComponentHelpers::ComputeActorPCGBoundingBox(this, /*bLocalSpace=*/true);
    if (ComponentBox.IsValid)
    {
        CombinedBox += ComponentBox;
    }
    return CombinedBox;
}

void APCGActorBase::ApplyBoundsToBox()
{
#if WITH_EDITOR
	if (!BoundsBox)
		return;

    FBox CombinedBox = ComputeCombinedLocalBounds();
    if (CombinedBox.Min.ContainsNaN() || CombinedBox.Max.ContainsNaN())
    {
        // Components with non-finite bounds are already left out, so this comes from ComputeLocalBounds. Keep the
        // last good box rather than hand Chaos a NaN one.
        UE_LOG(LogPCGUtilsComponents, Warning,
            TEXT("%s: the bounds box was not updated: Compute Local Bounds returned a non-finite box (Min %s, Max %s)."),
            *GetActorNameOrLabel(), *CombinedBox.Min.ToString(), *CombinedBox.Max.ToString());
        return;
    }

    const FVector Padding(BoundsPadding);
    CombinedBox.Min -= Padding;
    CombinedBox.Max += Padding;

    const FVector Center  = CombinedBox.GetCenter();
    const FVector HalfExt = CombinedBox.GetExtent();

    BoundsBox->SetRelativeLocation(Center);
    BoundsBox->SetBoxExtent(HalfExt, /*bUpdateOverlaps=*/false);
#endif
}

void APCGActorBase::RecenterActorToBounds()
{
#if WITH_EDITOR
    // --- 1. Compute the local-space bounding box (same logic as ApplyBoundsToBox) ---
    const FBox CombinedBox = ComputeCombinedLocalBounds();

    const FVector LocalBoundsCenter = CombinedBox.GetCenter();
    if (LocalBoundsCenter.IsNearlyZero())
    {
        // Pivot is already at the bounds center — nothing to do.
        return;
    }

    // --- 2. Determine the new world location for the actor pivot ---
    const FTransform OldActorTransform = GetActorTransform();
    const FVector NewWorldLocation = OldActorTransform.TransformPosition(LocalBoundsCenter);

    // --- 3. Build the correction transform for local-space data ---
    // This is a pure translation because only the actor's origin moves (no rotation/scale change).
    // Applying this to a local-space position preserves its world-space location after the pivot shifts.
    const FTransform LocalDeltaTransform(FQuat::Identity, -LocalBoundsCenter, FVector::OneVector);

    FScopedTransaction Transaction(NSLOCTEXT("PCGUtils", "RecenterActorToBounds", "Recenter Actor To Bounds"));
    Modify();

    // --- 4. Cache world-space spline point positions before the actor moves ---
    // We work in world space so the result is correct regardless of each spline
    // component's own relative transform.
    TArray<USplineComponent*> SplineComponents;
    GetComponents<USplineComponent>(SplineComponents);

    struct FSplinePointCache
    {
        FVector WorldPos;
        FVector WorldArriveTangent;
        FVector WorldLeaveTangent;
        ESplinePointType::Type PointType;
    };
    TArray<TArray<FSplinePointCache>> CachedSplineData;
    CachedSplineData.SetNum(SplineComponents.Num());

    for (int32 s = 0; s < SplineComponents.Num(); ++s)
    {
        USplineComponent* Spline = SplineComponents[s];
        if (!Spline) { continue; }

        const int32 N = Spline->GetNumberOfSplinePoints();
        CachedSplineData[s].SetNum(N);
        for (int32 i = 0; i < N; ++i)
        {
            CachedSplineData[s][i].WorldPos            = Spline->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::World);
            CachedSplineData[s][i].WorldArriveTangent  = Spline->GetArriveTangentAtSplinePoint(i, ESplineCoordinateSpace::World);
            CachedSplineData[s][i].WorldLeaveTangent   = Spline->GetLeaveTangentAtSplinePoint(i, ESplineCoordinateSpace::World);
            CachedSplineData[s][i].PointType           = Spline->GetSplinePointType(i);
        }
    }

    // --- 5. Notify Blueprint subclasses to remap their custom local-space data ---
    // This happens before the actor moves so BPs receive a valid local-space delta.
    OnLocalSpaceDataRemapped(LocalDeltaTransform);

    // --- 6. Move the actor pivot to the bounds center ---
    SetActorLocation(NewWorldLocation);

    // --- 7. Restore spline points in world space ---
    // Now that the actor (and therefore each spline component) has moved, converting
    // the unchanged world positions back to component-local space gives the correct offsets.
    for (int32 s = 0; s < SplineComponents.Num(); ++s)
    {
        USplineComponent* Spline = SplineComponents[s];
        if (!Spline) { continue; }

        Spline->Modify();
        const int32 N = CachedSplineData[s].Num();
        for (int32 i = 0; i < N; ++i)
        {
            const FSplinePointCache& Pt = CachedSplineData[s][i];
            Spline->SetSplinePointType(i, Pt.PointType, /*bUpdateSpline=*/false);
            Spline->SetLocationAtSplinePoint(i, Pt.WorldPos, ESplineCoordinateSpace::World, /*bUpdateSpline=*/false);
            Spline->SetTangentsAtSplinePoint(i, Pt.WorldArriveTangent, Pt.WorldLeaveTangent, ESplineCoordinateSpace::World, /*bUpdateSpline=*/false);
        }
        Spline->UpdateSpline();
    }

    // --- 8. Recompute the bounds box (its relative location should now be near zero) ---
    ApplyBoundsToBox();

    MarkPackageDirty();
#endif
}



void APCGActorBase::OnLocalSpaceDataRemapped_Implementation(const FTransform& LocalDeltaTransform)
{
    // Base implementation is intentionally empty.
    // Override in Blueprint to remap custom local-space data such as
    // FVector properties with ShowAsWidgets enabled:
    //   MyLocalVector = MyLocalVector + LocalDeltaTransform.GetTranslation()
}
