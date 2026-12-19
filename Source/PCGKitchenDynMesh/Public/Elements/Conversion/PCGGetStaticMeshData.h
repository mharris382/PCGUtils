#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Data/PCGUtilsComponentData.h"
#include "Elements/PCGDataFromActor.h"
#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "PCGUtilsDynMeshNodeColor.h"

#include "PCGGetStaticMeshData.generated.h"

UENUM()
enum class EPCGUtilsStaticMeshSource : uint8
{
	StaticMeshComponents UMETA(DisplayName="Static Mesh Components"),
	InstancedStaticMeshComponents UMETA(DisplayName="Instanced Static Mesh Components"),
	All UMETA(DisplayName="All Meshes")
};

UENUM()
enum class EPCGUtilsMeshCollisionRequirement : uint8
{
	AnyEnabled UMETA(DisplayName="Any Collision"),
	Query UMETA(DisplayName="Query Collision"),
	Physics UMETA(DisplayName="Physics Collision"),
	QueryAndPhysics UMETA(DisplayName="Query and Physics Collision")
};

/**
 * What Get Static Mesh Data put on its one output pin before its outputs became two independent switches (Enable
 * Points Output, Enable DynMesh Output). Kept so nodes saved with it load with the output they had.
 */
UENUM()
enum class EPCGUtilsStaticMeshOutput : uint8
{
	/** One point data per mesh component: one point per component, or one per instance for an instanced component. */
	Points,
	/** The meshes themselves as DynMesh data, placed where they are in the level. Same result as feeding the points to DynMesh | From Points. */
	DynMesh UMETA(DisplayName="DynMesh")
};

/** How the DynMesh output of Get Static Mesh Data groups the meshes it found. A mesh is one component, or one instance of an instanced component. */
UENUM()
enum class EPCGUtilsStaticMeshMergeBehavior : uint8
{
	/** One DynMesh per mesh. */
	None,
	/** One DynMesh holding every mesh. */
	All,
	/** One DynMesh per island of meshes whose oriented bounding boxes overlap, directly or through other meshes. */
	ByOverlapping UMETA(DisplayName="By Overlapping")
};

/** Which geometry of each Static Mesh the DynMesh output of Get Static Mesh Data converts. */
UENUM()
enum class EPCGUtilsStaticMeshSourceQuality : uint8
{
	/**
	 * The most detailed geometry available (the default, and the behaviour before this setting existed). In the editor:
	 * the Hi-Res source model when the asset has one, otherwise source model LOD 0, which for a Nanite mesh is the full
	 * imported mesh, not its fallback. In a cooked build: render LOD 0, which for a Nanite mesh is its fallback and
	 * needs Allow CPU Access.
	 */
	FullDetail UMETA(DisplayName="Full Detail"),
	/**
	 * Render LOD 0. For a Nanite mesh that is its fallback mesh (built from the asset's Nanite fallback settings), so a
	 * million-triangle Nanite source arrives at its fallback's triangle count with no simplification. For a non-Nanite
	 * mesh it is LOD 0 as rendered. The same in the editor and in a cooked build (which needs Allow CPU Access).
	 */
	NaniteFallback UMETA(DisplayName="Nanite Fallback"),
	/** Render LOD at LOD Index, clamped to the LODs the asset has (with a warning). Needs Allow CPU Access in a cooked build. */
	RenderLOD UMETA(DisplayName="Render LOD"),
	/**
	 * Full Detail, simplified once per asset by the DynMesh | Simplify code and cached, so moving or adding components
	 * never simplifies again. Simplification runs on the asset at its own size, so lengths and tolerances are in the
	 * asset's units; each placement's scale is applied afterwards.
	 */
	Simplified
};

class UStaticMesh;
class UStaticMeshComponent;
struct FStaticMeshBrushProcessing;

/** One mesh found by Get Static Mesh Data: a component, or one instance of an instanced component. */
struct FPCGUtilsStaticMeshPlacement
{
	UStaticMesh* StaticMesh = nullptr;
	UStaticMeshComponent* Component = nullptr;
	FTransform WorldTransform = FTransform::Identity;
};

