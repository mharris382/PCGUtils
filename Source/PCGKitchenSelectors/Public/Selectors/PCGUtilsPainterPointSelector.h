// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Details/PCGUtilsPointShorthands.h"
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
 * Threshold is a constant, or an attribute of the data the points stand for (FPCGUtilsElementPoints::SourceData):
 * one value per mesh from a DynMesh's @Data domain; one per bone from a GC's Bones domain or one per collection from
 * its @Data domain. Points with no data behind them (voxel cells, bare points) have nothing to read: Attribute mode
 * is then an error, never the constant.
 *
 * The Painter's values come from PCGUtilsPainter::EvaluatePainterAtPoints, which keeps them: several By Painter
 * selectors holding the same Painter resolve it once for the same points.
 *
 * The points are a canonical mesh with no triangles, so a Painter that needs triangles or DynMesh vertex IDs (By
 * Vertex ID, Random Value By Mesh Island, Selection Switch, Blur with Keep Islands Separate) fails with its own error.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsPainterPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshPainterFactoryData> Painter;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	/** The value compared with: a constant, or a number attribute of the data selected on (see the class comment). */
	UPROPERTY()
	FPCGUtilsPointShorthandDouble Threshold = FPCGUtilsPointShorthandDouble(0.5, TEXT("PainterThreshold"));

	/** For Nearly Equal / Nearly Not Equal. */
	UPROPERTY()
	double Tolerance = 0.001;

	UPROPERTY()
	EPCGPaintPointsFloatChannel Channel = EPCGPaintPointsFloatChannel::R;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;

	/** The value Value reads as: a scalar as it is, a color through Channel (0 where the Painter leaves it undefined). */
	static float ReadValue(const struct FPCGUtilsDynMeshPainterValue& Value, EPCGPaintPointsFloatChannel Channel);

	/**
	 * The threshold of every point of Points: OutThresholds.Get(PointIndex). The constant, or the attribute read from
	 * Points.SourceData (a per-bone value is given to every point of that bone). False with the exact reason in
	 * OutError when the attribute cannot be read; the constant is never used in its place.
	 */
	bool ResolveThresholds(const FPCGUtilsElementPoints& Points, TPCGUtilsPointValues<double>& OutThresholds, FText& OutError) const;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
