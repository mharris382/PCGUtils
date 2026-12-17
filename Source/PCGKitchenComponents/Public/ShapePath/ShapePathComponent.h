#pragma once
#include "CoreMinimal.h"
#include "Components/PCGPathProviderComponent.h"
#include "OverrideGraphs.h"
#include "ShapePath/ShapePathGenerator.h"
#include "ShapePathComponent.generated.h"

/**
 * A PCG path provider whose single path comes from a shape generator (circle, polygon, ...), laid out in component
 * space. Path Data, the modifier stack, regeneration and editor drawing come from UPCGPathProviderComponent.
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class PCGKITCHENCOMPONENTS_API UShapePathComponent : public UPCGPathProviderComponent
{
	GENERATED_BODY()
public:
	UShapePathComponent();

	UPROPERTY(EditAnywhere, Instanced, Category="PCG", meta=(DisplayPriority=0))
	TObjectPtr<UShapePathGenerator> Generator;

	virtual TArray<FPCGPathPoint> GetPCGPathPoints_Implementation(
		bool& bIsLocalSpace, bool& bIsLinearPath, bool& bIsClosedLoop) const override;
	const TArray<FVector>& GetGeneratedPathPoints();
	int32 GetNumPoints() const;
	bool IsClosedLoop() const;

	FVector GetPathPoint(int32 PointIndex) const;

	/** Cached output — public so the visualizer can access it directly. */
	UPROPERTY(Transient)
	TArray<FVector> CachedPoints;

	void RebuildPoints();

protected:
	virtual void OnRegister() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