/** Collects static mesh components or individual instanced mesh instances as point data, or as DynMesh data. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Actor Data",
	meta=(Keywords="static mesh component actor data points DynMesh copy from"))
class PCGKITCHENDYNMESH_API UPCGGetStaticMeshDataSettings : public UPCGDataFromActorSettings
{
	GENERATED_BODY()

public:
	UPCGGetStaticMeshDataSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("PCGKitchen|GetStaticMeshData")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	virtual EPCGDataType GetDataFilter() const override
	{
		return bOutputPoints ? EPCGDataType::Point : EPCGDataType::DynamicMesh;
	}

	//~Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	//~End UObject interface

	/** Output pin labels. Both are fixed, so wires survive switching either output on or off. */
	static const FName PointsPinLabel;
	static const FName DynMeshPinLabel;

	/** Static mesh mode excludes ISMs; instanced mode emits one point per instance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsStaticMeshSource MeshSource = EPCGUtilsStaticMeshSource::StaticMeshComponents;

	/**
	 * Adds the Points pin: one point data per mesh component, with one point per component or one per instance of an
	 * instanced component. Independent of Enable DynMesh Output; with both on the meshes are found once and feed both.
	 * Not overridable: it decides whether the pin exists.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", meta=(DisplayName="Enable Points Output"))
	bool bOutputPoints = true;

	/**
	 * Adds the DynMesh pin: the meshes themselves as DynMesh data, placed where they are in the level and grouped by
	 * Merge Behavior. Independent of Enable Points Output. Not overridable: it decides whether the pin exists.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(DisplayName="Enable DynMesh Output"))
	bool bOutputDynMesh = false;

	/** Which geometry of each Static Mesh is converted. Full Detail is the most detailed; the others trade detail for speed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh", EditConditionHides))
	EPCGUtilsStaticMeshSourceQuality SourceQuality = EPCGUtilsStaticMeshSourceQuality::FullDetail;

	/** Render LOD only. The render LOD to read; an index past the asset's last LOD reads its last LOD, with a warning. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable, ClampMin="0", UIMin="0",
		EditCondition="bOutputDynMesh && SourceQuality == EPCGUtilsStaticMeshSourceQuality::RenderLOD", EditConditionHides))
	int32 LODIndex = 1;

	/** Simplified only. How each Static Mesh is simplified, as on DynMesh | Simplify. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh && SourceQuality == EPCGUtilsStaticMeshSourceQuality::Simplified", EditConditionHides))
	FPCGDynMeshSimplifyParameters Simplify;

	/**
	 * Simplified only. Simplify only meshes with more triangles than this, so low-poly meshes pass through untouched.
	 * 0 simplifies every mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable, ClampMin="0", UIMin="0",
		EditCondition="bOutputDynMesh && SourceQuality == EPCGUtilsStaticMeshSourceQuality::Simplified", EditConditionHides))
	int32 SimplifyAboveTriangleCount = 0;

	/**
	 * Nanite Fallback and Render LOD only. Render data is split at UV seams and hard normals, so it reads as open
	 * patches; this welds the coincident edges back together so a union or other boolean sees a closed surface.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh && (SourceQuality == EPCGUtilsStaticMeshSourceQuality::NaniteFallback || SourceQuality == EPCGUtilsStaticMeshSourceQuality::RenderLOD)", EditConditionHides))
	bool bWeldRenderDataSeams = true;

	/**
	 * Which meshes end up in the same DynMesh. All (one DynMesh) by default since 2026-12-09; nodes saved before then
	 * keep None, the default they were made with.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh", EditConditionHides))
	EPCGUtilsStaticMeshMergeBehavior MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::All;

	/**
	 * By Overlapping only. Grows every mesh's bounding box by this distance (cm) on each side before testing, so
	 * meshes that nearly touch still count as one island. Negative values require a deeper overlap.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh && MergeBehavior == EPCGUtilsStaticMeshMergeBehavior::ByOverlapping", EditConditionHides))
	double OverlapPadding = 0.0;

	/**
	 * Unions each output DynMesh with itself, so meshes that pass through each other become one solid. The result is
	 * kept for the editor session and reused while the group's meshes, their placement relative to each other and
	 * these options stay the same; reimporting or editing one of the Static Meshes rebuilds only the groups that use it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh", EditConditionHides))
	bool bSelfUnion = false;

	/** Geometry Script self-union options, as on DynMesh | Self Union. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh && bSelfUnion", EditConditionHides))
	FGeometryScriptMeshSelfUnionOptions SelfUnionOptions;

	/** The meshes are found in world space and DynMesh data is in the PCG target actor's local space by convention: convert each DynMesh into that space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Space", meta=(PCG_Overridable,
		EditCondition="bOutputDynMesh", EditConditionHides))
	bool bConvertToLocalSpace = true;

	/**
	 * Before Enable Points Output and Enable DynMesh Output, the one output pin carried either points or DynMesh data.
	 * Read once when an older node loads (PostLoad sets the two switches from it); not used afterwards.
	 */
	UPROPERTY()
	EPCGUtilsStaticMeshOutput OutputMode = EPCGUtilsStaticMeshOutput::Points;

	/** The cache processing the DynMesh output reads each Static Mesh with, at LOD Index (already clamped) when Render LOD. */
	FStaticMeshBrushProcessing MakeSourceProcessing(int32 ClampedLODIndex) const;

	/** Sets the two output switches from OutputMode, as an older node had them. Public for tests. */
	void ApplyLegacyOutputMode();

