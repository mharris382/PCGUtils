// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "PCGCommon.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionToDynMesh.generated.h"

namespace PCGGeometryCollectionToDynMeshConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName MeshOutputPin = TEXT("DynMesh");

	/**
	 * Default name of the per-bone PolyGroup layer written on the output mesh. Read it back with Select by
	 * PolyGroup's Group Layer Name field to isolate individual fracture pieces once you are back in DynMesh.
	 */
	inline const FName DefaultBonePolygroupLayer = TEXT("GC_Bone");
}

/** How many meshes the conversion produces. */
UENUM()
enum class EPCGGeometryCollectionToDynMeshOutputMode : uint8
{
	/** Every piece appended into one mesh, distinguishable afterwards by the per-bone PolyGroup layer. */
	Combined UMETA(DisplayName="Combined"),

	/** One DynMesh per fracture piece, each carrying the identity of the piece it came from. */
	PerPiece UMETA(DisplayName="Per Piece")
};

/** Which space the output mesh's vertices are in. */
UENUM()
enum class EPCGGeometryCollectionToDynMeshSpace : uint8
{
	/** The collection's own space, which is the source DynMesh's local space. Pieces stay where they are. */
	Collection UMETA(DisplayName="Collection"),

	/** Each piece about its own origin, discarding where it sits. Only meaningful with Per Piece. */
	PieceLocal UMETA(DisplayName="Piece Local")
};

/** How Combined output gets rid of the faces where pieces touch. */
UENUM()
enum class EPCGGeometryCollectionInteriorFaces : uint8
{
	/** Keep every face: the pieces stay separate closed shells (the default, and what this node always did). */
	Keep UMETA(DisplayName="Keep"),

	/**
	 * Drop the faces the collection flags as internal (the cut faces fracture creates), then weld the seams the
	 * pieces' outer faces leave. Exact and cheap, and keeps every exterior face's PolyGroups, materials, UVs and
	 * colours untouched. Correct only while the pieces sit where they were cut: a moved, exploded or missing
	 * piece leaves a hole, which is warned about (with the open-edge count).
	 */
	ByInternalFlag UMETA(DisplayName="By Internal Flag"),

	/**
	 * Self-union the combined pieces (DynMesh | Self Union with its default options): faces with solid on both
	 * sides go, wherever the pieces are. Correct for moved or overlapping pieces; slower, and faces along a new
	 * seam are re-triangulated (they inherit attributes from the face they were split from).
	 */
	ByUnion UMETA(DisplayName="By Union"),

	/**
	 * By Internal Flag when it leaves a closed result, otherwise By Union. Logs which it chose and why.
	 */
	Auto UMETA(DisplayName="Auto")
};

/** How a bone's color or density joins the vertex color a piece already has. */
UENUM(BlueprintType)
enum class EPCGGeometryCollectionVertexColorBlend : uint8
{
	Replace UMETA(ToolTip="The bone's value replaces the vertex color."),
	Multiply UMETA(ToolTip="Vertex color times the bone's value. White vertices take the bone's value; painted shading stays."),
	Add UMETA(ToolTip="Vertex color plus the bone's value. Not clamped."),
	Average UMETA(ToolTip="Halfway between the two."),
	Min UMETA(DisplayName="Darken (Min)", ToolTip="The smaller of the two, per channel."),
	Max UMETA(DisplayName="Lighten (Max)", ToolTip="The larger of the two, per channel.")
};

/** One channel of a vertex color. */
UENUM(BlueprintType)
enum class EPCGGeometryCollectionVertexColorChannel : uint8
{
	Red,
	Green,
	Blue,
	Alpha
};

