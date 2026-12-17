// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Generators/MeshShapeGenerator.h"

#include "PCGStarPrimitive.generated.h"

namespace PCGUtilsStarPrimitive
{
	/**
	 * A star prism: Points tips at Outer Radius alternating with Points notches at Inner Radius in local XY, the first tip
	 * on +X turned by Rotation degrees counter-clockwise seen from +Z, extruded from Z 0 to Height. Each cap is a
	 * triangle fan from a centre vertex (one vertex at the cap centre joined to all 2 * Points outline vertices); each
	 * wall face is a flat quad with its own normals, so the edges at tips and notches stay hard. Height 0 makes a flat
	 * star: the top fan only, facing +Z.
	 *
	 * Vertices: (HeightSteps + 2) rings of 2 * Points, plus 2 centres (flat: 2 * Points + 1).
	 * Triangles: 4 * Points * (HeightSteps + 1) on the walls plus 2 * Points per cap (flat: 2 * Points).
	 * Polygroups as the engine cylinder: one per cap and one per wall column (the whole height of one outline segment), so
	 * the group borders are the tip and notch verticals and the cap rims. Groups are numbered from 1 in the order the
	 * faces are made: wall columns, then top cap, then bottom cap (Copy Builders renumbers in that order, so Builder
	 * chains and realised meshes agree). bPolygroupPerQuad gives one group per wall quad instead, numbered the same way;
	 * bSharedWallGroup is the layout before 2026-12-07: every wall in group 0, caps 1 and 2.
	 */
	class PCGKITCHENDYNMESH_API FStarGenerator : public UE::Geometry::FMeshShapeGenerator
	{
	public:
		int32 Points = 5;
		double OuterRadius = 50.0;
		double InnerRadius = 20.0;
		double Height = 20.0;
		int32 HeightSteps = 0;
		double RotationDegrees = 0.0;
		bool bPolygroupPerQuad = false;
		bool bSharedWallGroup = false;

		/** Outline vertex Index (0 .. 2 * Points - 1) in local XY: even indices are tips, odd are notches. */
		FVector2d OutlinePoint(int32 Index) const;

		virtual UE::Geometry::FMeshShapeGenerator& Generate() override;
	};
}

/**
 * The options object behind Builder | Star: the same role UPCGCreatePrimitiveCylinderSettings plays for the cylinder.
 * Geometry Script has no star, so AppendPrimitive runs PCGUtilsStarPrimitive::FStarGenerator and applies the shared
 * primitive options (polygroup mode, flip orientation, material ID) the way Geometry Script's AppendCylinder does.
 * Not exposed on any node of its own.
 */
UCLASS(DisplayName = "Star")
class PCGKITCHENDYNMESH_API UPCGCreatePrimitiveStarSettings : public UPCGCreatePrimitiveSettingsBase
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star", meta = (ClampMin = "3"))
	int32 Points = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star", meta = (ClampMin = "0"))
	float OuterRadius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star", meta = (ClampMin = "0"))
	float InnerRadius = 20.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star", meta = (ClampMin = "0"))
	float Height = 20.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star", meta = (ClampMin = "0"))
	int32 HeightSteps = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star")
	float Rotation = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Star")
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	/**
	 * Only on Stars saved before 2026-12-07: Per Face puts every wall in one PolyGroup (the old layout) instead of one
	 * group per wall column. Untick for the new layout.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deprecated",
		meta = (DisplayName = "Shared Wall PolyGroup (Legacy)", EditCondition = "bLegacySharedWallGroup", EditConditionHides, HideEditConditionToggle))
	bool bLegacySharedWallGroup = false;

	virtual void AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const override;

	//~Begin UObject interface
	/** Records FPCGUtilsCustomVersion; an inline Star in a withdrawn Create Primitive node is migrated in PostLoad. */
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	//~End UObject interface
};
