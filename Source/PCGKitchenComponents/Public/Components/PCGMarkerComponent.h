// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsComponentData.h"
#include "Interfaces/PCGBoundsProvider.h"
#include "Interfaces/PCGPointProvider.h"
#include "OverrideGraphs.h"
#include "Components/SceneComponent.h"
#include "Modifiers/PCGUtilsModifierStack.h"
#include "PCGMarkerComponent.generated.h"


/**
 * A box (or ellipsoid) that hands PCG one point: its transform, bounds and Point Data.
 *
 * Details panel: everything this component adds sits under one Marker header. Point Data's fields are listed
 * directly in it (its struct members use the struct's own name as their category, which the Details panel folds
 * into the owning property's category), followed by the bounds and an Editor group for how the marker draws.
 * The modifier stack keeps its own Modifiers header.
 */
UCLASS(ClassGroup="PCG", meta=(BlueprintSpawnableComponent), BlueprintType, Blueprintable)
class PCGKITCHENCOMPONENTS_API UPCGMarkerComponent : public USceneComponent, public IPCGBoundsProvider, public IPCGPointProvider, public IPCGUtilsModifierStackOwner
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UPCGMarkerComponent(const FObjectInitializer& ObjectInitializer);
	virtual bool GetPCGActorBoundingBox_Implementation(AActor* Actor, FBox& OutBounds) const override;
	virtual bool GetPCGPointData_Implementation(TArray<FPCGPoint>& OutPoints, FPointComponentData& OutPointData) const override;

public:
	/** General-purpose data used to construct the marker's output point. Shown inline under the Marker header. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker", meta=(ShowOnlyInnerProperties))
	FPointComponentData PointData;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker")
	FVector BoundsMin = FVector(-50.0f, -50.0f, -50.0f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker")
	FVector BoundsMax = FVector(50.0f, 50.0f, 50.0f);

	/** Modifiers applied, top first, to what PCG reads from this component. The component itself is never changed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modifiers", meta=(ShowOnlyInnerProperties))
	FPCGUtilsModifierStack ModifierStack;

	//~ IPCGUtilsModifierStackOwner
	virtual const FPCGUtilsModifierStack* GetModifierStack() const override { return &ModifierStack; }
	virtual FPCGUtilsModifierStack* GetMutableModifierStack() override { return &ModifierStack; }

#if WITH_EDITORONLY_DATA

	UPROPERTY(EditAnywhere, Category="Marker|Editor", meta=(DisplayName="Editor Unselected Color"))
	FLinearColor EditorUnselectedMarkerColor = FLinearColor::Gray;

	UPROPERTY(EditAnywhere, Category="Marker|Editor", meta=(DisplayName="Editor Selected Color"))
	FLinearColor EditorSelectedMarkerColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker|Editor", meta=(DisplayName="Use Point Color As Fill Color", ToolTip="When Point Data has Set Point Color enabled, use that color for the editor fill."))
	bool bUsePointColorAsEditorColor = true;

	UPROPERTY(EditAnywhere, Category="Marker|Editor", meta=(DisplayName="Fill Opacity", UIMin=0, UIMax=1))
	float EditorFillOpacity = .1f;

	/** Draw this marker as an ellipsoid fitted to its bounds instead of a box. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker|Editor", meta=(DisplayName="Draw As Ellipsoid"))
	bool bDrawAsEllipsoid = false;

	UPROPERTY(EditAnywhere, Category="Marker|Editor")
	bool bDrawUnselectedAsWireframe = true;

	UPROPERTY(EditAnywhere, Category="Marker|Editor")
	bool bDrawSelectedAsWireframe = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Marker|Editor")
	bool bRegeneratePCGOnMarkerEdits = true;

#endif

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditComponentMove(bool bFinished) override;
#endif

protected:
	UFUNCTION(BlueprintNativeEvent, Category="Editor")
	void GetEditorColors(bool& hasScriptedEditorColors, FLinearColor& UnselectedColor, FLinearColor& SelectedColor) const;
	virtual void GetEditorColors_Implementation(bool& hasScriptedEditorColors,  FLinearColor& UnselectedColor, FLinearColor& SelectedColor) const;

#if WITH_EDITOR
	void TriggerRegeneratePCGOnMarkerEdits();
#endif
};