/**
 * Converts the surviving Geometry Collection pieces back to DynMesh, preserving fracture-piece identity and
 * interior/exterior surface tagging as named PolyGroup layers.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection To Mesh Fracture GC Piece Split From DynMesh Convert GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionToDynMeshSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCToDynMesh"); }
	/** A data bridge: the icon says everything the node does, so it draws compact with no title text. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/**
	 * One mesh for the whole collection, or one per piece.
	 *
	 * Per Piece is what you want when the pieces are going to be placed, instanced or processed individually -
	 * each output carries the bone it came from, so a later selection can still be resolved against the
	 * collection. Combined is the round-trip form: one solid with a cavity in it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionToDynMeshOutputMode OutputMode = EPCGGeometryCollectionToDynMeshOutputMode::Combined;

	/**
	 * Piece Local re-centres each piece on its own bone origin, discarding where it sat in the collection.
	 * Use it when the pieces are about to be placed somewhere else anyway.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	EPCGGeometryCollectionToDynMeshSpace Space = EPCGGeometryCollectionToDynMeshSpace::Collection;

	/** Weld edges at normal/UV/colour seams so they behave as one edge during later processing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bWeldVertices = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bPreserveIsolatedVertices = false;

	/**
	 * Also emit faces the collection marks hidden.
	 *
	 * Off by default and normally correct: hidden faces are surface nothing is meant to see. Turning it on
	 * also keeps the "GeometryCollectionVisibleFaces" PolyGroup layer, so they can be told apart afterwards.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bIncludeHiddenFaces = false;

	/**
	 * Write each source bone's index into a named PolyGroup layer, so fracture pieces stay individually
	 * selectable in the DynMesh ecosystem. Values are indices into the *incoming* collection state - after a
	 * Prune, bones are reindexed, so these are post-prune indices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups", meta=(PCG_Overridable))
	bool bSetPolygroupPerBone = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups",
		meta=(PCG_Overridable, EditCondition="bSetPolygroupPerBone"))
	FName BonePolygroupLayerName = PCGGeometryCollectionToDynMeshConstants::DefaultBonePolygroupLayer;

	/**
	 * Keep the interior/exterior face tagging as a named PolyGroup layer (Internal Faces Layer Name): 1 on an
	 * original surface, 2 on a cut face. This is what makes "select only the walls of the cavity I carved" work
	 * through the existing Select by PolyGroup node. It covers every cut so far; to keep one cut apart from later
	 * ones, name its faces on GC | Fracture. Layers named there are always written.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups", meta=(PCG_Overridable))
	bool bTagInternalFaces = true;

	/**
	 * Name of the PolyGroup layer Tag Internal Faces writes (integer per triangle: 1 original surface, 2 cut face).
	 * Required while Tag Internal Faces is on. GC | From DynMesh reads the default name back as the collection's
	 * interior flag. Under any other name it is an ordinary layer: kept through every later cut, but the new
	 * collection's faces then all count as original surface.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups",
		meta=(PCG_Overridable, EditCondition="bTagInternalFaces"))
	FName InternalFacesLayerName = TEXT("GeometryCollectionInternalFaces");

	// --- Materials ------------------------------------------------------------------------------------

	/**
	 * Writes the interior material chosen with GC | Set Materials on the mesh's @Data, so GC | From DynMesh can give it
	 * to faces cut after the round trip. Faces keep their materials either way. Nothing is written for a GC that never
	 * went through GC | Set Materials, nor (with a warning) for Combined output whose pieces have different ones.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials", meta=(PCG_Overridable))
	bool bKeepInteriorMaterial = true;

	/** Optional @Data attribute (Soft Object Path) Keep Interior Material writes. Must match GC | From DynMesh's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials",
		meta=(PCG_Overridable, EditCondition="bKeepInteriorMaterial"))
	FName InteriorMaterialAttributeName = PCGUtilsGeometryCollectionIdentity::InteriorMaterialAttribute;

	// --- Vertex color ----------------------------------------------------------------------------------

	/** Blends each piece's bone color into the red, green, blue and alpha of its vertex colors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Vertex Color", meta=(PCG_Overridable))
	bool bBlendBoneColor = false;

	/** How the bone color joins the vertex color that is already there. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Vertex Color",
		meta=(PCG_Overridable, EditCondition="bBlendBoneColor", EditConditionHides))
	EPCGGeometryCollectionVertexColorBlend BoneColorBlend = EPCGGeometryCollectionVertexColorBlend::Multiply;

	/** Blends each piece's bone density into one channel of its vertex colors, after the bone color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Vertex Color", meta=(PCG_Overridable))
	bool bBlendBoneDensity = false;

	/** The vertex color channel that receives the bone density. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Vertex Color",
		meta=(PCG_Overridable, EditCondition="bBlendBoneDensity", EditConditionHides))
	EPCGGeometryCollectionVertexColorChannel BoneDensityChannel = EPCGGeometryCollectionVertexColorChannel::Alpha;

	/** How the bone density joins the value that channel already has. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Vertex Color",
		meta=(PCG_Overridable, EditCondition="bBlendBoneDensity", EditConditionHides))
	EPCGGeometryCollectionVertexColorBlend BoneDensityBlend = EPCGGeometryCollectionVertexColorBlend::Replace;

	// --- Interior (Combined only) ----------------------------------------------------------------------

	/** Removes the faces where pieces touch, so Combined output is one solid. Ignored (with a warning) in Per Piece. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Interior", meta=(PCG_Overridable))
	EPCGGeometryCollectionInteriorFaces InteriorFaces = EPCGGeometryCollectionInteriorFaces::Keep;

	/** Distance within which two open edges count as the same seam when By Internal Flag welds (collection units). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Interior", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="0", EditCondition="InteriorFaces == EPCGGeometryCollectionInteriorFaces::ByInternalFlag || InteriorFaces == EPCGGeometryCollectionInteriorFaces::Auto"))
	double SeamWeldTolerance = 0.001;

	/**
	 * Deletes closed shells lying entirely inside another closed shell (enclosed voids as well as enclosed solids),
	 * after interior faces are handled. Separate shells outside every other shell are always kept. Combined only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Interior", meta=(PCG_Overridable))
	bool bRemoveBubbles = false;

	// --- Per-piece identity ---------------------------------------------------------------------------
	// Written on the data domain of each output, so an output mesh can be traced back to its piece. Always
	// present in Per Piece mode: without them a downstream selection cannot be resolved against the
	// collection, which is the same contract GC Bones To Points has with Select Bones From Points. Their
	// names are still exposed so they can be matched or renamed to avoid a collision.

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay,
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	FName BoneIndexAttributeName = PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay,
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	FName SourceIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay,
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	FName SourceRevisionAttributeName = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay,
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	FName SourceStateIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	/**
	 * Required identity (Integer64, written on each piece's @Data): the deterministic Data Id of the GC the piece was
	 * cut from (UPCGGeometryCollectionData::GetDataId), the same value GC | Bones To Points writes per point, so a
	 * piece can be matched to its GC when pieces of several GCs travel together.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay,
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	FName DataIdAttributeName = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

	// --- Per-piece hierarchy and surface ---------------------------------------------------------------
	// One toggle and one name each, defaulting off, so the details panel is the list of what this node can
	// produce and nothing is computed that was not asked for.

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputGeometryIndex = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputGeometryIndex && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName GeometryIndexAttributeName = PCGUtilsGeometryCollectionIdentity::GeometryIndexAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputParentIndex = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputParentIndex && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName ParentIndexAttributeName = PCGUtilsGeometryCollectionIdentity::ParentIndexAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputHierarchyLevel = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputHierarchyLevel && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName HierarchyLevelAttributeName = PCGUtilsGeometryCollectionIdentity::HierarchyLevelAttribute;

	/** Writes the piece's bone color on the mesh's @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputBoneColor = false;

	/** Optional Vector4 attribute (red, green, blue, alpha), written when Output Bone Color is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputBoneColor && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName BoneColorAttributeName = PCGUtilsGeometryCollectionIdentity::BoneColorAttribute;

	/** Writes the piece's bone density on the mesh's @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputBoneDensity = false;

	/** Optional Float attribute, written when Output Bone Density is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputBoneDensity && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName BoneDensityAttributeName = PCGUtilsGeometryCollectionIdentity::BoneDensityAttribute;

	/**
	 * Copies every Bones attribute of the piece's bone onto the mesh's @Data, under the same name and type. An attribute
	 * whose name this node writes itself is skipped with a warning; a bone's value replaces a GC @Data value of the same
	 * name. The GC's @Data attributes are always copied, in both output modes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bCopyBoneAttributes = true;

	/**
	 * True when the piece is the mortar a fracture with Grout left between its pieces, or the channel Fracture | Path cut.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputIsGrout = false;

	/** Optional Boolean @Data attribute, written when Output Is Grout is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputIsGrout && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName IsGroutAttributeName = PCGUtilsGeometryCollectionIdentity::IsGroutAttribute;

	/** True when the piece has at least one face from the original mesh surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputIsExterior = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputIsExterior && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName IsExteriorAttributeName = PCGUtilsGeometryCollectionIdentity::IsExteriorAttribute;

	/**
	 * Fraction of the piece's surface that was originally on the outside, in [0,1].
	 *
	 * Measured on the piece's whole surface, so it describes the piece rather than whatever this node chose
	 * to emit - which keeps it identical to the value GC Bones To Points reports for the same piece.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable,
			EditCondition="OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece", EditConditionHides))
	bool bOutputExposureRatio = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition=
			"bOutputExposureRatio && OutputMode == EPCGGeometryCollectionToDynMeshOutputMode::PerPiece",
			EditConditionHides))
	FName ExposureRatioAttributeName = PCGUtilsGeometryCollectionIdentity::ExposureRatioAttribute;

	/** True when any per-piece surface attribute needs the face pass, so it can be skipped otherwise. */
	bool NeedsSurfaceInfo() const { return bOutputIsExterior || bOutputExposureRatio; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionToDynMeshElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
