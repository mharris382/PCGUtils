// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderTypes.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Engine/StaticMesh.h"

#include "PCGPrimitiveBuilders.generated.h"

/**
 * One Builder node per Geometry Script primitive type.
 *
 * Every primitive parameter below is a plain `PCG_Overridable` property on the node, which is the whole reason
 * these are separate nodes rather than one node with an inline primitive picker: PCG can only build override
 * pins from properties reflected directly on the Settings object (plus one struct level). Anything living
 * inside an inline instanced UObject is invisible to the override system, so a box's dimensions and step
 * counts could never be driven from the graph. Here they can.
 *
 * The shared Fitting block and the Builder output pin come from UPCGPrimitiveBuilderProviderSettingsBase; each
 * node only supplies its own parameters and the Geometry Script options object built from them.
 */

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape box cube bounding oriented append"))
class PCGKITCHENDYNMESH_API UPCGBoxBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("BoxBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionX = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionY = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionZ = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsX = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsY = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsZ = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape sphere ball lat long box append"))
class PCGKITCHENDYNMESH_API UPCGSphereBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SphereBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Radius = 50.0f;

	/** LatLong is the classic latitude/longitude sphere; Box projects a subdivided cube. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsSphereTopology Topology = EPCGUtilsSphereTopology::LatLong;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "2",
		EditCondition = "Topology==EPCGUtilsSphereTopology::LatLong", EditConditionHides))
	int32 StepsPhi = 10;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3",
		EditCondition = "Topology==EPCGUtilsSphereTopology::LatLong", EditConditionHides))
	int32 StepsTheta = 16;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1",
		EditCondition = "Topology==EPCGUtilsSphereTopology::Box", EditConditionHides))
	int32 StepsX = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1",
		EditCondition = "Topology==EPCGUtilsSphereTopology::Box", EditConditionHides))
	int32 StepsY = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1",
		EditCondition = "Topology==EPCGUtilsSphereTopology::Box", EditConditionHides))
	int32 StepsZ = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Center;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape capsule pill append"))
class PCGKITCHENDYNMESH_API UPCGCapsuleBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("CapsuleBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Radius = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float LineLength = 75.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "2"))
	int32 HemisphereSteps = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 CircleSteps = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 SegmentSteps = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape cylinder tube append"))
class PCGKITCHENDYNMESH_API UPCGCylinderBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("CylinderBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Radius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Height = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 RadialSteps = 12;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 HeightSteps = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bCapped = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

/**
 * A star prism: Points tips at Outer Radius alternating with notches at Inner Radius in local XY, extruded along +Z by
 * Height. At Rotation 0 the first tip points along local +X; positive Rotation turns it counter-clockwise seen from +Z
 * (towards +Y). Each cap is a fan of triangles from a vertex at its centre. Geometry Script has no star, so this one
 * primitive is generated by PCGUtils (Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.h); everything else (the
 * Fitting block, the Builder output, Copy Builders, Refit, Retarget) is shared with the other Builders.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape star pentagram points spikes badge", PCGUtilsDoc="PCGUtilsDynMesh/PrimitiveBuilder.md"))
class PCGKITCHENDYNMESH_API UPCGStarBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("StarBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Validates the star's settings (each failed rule is its own graph error) before building the Builder. */
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** Number of tips. At least 3. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 Points = 5;

	/** Distance from the centre to each tip. Greater than 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float OuterRadius = 50.0f;

	/** Distance from the centre to each notch between two tips. Greater than 0 and less than Outer Radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float InnerRadius = 20.0f;

	/** Thickness along +Z. 0 makes a flat star: one face looking up +Z, no walls and no bottom (an open surface). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Height = 20.0f;

	/** Extra rings of vertices up the walls, as Builder | Cylinder's Height Steps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 HeightSteps = 0;

	/** Degrees about local Z. At 0 the first tip points along +X; positive turns it towards +Y. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	float Rotation = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	/**
	 * PolyGroup Mode: Per Face (default) gives each cap one group and each wall column (one outline segment, full
	 * height) one group, so Select | PolyGroup Edges finds the tip and notch verticals and the cap rims. Per Quad gives
	 * every wall quad its own group; Single Group puts everything in group 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

	/**
	 * Only on Stars saved before 2026-12-07. Per Face then puts every wall in one PolyGroup, the old layout, so group
	 * borders do not separate the walls and Select | PolyGroup Edges finds only the cap rims. Untick it for one group
	 * per wall column. Wall group 0 and cap groups 1 and 2 keep their IDs either way. New nodes never have it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deprecated",
		meta = (DisplayName = "Shared Wall PolyGroup (Legacy)", EditCondition = "bLegacySharedWallGroup", EditConditionHides, HideEditConditionToggle))
	bool bLegacySharedWallGroup = false;

	/** What PostLoad applies to a Star saved before FPCGUtilsCustomVersion::StarWallColumnGroups. */
	void ApplyStarWallGroupLegacyLoadDefaults() { bLegacySharedWallGroup = true; }

	//~Begin UObject interface
	/** Records FPCGUtilsCustomVersion so PostLoad can tell Stars saved before the wall-column groups. */
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	//~End UObject interface

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

