// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Geometry/PCGUtilsTriplanarSampling.h"
#include "MeshTarget/PCGUtilsMeshTargetTypes.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "PCGDynMeshDisplace.generated.h"

class UTexture2D;
struct FPCGUtilsTextureImage;

/** Where Displace takes its texture from. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceTextureSource : uint8
{
	/** PCG texture data on the Texture pin (Get Texture Data, render target data). One texture for every mesh, or one per mesh. */
	Pin UMETA(DisplayName="Texture Pin"),
	/** The Texture Asset setting. The Texture pin is removed. */
	Asset UMETA(DisplayName="Texture Asset")
};

/** How each vertex finds its place in the texture. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceMapping : uint8
{
	/** The mesh's own UVs (a UV channel), scaled and offset. A vertex on a UV seam averages its UVs' samples. */
	MeshUVs UMETA(DisplayName="Mesh UVs"),
	/** Three planar projections blended by the vertex normal, like the material function World Aligned Texture. */
	Triplanar,
	/** One planar projection along Planar Axis. */
	Planar
};

/** Axis a Planar projection looks along. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceAxis : uint8
{
	X, Y, Z
};

/** Coordinate space the Triplanar and Planar projections, Fixed Direction and Axis Scale are measured in. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceSpace : uint8
{
	/** The DynMesh's own coordinates (the module default: target-actor local). */
	Mesh UMETA(DisplayName="Mesh"),
	/** World coordinates through the PCG target actor's transform; the result is converted back to mesh space. */
	World
};

/** Which texture value drives the displacement. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceChannel : uint8
{
	Red UMETA(DisplayName="R"),
	Green UMETA(DisplayName="G"),
	Blue UMETA(DisplayName="B"),
	Alpha UMETA(DisplayName="A"),
	/** Rec. 709 luminance of RGB: 0.2126 R + 0.7152 G + 0.0722 B. */
	Luminance
};

/** Which way a vertex moves. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshDisplaceDirection : uint8
{
	/** Along the vertex normal (the average of its normal-overlay elements, or the geometric normal if the mesh has none). */
	VertexNormal UMETA(DisplayName="Vertex Normal"),
	/** Along Direction, the same for every vertex. */
	FixedDirection UMETA(DisplayName="Fixed Direction")
};