#if WITH_EDITOR
	/** Renames an older node's one "Out" pin to the pin of the output it carried, keeping its wires. Public for tests. */
	void RenameLegacyOutputPin(UPCGNode* InOutNode) const;
#endif

	/** True when this object was saved before the two output switches existed. */
	bool UsesLegacyOutputMode() const;

	/** Excludes components tagged "PCG Generated Debug Component". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable))
	bool bFilterPCGDebugComponents = true;

	/** Requires the component to be visible and not hidden in game. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable))
	bool bFilterHiddenComponents = false;

	/** Enables collision matching for both static and instanced mesh components. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable))
	bool bFilterByCollision = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision", EditConditionHides))
	EPCGUtilsMeshCollisionRequirement CollisionRequirement = EPCGUtilsMeshCollisionRequirement::AnyEnabled;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision", EditConditionHides))
	bool bMatchCollisionProfile = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision && bMatchCollisionProfile", EditConditionHides))
	FName CollisionProfileName = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision", EditConditionHides))
	bool bMatchObjectType = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision && bMatchObjectType", EditConditionHides))
	TEnumAsByte<ECollisionChannel> ObjectType = ECC_WorldStatic;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision", EditConditionHides))
	bool bMatchTraceResponse = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision && bMatchTraceResponse", EditConditionHides))
	TEnumAsByte<ECollisionChannel> TraceChannel = ECC_Visibility;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable, EditCondition="bFilterByCollision && bMatchTraceResponse", EditConditionHides))
	TEnumAsByte<ECollisionResponse> TraceResponse = ECR_Block;

	/**
	 * Attribute that receives the Static Mesh asset, as a soft object path. Optional: None writes nothing. On points
	 * it is what DynMesh | From Points reads. On a DynMesh it is written to @Data when every mesh in it is the same
	 * asset. Material attributes below are written to points only; a DynMesh carries its materials itself.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output")
	FName MeshOutputAttributeName = FName(TEXT("Mesh"));

	/** Points output only: writes the component's materials as soft object path attributes on its points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", meta=(InlineEditConditionToggle))
	bool bExtractMeshMaterials = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", meta=(EditCondition="bExtractMeshMaterials", ClampMin="1", UIMin="1", ToolTip="Points output only. Maximum number of mesh materials to extract. When greater than one, a zero-based number is appended to the material attribute name. When set to one, the attribute name is used as-is."))
	int32 MaxMaterialCount = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", meta=(EditCondition="bExtractMeshMaterials", ToolTip="Points output only. Optional attribute (soft object path, one per material slot) that receives the component's materials. When Max Material Count is greater than one, a zero-based number is appended to this name. When set to one, this name is used as-is."))
	FName MaterialOutputAttributeName = FName(TEXT("Material"));

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FGetComponentDataSettings ComponentSettings;

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

#if WITH_EDITOR
	virtual bool DisplayModeSettings() const override { return false; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
		TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif
};

class PCGKITCHENDYNMESH_API FPCGGetStaticMeshDataElement : public FPCGDataFromActorElement
{
public:
	/** Every mesh on FoundActor that passes the node's filters, in component order then instance order. */
	static void GatherPlacements(const FPCGContext* Context, const UPCGGetStaticMeshDataSettings* Settings, AActor* FoundActor,
		TArray<FPCGUtilsStaticMeshPlacement>& OutPlacements);

	/** The Points output for one actor's placements: one point data per component, on the Points pin. Reads no mesh geometry. */
	static void EmitPoints(FPCGContext* Context, const UPCGGetStaticMeshDataSettings* Settings, AActor* FoundActor,
		TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements);

protected:
	virtual void ProcessActors(FPCGContext* Context, const UPCGDataFromActorSettings* Settings, const TArray<AActor*>& FoundActors,
		TArray<FPCGTaskId>& OutDynamicDependencies) const override;
	virtual void ProcessActor(
		FPCGContext* Context,
		const UPCGDataFromActorSettings* Settings,
		AActor* FoundActor) const override;
};
