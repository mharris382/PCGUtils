#pragma once
#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Data/PCGUtilsComponentData.h"
#include "Interfaces/PCGBoundsProvider.h"
#include "Interfaces/PCGPathProvider.h"
#include "OverrideGraphs.h"
#include "ShapePath/ShapePathGenerator.h"
#include "Modifiers/PCGUtilsModifierStack.h"
#include "ShapePathComponent.generated.h"

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class PCGUTILSCOMPONENTS_API UShapePathComponent : public USceneComponent, public IPCGPathProvider, public IPCGBoundsProvider, public IPCGUtilsModifierStackOwner
{
	GENERATED_BODY()
public:
	UShapePathComponent();

	UPROPERTY(EditAnywhere, Instanced, Category="PCG",meta  = (DisplayPriority=0))
	TObjectPtr<UShapePathGenerator> Generator;

	/** Standardized path data used by PCG path getter elements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG", meta = (DisplayPriority=1, ShowOnlyInnerProperties))
	FPathComponentData PathData;

	/** Modifiers applied, top first, to what PCG reads from this component. The component itself is never changed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modifiers", meta=(ShowOnlyInnerProperties))
	FPCGUtilsModifierStack ModifierStack;

	//~ IPCGUtilsModifierStackOwner
	virtual const FPCGUtilsModifierStack* GetModifierStack() const override { return &ModifierStack; }
	virtual FPCGUtilsModifierStack* GetMutableModifierStack() override { return &ModifierStack; }

	virtual TArray<FPCGPathPoint> GetPCGPathPoints_Implementation(
		bool& bIsLocalSpace, bool& bIsLinearPath, bool& bIsClosedLoop) const override;
	virtual FPathComponentData GetPathData_Implementation() const override { return PathData; }
	const TArray<FVector>& GetGeneratedPathPoints();
	int32 GetNumPoints() const;
	bool IsClosedLoop() const;
	virtual bool GetPCGActorBoundingBox_Implementation(AActor* Actor, FBox& OutBounds) const override;
	
	
	FVector GetPathPoint(int32 PointIndex) const;

	/** Cached output — public so the visualizer can access it directly. */
	UPROPERTY(Transient)
	TArray<FVector> CachedPoints;

	
	
	void RebuildPoints();

protected:
	virtual void OnRegister() override;
	
#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG|Editor", AdvancedDisplay)
	bool bAllowRegeneratePCGOnEdits = true;
#endif
#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	virtual void PostEditComponentMove(bool bFinished) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
