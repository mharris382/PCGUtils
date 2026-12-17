#pragma once

#include "CoreMinimal.h"
#include "Components/SplineComponent.h"
#include "Data/PCGUtilsComponentData.h"
#include "Interfaces/PCGPathProvider.h"
#include "OverrideGraphs.h"
#include "Modifiers/PCGUtilsModifierStack.h"
#include "PCGSplineComponent.generated.h"

enum class ESplineLoopMode : uint8
{
	UserControlled,
	ClosedLoopOnly,
	OpenLoopOnly
};

UCLASS(ClassGroup = "PCG", meta = (BlueprintSpawnableComponent), BlueprintType, Blueprintable)
class PCGKITCHENCOMPONENTS_API UPCGSplineComponent : public USplineComponent, public IPCGPathProvider, public IPCGUtilsModifierStackOwner
{
	GENERATED_BODY()

public:
	UPCGSplineComponent(const FObjectInitializer& ObjectInitializer);
	virtual void PostLoad() override;
	virtual void OnComponentCreated() override;


	UFUNCTION(BlueprintNativeEvent, Category = "PCG|Spline")
	void OnUpdatedSpline();
	void OnUpdatedSpline_Implementation() { }

	/** Standardized path data used by PCG path getter elements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG",
		meta = (DisplayPriority = 0, ShowOnlyInnerProperties, SkipUCSModifiedProperties))
	FPathComponentData PathData;

	/** Modifiers applied, top first, to what PCG reads from this component. The component itself is never changed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modifiers", meta=(ShowOnlyInnerProperties))
	FPCGUtilsModifierStack ModifierStack;

	//~ IPCGUtilsModifierStackOwner
	virtual const FPCGUtilsModifierStack* GetModifierStack() const override { return &ModifierStack; }
	virtual FPCGUtilsModifierStack* GetMutableModifierStack() override { return &ModifierStack; }

	/** Extra interior samples added to curved spline segments when producing path points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "PCG", meta = (ClampMin = 0, UIMin = 0))
	int32 PathSubdivisionCount = 2;

	virtual TArray<FPCGPathPoint> GetPCGPathPoints_Implementation(
		bool& bIsLocalSpace, bool& bIsLinearPath, bool& bIsClosedLoop) const override;
	virtual FPathComponentData GetPathData_Implementation() const override { return PathData; }


	// Legacy fields are intentionally retained for asset migration.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG|Deprecated", meta = (DepricatedProperty, DepricationMessage="UsePathData Version"))
	FPCGOverrideGraph PreProcessSplineGraph;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG|Deprecated", meta = (DepricatedProperty, DepricationMessage="UsePathData Version"))
	float Height = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG|Deprecated", meta = ( ToolTip = "General Purpose path ID. intended use case is to make it easy to union grouped path into single path", DeprecatedProperty, DepricationMessage="UsePathData Version"))
	int32 GroupID = 0;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG|Deprecated", meta = (InlineEditConditionToggle))
	bool bSetPathDensity = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG|Deprecated", meta = (EditCondition="bSetPathDensity", UIMin=0, UIMax=1, DeprecatedProperty, DepricationMessage="UsePathData Version"))
	float PathDensity = 1.0f;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG|Deprecated", meta = (InlineEditConditionToggle))
	bool bSetPathColor = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category= "PCG|Deprecated", meta = (EditCondition="bSetPathColor", DeprecatedProperty, DepricationMessage="UsePathData Version"))
	FLinearColor PathColor = FLinearColor(1.0f, 1.0f, 1.0f);
	
#if WITH_EDITORONLY_DATA
			
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG|Editor")
	bool bRegeneratePCGOnSplineEdits = true;

	/**
	 * Draw the spline in its Path Color: Editor Spline Unselected Color follows PCG > Path Color. Only works while
	 * Path Color is checked; otherwise the editor colours are left as they are.
	 */
	UPROPERTY(EditAnywhere, Category = "Editor", AdvancedDisplay)
	bool bEditorSplineColorsMatchPathColor = true;

	/**
	 * Show the path's width in the viewport: turns on Scale Visualization Width and sets it from PCG > PathWidth
	 * (half the width on each side of the spline). Only works while PathWidth is checked; otherwise Scale
	 * Visualization is left as it is.
	 */
	UPROPERTY(EditAnywhere, Category = "Editor", AdvancedDisplay, meta = (DisplayName = "Enable Scale Visualization from Path Width"))
	bool bScaleVisualizationFromPathWidth = true;

#endif

	UFUNCTION(BlueprintNativeEvent, Category = "Spline|Editor")
	void GetSplineEditorColors(bool& bHasScriptedEditorColors, FLinearColor& UnselectedColor, FLinearColor& SelectedColor, FLinearColor& TangentColor) const;
	virtual void GetSplineEditorColors_Implementation(bool& bHasScriptedEditorColors, FLinearColor& UnselectedColor, FLinearColor& SelectedColor, FLinearColor& TangentColor) const;

#if WITH_EDITOR
	
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditComponentMove(bool bFinished) override;
	virtual bool CanEditChange(const FProperty* InProperty) const override;

	/** Applies Editor Spline Colors Match Path Color and Enable Scale Visualization from Path Width. */
	void SyncEditorVisualsWithPathData();
	
#endif
	
protected:
	virtual ESplineLoopMode GetSplineLoopMode() { return ESplineLoopMode::UserControlled; }

private:
	UPROPERTY()
	bool bPathDataMigrated = false;
};