/**
 * A Builder whose shape is a Static Mesh asset, read at one LOD through the plugin's Static Mesh brush cache. It is a
 * leaf like the primitive Builders: no geometry until DynMesh | Copy Builders, and it takes part in Builder | Refit,
 * Builder | Retarget and every deferred process exactly as they do. Its natural frame is the asset's own axes and
 * pivot, and its natural bounds are the bounding box of the mesh read at that LOD, so the shared Fitting block scales
 * and aligns that box into each seed (Uniform Min fit centred, by default) and Orientation reorders the asset's axes.
 * The realised mesh keeps the asset's material IDs and carries its material slots.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders deferred create realize shape static mesh asset emblem logo detail", PCGUtilsDoc="PCGUtilsDynMesh/PrimitiveBuilder.md"))
class PCGKITCHENDYNMESH_API UPCGStaticMeshBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
	/** DynMesh | From Static Mesh already makes a DynMesh from an asset. */
	virtual bool OffersDynMeshOutput() const override { return false; }

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("StaticMeshBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/** Loads and reads the asset through the brush cache, which is game-thread only. */
	virtual bool RequiresMainThread(FPCGContext* InContext) const override { return true; }

	/** Validates the source (each failed rule is its own graph error) and reads it before building the Builder. */
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** The Static Mesh asset to build from. Required. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	TSoftObjectPtr<UStaticMesh> StaticMesh;

	/**
	 * Which LOD to read. 0 reads the highest-quality source mesh (as Get Static Mesh Data does, sharing its cache
	 * entries); 1 and above read that render LOD. Must be less than the asset's LOD count.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 LODIndex = 0;

	/**
	 * Warn when the mesh read is not closed (it has boundary edges, which is also how a non-manifold edge arrives).
	 * A union or other boolean with an open mesh gives poor results. The mesh is never repaired here.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bWarnIfNotClosed = true;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape cone frustum append"))
class PCGKITCHENDYNMESH_API UPCGConeBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("ConeBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float BaseRadius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float TopRadius = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Height = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 RadialSteps = 12;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 HeightSteps = 4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bCapped = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape torus donut ring append"))
class PCGKITCHENDYNMESH_API UPCGTorusBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("TorusBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float MajorRadius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float MinorRadius = 25.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 MajorSteps = 16;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 MinorSteps = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EGeometryScriptPrimitiveOriginMode Origin = EGeometryScriptPrimitiveOriginMode::Base;

	/** Controls revolve angle/direction; RevolveDegrees < 360 produces a partial torus arc. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptRevolveOptions RevolveOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape rectangle rect quad plane xy append"))
class PCGKITCHENDYNMESH_API UPCGRectangleBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("RectangleBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionX = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionY = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsWidth = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsHeight = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape rounded rectangle rect quad plane xy append"))
class PCGKITCHENDYNMESH_API UPCGRoundedRectangleBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("RoundedRectangleBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionX = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float DimensionY = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float CornerRadius = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsWidth = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 StepsHeight = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1"))
	int32 StepsRound = 4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape disc circle pie annulus append"))
class PCGKITCHENDYNMESH_API UPCGDiscBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DiscBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Radius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3"))
	int32 AngleSteps = 16;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	int32 SpokeSteps = 0;

	/** Degrees; a StartAngle/EndAngle range under a full 360 produces a partial disc / pie wedge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	float StartAngle = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	float EndAngle = 360.0f;

	/** Radius of a central hole; produces a ring/annulus when greater than zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float HoleRadius = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape linear stairs steps staircase append"))
class PCGKITCHENDYNMESH_API UPCGLinearStairsBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("LinearStairsBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float StepWidth = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float StepHeight = 20.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float StepDepth = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1"))
	int32 NumSteps = 8;

	/** If true, each step is a floating slab instead of a solid stacked staircase. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bFloating = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(Keywords="DynMesh Builder Build Builders primitive deferred create realize shape curved spiral stairs steps staircase append"))
class PCGKITCHENDYNMESH_API UPCGCurvedStairsBuilderSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("CurvedStairsBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float StepWidth = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float StepHeight = 20.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float InnerRadius = 150.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	float CurveAngle = 90.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1"))
	int32 NumSteps = 8;

	/** If true, each step is a floating slab instead of a solid stacked staircase. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bFloating = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Options", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptPrimitiveOptions PrimitiveOptions;

protected:
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override;
};