/**
 * Moves vertices by a texture value: offset = (value - Center) x Magnitude x vertex scale, along the vertex normal or a
 * fixed direction, then multiplied per axis by Axis Scale. Geometry Script's Apply Displace From Texture Map, with a
 * PCG texture pin, triplanar and planar mapping, per-axis scaling and a painted per-vertex scale. Topology is kept.
 *
 * Accepts DynMesh or DynMesh Selection data and an optional Selector: with a selection, only selected vertices move
 * (Selection Restoration can feather the edge). Normals and texture samples come from the mesh before it moves.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh mesh selection selector displace displacement heightmap height texture triplanar planar world aligned deform vertex color"))
class PCGUTILSDYNMESH_API UPCGDynMeshDisplaceSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshDisplaceSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshDisplace"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	// --- Texture ---

	/** Texture Pin reads PCG texture data from the Texture pin; Texture Asset reads the Texture Asset setting and removes the pin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture", meta=(PCG_Overridable))
	EPCGUtilsDynMeshDisplaceTextureSource TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Pin;

	/**
	 * Texture read when Texture Source is Texture Asset. In the editor any texture works; in a cooked game its
	 * Compression Settings must be VectorDisplacementmap (RGBA8). sRGB textures are converted to linear: untick sRGB
	 * on a heightmap so the asset and the pin read the same values.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture",
		meta=(PCG_Overridable, EditCondition="TextureSource==EPCGUtilsDynMeshDisplaceTextureSource::Asset", EditConditionHides))
	TSoftObjectPtr<UTexture2D> TextureAsset;

	/** The texture value that drives the displacement: one channel, or the luminance of RGB. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture", meta=(PCG_Overridable))
	EPCGUtilsDynMeshDisplaceChannel Channel = EPCGUtilsDynMeshDisplaceChannel::Red;

	/** The texture value that means no movement. Values above it push along the direction, values below pull back. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture", meta=(PCG_Overridable))
	double Center = 0.5;

	// --- Mapping ---

	/** How each vertex finds its place in the texture: the mesh's UVs, a triplanar projection, or one planar projection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable))
	EPCGUtilsDynMeshDisplaceMapping Mapping = EPCGUtilsDynMeshDisplaceMapping::MeshUVs;

	/** UV channel read in Mesh UVs mapping. The mesh must have it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, ClampMin="0", DisplayName="UV Channel", EditCondition="Mapping==EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	int32 UVChannel = 0;

	/** Multiplies the mesh UVs before sampling (2 = the texture repeats twice across the UV space). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, DisplayName="UV Scale", EditCondition="Mapping==EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	FVector2D UVScale = FVector2D(1.0, 1.0);

	/** Added to the UV after scaling or projection, in texture repeats. The texture tiles, so 1 is a full repeat. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable, DisplayName="UV Offset"))
	FVector2D UVOffset = FVector2D(0.0, 0.0);

	/** Units covered by one repeat of the texture along each axis, in Projection Space (like World Aligned Texture's Texture Size). Components must be non-zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, EditCondition="Mapping!=EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	FVector TileSize = FVector(100.0, 100.0, 100.0);

	/** Triplanar blend exponent on the normal's components: 1 blends softly, larger narrows the blend between faces. Must be above 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, ClampMin="0.01", EditCondition="Mapping==EPCGUtilsDynMeshDisplaceMapping::Triplanar", EditConditionHides))
	double BlendSharpness = 4.0;

	/** The axis the Planar projection looks along: Z projects from above (UV = X, Y). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, EditCondition="Mapping==EPCGUtilsDynMeshDisplaceMapping::Planar", EditConditionHides))
	EPCGUtilsDynMeshDisplaceAxis PlanarAxis = EPCGUtilsDynMeshDisplaceAxis::Z;

	/**
	 * Space for the projections, Fixed Direction and Axis Scale. Mesh: the DynMesh's own coordinates. World: through
	 * the PCG target actor's transform (a warning, and mesh space, if there is none); Magnitude is then in world units.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable))
	EPCGUtilsDynMeshDisplaceSpace ProjectionSpace = EPCGUtilsDynMeshDisplaceSpace::Mesh;

	// --- Displacement ---

	/** Vertex Normal moves each vertex along its own normal; Fixed Direction moves every vertex along Direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Direction Mode"))
	EPCGUtilsDynMeshDisplaceDirection DirectionMode = EPCGUtilsDynMeshDisplaceDirection::VertexNormal;

	/** Direction for Fixed Direction, in Projection Space. Normalized; must not be zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="DirectionMode==EPCGUtilsDynMeshDisplaceDirection::FixedDirection", EditConditionHides))
	FVector Direction = FVector(0.0, 0.0, 1.0);

	/**
	 * Distance for a texture value one above Center (a full 0..1 texture with Center 0.5 moves -Magnitude/2..+Magnitude/2).
	 * Negative inverts.
	 *
	 * @Data mode reads one number (Integer32, Integer64, Float or Double) per input from that input's @Data domain;
	 * default attribute DisplaceMagnitude. The attribute is required on every input: an input without it, or with a
	 * non-numeric value, fails with an error and is skipped. The constant is never a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDouble Magnitude;

	/** Multiplies the final displacement per axis, in Projection Space: (1, 1, 0) keeps vertices at their height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FVector AxisScale = FVector(1.0, 1.0, 1.0);

	/**
	 * Varies Magnitude per vertex: each moved vertex's Magnitude is combined (Apply Mode, Multiply by default) with a
	 * value read from a vertex colour channel or from a Painter on the Painter pin, with optional remap. Only moved
	 * (selected) vertices are evaluated. Off by default. See Docs/PCGUtilsDynMesh/VertexValueModifier.md.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsDynMeshVertexScaleModifier VertexScale;

	/**
	 * Give vertices at the same position the average of their displacements, so a mesh with split vertices (hard
	 * edges, UV seams stored as separate vertices) does not tear where their normals differ. Off: each vertex moves on
	 * its own and such seams open along Vertex Normal.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bAverageCoincidentVertices = true;

	/** Vertices closer than this (mesh units) count as coincident. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="bAverageCoincidentVertices", EditConditionHides))
	double CoincidentTolerance = 0.01;

	/** Recompute normals after moving (keeping hard edges): the whole mesh, or only around the selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bRecomputeNormals = true;

	/** How the selected region's new positions blend into the rest of the mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selection Input", meta=(DisplayName="Selection Restoration", PCG_Overridable))
	FPCGUtilsSelectionBlendOptions SelectionBlend;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mesh Stats", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	/** Vertices move; selections are converted to vertices. */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/** The Texture pin pairs textures with realized inputs by index, which a Builder chain has no notion of. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return false; }

	/** The Texture pin comes and goes with Texture Source, the Painter pin with Vertex Scale Source. */
	virtual bool HasDynamicPins() const override { return true; }

	/** Label of the texture pin. */
	static const FName TexturePinLabel;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Default process executor; texture reading happens in CreateProcessOperation on the game thread. */
class PCGUTILSDYNMESH_API FPCGDynMeshDisplaceElement final : public FPCGUtilsDynMeshProcessBaseElement
{
public:
	/** Loading and reading texture assets, and resolving the target actor, need the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
};

/**
 * The displacement itself. Holds CPU copies of the texture(s), captured while the node executes, so Execute touches
 * no UObject texture and runs safely in parallel across inputs.
 */
class PCGUTILSDYNMESH_API FPCGUtilsDynMeshDisplaceOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	/** One image for every input, or one per input (indexed by the invocation's InputIndex). */
	TArray<TSharedPtr<const FPCGUtilsTextureImage>> Images;

	EPCGUtilsDynMeshDisplaceChannel Channel = EPCGUtilsDynMeshDisplaceChannel::Red;
	double Center = 0.5;
	EPCGUtilsDynMeshDisplaceMapping Mapping = EPCGUtilsDynMeshDisplaceMapping::MeshUVs;
	int32 UVChannel = 0;
	FVector2D UVScale = FVector2D(1.0, 1.0);
	FPCGUtilsTriplanarParams Projection;
	EPCGUtilsDynMeshDisplaceAxis PlanarAxis = EPCGUtilsDynMeshDisplaceAxis::Z;
	/** Mesh to projection space (identity in Mesh space). */
	FTransform MeshToProjection = FTransform::Identity;
	EPCGUtilsDynMeshDisplaceDirection DirectionMode = EPCGUtilsDynMeshDisplaceDirection::VertexNormal;
	FVector Direction = FVector::UpVector;
	FPCGUtilsInputShorthandDouble Magnitude;
	FVector AxisScale = FVector::OneVector;
	/** Resolved on the game thread (Painter read, external curve loaded); evaluated per input in Execute. */
	PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleResolved VertexScale;
	bool bAverageCoincidentVertices = true;
	double CoincidentTolerance = 0.01;
	bool bRecomputeNormals = true;
	FPCGUtilsSelectionBlendOptions SelectionBlend;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

	/** The scalar a texel gives under Channel. */
	static float ChannelValue(const FLinearColor& Color, EPCGUtilsDynMeshDisplaceChannel Channel);
};
