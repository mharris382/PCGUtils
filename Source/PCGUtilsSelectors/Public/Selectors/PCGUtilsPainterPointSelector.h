// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Elements/Points/PCGPaintPoints.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsPainterPointSelector.generated.h"

class UPCGUtilsDynMeshPainterFactoryData;

/**
 * The By Painter point selector: evaluates a Painter once at every point it is shown, the way Point | Paint does
 * (position = the point's position, normal = its up axis, LocalPosition = WorldPosition), and selects the points whose
 * value passes Comparison against Threshold. A color Painter is read through Channel; a channel the Painter leaves
 * undefined reads 0.
 *
 * The points are a canonical mesh with no triangles, so a Painter that needs triangles or DynMesh vertex IDs (By
 * Vertex ID, Random Value By Mesh Island, Selection Switch, Blur with Keep Islands Separate) fails with its own error.
 */
UCLASS(ClassGroup=(Procedural))
class PCGUTILSSELECTORS_API UPCGUtilsPainterPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshPainterFactoryData> Painter;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	UPROPERTY()
	double Threshold = 0.5;

	/** For Nearly Equal / Nearly Not Equal. */
	UPROPERTY()
	double Tolerance = 0.001;

	UPROPERTY()
	EPCGPaintPointsFloatChannel Channel = EPCGPaintPointsFloatChannel::R;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;

	/** The value Value reads as: a scalar as it is, a color through Channel (0 where the Painter leaves it undefined). */
	static float ReadValue(const struct FPCGUtilsDynMeshPainterValue& Value, EPCGPaintPointsFloatChannel Channel);

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
