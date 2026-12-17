// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Types/PCGUtilsDynMeshSpace.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Geometry/PCGUtilsTriplanarSampling.h"
#include "MeshTarget/PCGUtilsMeshTargetTypes.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "PCGDynMeshDisplace.generated.h"

class UTexture2D;
class UPCGUtilsDynMeshVertexValueFactoryData;
struct FPCGUtilsTextureImage;

/** What gives each vertex its displacement value. */
UENUM()
enum class EPCGUtilsDynMeshDisplaceSource : uint8
{
	/** A texture sample (the Texture settings and Mapping). Every node saved before Random existed loads as Texture. */
	Texture,
	/**
	 * A random offset per vertex between a Min and a Max (DynMesh | Randomize), drawn as GC | Transform Bones' Random
	 * Ranges draw: a stream seeded by Seed and the vertex's rest position. Vertices at one position always get the same
	 * offset, so split vertices on UV or normal seams move together. No texture is read.
	 */
	Random,
	/**
	 * A Painter on the node's Painter pin gives each moved vertex its value in place of the texture sample, through the
	 * same path: offset = (value - Center) x Magnitude x vertex scale, along the direction, then Axis Scale. Channel picks
	 * the channel of a colour result (a scalar Painter ignores it). No texture or mapping is used and nothing is written to
	 * the mesh. Added 2026-12-10.
	 */
	Painter
};

/** Where Displace takes its texture from. */
UENUM()
enum class EPCGUtilsDynMeshDisplaceTextureSource : uint8
{
	/** PCG texture data on the Texture pin (Get Texture Data, render target data). One texture for every mesh, or one per mesh. */
	Pin UMETA(DisplayName="Texture Pin"),
	/** The Texture Asset setting. The Texture pin is removed. */
	Asset UMETA(DisplayName="Texture Asset")
};

/** How each vertex finds its place in the texture. */
UENUM()
enum class EPCGUtilsDynMeshDisplaceMapping : uint8
{
	/** The mesh's own UVs (a UV channel), scaled and offset. A vertex on a UV seam averages its UVs' samples. */
	MeshUVs UMETA(DisplayName="Mesh UVs"),
	/** Three planar projections blended by the vertex normal, like the material function World Aligned Texture. */
	Triplanar,
	/** One planar projection along Planar Axis. */
	Planar
};

/** Which texture value drives the displacement. */
UENUM()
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
UENUM()
enum class EPCGUtilsDynMeshDisplaceDirection : uint8
{
	/** Along the vertex normal (the average of its normal-overlay elements, or the geometric normal if the mesh has none). */
	VertexNormal UMETA(DisplayName="Vertex Normal"),
	/** Along Direction, the same for every vertex. */
	FixedDirection UMETA(DisplayName="Fixed Direction"),
	/**
	 * Source Random only: Offset Min and Offset Max are vectors, and each axis (X, Y, Z of Projection Space) gets its own
	 * random value between them, as PCGEx Transform Points and GC | Transform Bones offset. Not available with Source
	 * Texture (an error names it).
	 */
	PerAxis UMETA(DisplayName="Per Axis")
};

/**
 * Moves vertices by a texture value: offset = (value - Center) x Magnitude x vertex scale, along the vertex normal or a
 * fixed direction, then multiplied per axis by Axis Scale. Geometry Script's Apply Displace From Texture Map, with a
 * PCG texture pin, triplanar and planar mapping, per-axis scaling and a painted per-vertex scale. Topology is kept.
 *
 * Source Random (DynMesh | Randomize) replaces the texture with a random offset per vertex between a Min and a Max, as
 * PCGEx Transform Points and GC | Transform Bones' Random Ranges draw: per axis (Direction Mode Per Axis) or one distance
 * along the normal or a fixed direction. Each vertex's stream is seeded by the context Seed and its rest position, so it
 * repeats exactly for a seed and coincident vertices move together. Limit To Triangle Size keeps triangles from folding.
 *
 * Two palette entries, one class: DynMesh | Displace (Source Texture) and DynMesh | Randomize (Source Random).
 *
 * Accepts DynMesh or DynMesh Selection data and an optional Selector: with a selection, only selected vertices move
 * (Selection Restoration can feather the edge). Normals and texture samples come from the mesh before it moves.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh mesh selection selector displace displacement heightmap height texture triplanar planar world aligned deform vertex color random randomize jitter noise",
		PCGUtilsDoc="PCGUtilsDynMesh/Displace.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshDisplaceSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshDisplaceSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshDisplace"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	/** Seed is shown and used only with Source Random. */
	virtual bool UseSeed() const override;

	/**
	 * Texture: the value is a texture sample (the Texture and Mapping settings). Random: a random offset per vertex between
	 * the Min and Max below (DynMesh | Randomize); the texture settings, Magnitude and the Texture pin go away. Painter:
	 * the value comes from a Painter on the required Painter pin (no Texture pin), through Channel, Center and Magnitude.
	 * Nodes saved before this setting existed load as Texture.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Source"))
	EPCGUtilsDynMeshDisplaceSource DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Texture;

	// --- Random ---

	/**
	 * Source Random, Direction Mode Per Axis: the smallest random offset per axis, in Projection Space units (cm in Mesh
	 * space). Each vertex draws X, then Y, then Z between Offset Min and Offset Max. @Data mode reads a Vector from each
	 * input's @Data domain (default attribute OffsetMin); required in that mode, never a fallback to the constant.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Random",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Random && DirectionMode==EPCGUtilsDynMeshDisplaceDirection::PerAxis", EditConditionHides))
	FPCGUtilsInputShorthandVector OffsetMin = FPCGUtilsInputShorthandVector(FVector(-5.0), TEXT("OffsetMin"));

	/**
	 * Source Random, Direction Mode Per Axis: the largest random offset per axis (see Offset Min). @Data mode reads a
	 * Vector (default attribute OffsetMax); required in that mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Random",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Random && DirectionMode==EPCGUtilsDynMeshDisplaceDirection::PerAxis", EditConditionHides))
	FPCGUtilsInputShorthandVector OffsetMax = FPCGUtilsInputShorthandVector(FVector(5.0), TEXT("OffsetMax"));

	/**
	 * Source Random, Direction Mode Vertex Normal or Fixed Direction: the smallest random distance along that direction.
	 * Negative moves against it, so the default -5..5 moves vertices both ways. @Data mode reads a number (default
	 * attribute DistanceMin); required in that mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Random",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Random && DirectionMode!=EPCGUtilsDynMeshDisplaceDirection::PerAxis", EditConditionHides))
	FPCGUtilsInputShorthandDouble DistanceMin = FPCGUtilsInputShorthandDouble(-5.0, TEXT("DistanceMin"));

	/** As Distance Min: the largest random distance along the direction. @Data default attribute DistanceMax. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Random",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Random && DirectionMode!=EPCGUtilsDynMeshDisplaceDirection::PerAxis", EditConditionHides))
	FPCGUtilsInputShorthandDouble DistanceMax = FPCGUtilsInputShorthandDouble(5.0, TEXT("DistanceMax"));

	// --- Texture ---

	/** Texture Pin reads PCG texture data from the Texture pin; Texture Asset reads the Texture Asset setting and removes the pin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture", EditConditionHides))
	EPCGUtilsDynMeshDisplaceTextureSource TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Pin;

	/**
	 * Texture read when Texture Source is Texture Asset. In the editor any texture works; in a cooked game its
	 * Compression Settings must be VectorDisplacementmap (RGBA8). sRGB textures are converted to linear: untick sRGB
	 * on a heightmap so the asset and the pin read the same values.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && TextureSource==EPCGUtilsDynMeshDisplaceTextureSource::Asset", EditConditionHides))
	TSoftObjectPtr<UTexture2D> TextureAsset;

	/**
	 * The texture value that drives the displacement: one channel, or the luminance of RGB. With Source Painter, the
	 * channel of the Painter's colour result (Luminance combines its R, G and B); a scalar Painter ignores it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture", meta=(PCG_Overridable, EditCondition="DisplaceSource!=EPCGUtilsDynMeshDisplaceSource::Random", EditConditionHides))
	EPCGUtilsDynMeshDisplaceChannel Channel = EPCGUtilsDynMeshDisplaceChannel::Red;

	/** The texture (or Painter) value that means no movement. Values above it push along the direction, values below pull back. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Texture", meta=(PCG_Overridable, EditCondition="DisplaceSource!=EPCGUtilsDynMeshDisplaceSource::Random", EditConditionHides))
	double Center = 0.5;

	// --- Mapping ---

	/** How each vertex finds its place in the texture: the mesh's UVs, a triplanar projection, or one planar projection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture", EditConditionHides))
	EPCGUtilsDynMeshDisplaceMapping Mapping = EPCGUtilsDynMeshDisplaceMapping::MeshUVs;

	/** UV channel read in Mesh UVs mapping. The mesh must have it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, ClampMin="0", DisplayName="UV Channel", EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && Mapping==EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	int32 UVChannel = 0;

	/** Multiplies the mesh UVs before sampling (2 = the texture repeats twice across the UV space). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, DisplayName="UV Scale", EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && Mapping==EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	FVector2D UVScale = FVector2D(1.0, 1.0);

	/** Added to the UV after scaling or projection, in texture repeats. The texture tiles, so 1 is a full repeat. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable, DisplayName="UV Offset", EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture", EditConditionHides))
	FVector2D UVOffset = FVector2D(0.0, 0.0);

	/** Units covered by one repeat of the texture along each axis, in Projection Space (like World Aligned Texture's Texture Size). Components must be non-zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && Mapping!=EPCGUtilsDynMeshDisplaceMapping::MeshUVs", EditConditionHides))
	FVector TileSize = FVector(100.0, 100.0, 100.0);

	/** Triplanar blend exponent on the normal's components: 1 blends softly, larger narrows the blend between faces. Must be above 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, ClampMin="0.01", EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && Mapping==EPCGUtilsDynMeshDisplaceMapping::Triplanar", EditConditionHides))
	double BlendSharpness = 4.0;

	/** The axis the Planar projection looks along: Z projects from above (UV = X, Y). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping",
		meta=(PCG_Overridable, EditCondition="DisplaceSource==EPCGUtilsDynMeshDisplaceSource::Texture && Mapping==EPCGUtilsDynMeshDisplaceMapping::Planar", EditConditionHides))
	EPCGUtilsAxis PlanarAxis = EPCGUtilsAxis::Z;

	/**
	 * Space for the projections, Fixed Direction and Axis Scale. DynMesh Local: the DynMesh's own coordinates. World: through
	 * the PCG target actor's transform (a warning, and mesh space, if there is none); Magnitude is then in world units.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mapping", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSpace ProjectionSpace = EPCGUtilsDynMeshSpace::MeshLocal;

	// --- Displacement ---

	/**
	 * Vertex Normal moves each vertex along its own normal; Fixed Direction moves every vertex along Direction. Per Axis
	 * (Source Random only) draws each axis of the offset between Offset Min and Offset Max in Projection Space.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Direction Mode"))
	EPCGUtilsDynMeshDisplaceDirection DirectionMode = EPCGUtilsDynMeshDisplaceDirection::VertexNormal;

	/** Direction for Fixed Direction, in Projection Space. Normalized; must not be zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="DirectionMode==EPCGUtilsDynMeshDisplaceDirection::FixedDirection", EditConditionHides))
	FVector Direction = FVector(0.0, 0.0, 1.0);

	/**
	 * Distance for a texture value one above Center (a full 0..1 texture with Center 0.5 moves -Magnitude/2..+Magnitude/2).
	 * Negative inverts. Source Texture and Painter: Source Random takes its amounts from its Min/Max range.
	 *
	 * @Data mode reads one number (Integer32, Integer64, Float or Double) per input from that input's @Data domain;
	 * default attribute DisplaceMagnitude. The attribute is required on every input: an input without it, or with a
	 * non-numeric value, fails with an error and is skipped. The constant is never a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="DisplaceSource!=EPCGUtilsDynMeshDisplaceSource::Random", EditConditionHides))
	FPCGUtilsInputShorthandDouble Magnitude;

	/**
	 * Multiplies the final displacement per axis, in Projection Space: (1, 1, 0) keeps vertices at their height. Hidden
	 * with Per Axis, whose Offset Min/Max already set each axis.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="DirectionMode!=EPCGUtilsDynMeshDisplaceDirection::PerAxis", EditConditionHides))
	FVector AxisScale = FVector(1.0, 1.0, 1.0);

	/**
	 * Varies Magnitude per vertex: each moved vertex's Magnitude is combined (Apply Mode, Multiply by default) with a
	 * value read from a vertex colour channel or from a Painter on the Painter pin, with optional remap. Only moved
	 * (selected) vertices are evaluated. Off by default. See Docs/PCGUtilsDynMesh/VertexValueModifier.md. With Source
	 * Random the modifier is applied to an amount of 1 and the result scales the random offset (Multiply: the value).
	 * With Source Painter the Painter pin carries the displacement value, so Vertex Scale cannot also read a Painter (an
	 * error names it); use Vertex Color, or blend the two Painters first.
	 */
	// Not exposed in the first Fab release (2026-12-12, too experimental): not shown and no override pins. The feature
	// is intact: a node saved with Vertex Scale on keeps applying it, and C++ can still set it. To expose it again,
	// restore UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable)).
	UPROPERTY()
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

	/**
	 * Caps each vertex's offset so no triangle can collapse or turn over: the offset is at most Limit Fraction of the
	 * smallest altitude of the triangles around the vertex (the distance from a corner to its opposite edge, the
	 * triangle's thinnest width). The direction is kept; only the length is shortened. Vertices at one position share
	 * the smallest cap, so seams stay closed. Off by default, and nothing is computed while off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Limit",
		meta=(PCG_Overridable, DisplayName="Limit To Triangle Size"))
	bool bLimitToTriangleSize = false;

	/**
	 * Fraction of the smallest incident altitude a vertex may move. Below 0.5 no triangle can degenerate or flip (two
	 * corners each moving under half the thinnest width cannot meet the opposite edge); 0.45 leaves a margin. Larger
	 * values allow more movement and can fold thin triangles. Must be above 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Limit",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="bLimitToTriangleSize", EditConditionHides))
	double LimitFraction = 0.45;

	/** Recompute normals after moving (keeping hard edges): the whole mesh, or only around the selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bRecomputeNormals = true;

	/** How the selected region's new positions blend into the rest of the mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Selection Restoration", PCG_Overridable))
	FPCGUtilsSelectionBlendOptions SelectionBlend;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	/** Vertices move; selections are converted to vertices. */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/**
	 * Random mode with a constant range and no Painter: the operation is pure mesh work, so a Builder can be
	 * decorated. Texture mode never: the Texture pin pairs textures with realized inputs by index, which a Builder chain
	 * has no notion of.
	 */
	virtual bool SupportsDeferredBuilderProcessing() const override;

	/** Only moves vertices, so it also runs on each piece of a GC (Docs/PCGUtilsDynMesh/PieceInputs.md). */
	virtual bool AcceptsPieceInputs() const override { return true; }
	virtual FText GetBuilderInputRejectionReason() const override;

	/** Opts in to per-vertex Magnitude: the base adds the optional Painter pin, refuses Builders and resolves it. */
	virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const override { return &VertexScale; }

	/** True when the Min/Max pair the current Direction Mode reads (Offset or Distance) comes from @Data. */
	bool UsesDataRange() const;

	/**
	 * The Texture pin comes and goes with Source and Texture Source; the Painter pin with Source (required while Source is
	 * Painter) and Vertex Scale Source (optional).
	 */
	virtual bool HasDynamicPins() const override { return true; }

	/** Label of the texture pin. */
	static const FName TexturePinLabel;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Default process executor; texture reading happens in CreateProcessOperation on the game thread. */
class PCGKITCHENDYNMESH_API FPCGDynMeshDisplaceElement final : public FPCGUtilsDynMeshProcessBaseElement
{
public:
	/** Loading and reading texture assets, and resolving the target actor, need the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
};

/**
 * The displacement itself. Holds CPU copies of the texture(s), captured while the node executes, so Execute touches
 * no UObject texture and runs safely in parallel across inputs.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshDisplaceOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	/** One image for every input, or one per input (indexed by the invocation's InputIndex). Empty in Random mode. */
	TArray<TSharedPtr<const FPCGUtilsTextureImage>> Images;

	EPCGUtilsDynMeshDisplaceSource SourceMode = EPCGUtilsDynMeshDisplaceSource::Texture;
	FPCGUtilsInputShorthandVector OffsetMin;
	FPCGUtilsInputShorthandVector OffsetMax;
	FPCGUtilsInputShorthandDouble DistanceMin;
	FPCGUtilsInputShorthandDouble DistanceMax;
	bool bLimitToTriangleSize = false;
	double LimitFraction = 0.45;
	/** The context seed (settings Seed combined with the PCG component's), captured while the node executed. */
	int32 Seed = 0;

	EPCGUtilsDynMeshDisplaceChannel Channel = EPCGUtilsDynMeshDisplaceChannel::Red;
	double Center = 0.5;
	EPCGUtilsDynMeshDisplaceMapping Mapping = EPCGUtilsDynMeshDisplaceMapping::MeshUVs;
	int32 UVChannel = 0;
	FVector2D UVScale = FVector2D(1.0, 1.0);
	FPCGUtilsTriplanarParams Projection;
	EPCGUtilsAxis PlanarAxis = EPCGUtilsAxis::Z;
	/** Mesh to projection space (identity in Mesh space). */
	FTransform MeshToProjection = FTransform::Identity;
	EPCGUtilsDynMeshDisplaceDirection DirectionMode = EPCGUtilsDynMeshDisplaceDirection::VertexNormal;
	FVector Direction = FVector::UpVector;
	FPCGUtilsInputShorthandDouble Magnitude;
	FVector AxisScale = FVector::OneVector;
	// Vertex Scale is resolved by the process base into the inherited VertexScale; evaluated per input in Execute.
	/** Source Painter: the Painter read from the Painter pin on the game thread (input data, alive for the execution). Null otherwise. */
	const UPCGUtilsDynMeshVertexValueFactoryData* ValuePainter = nullptr;
	bool bAverageCoincidentVertices = true;
	double CoincidentTolerance = 0.01;
	bool bRecomputeNormals = true;
	FPCGUtilsSelectionBlendOptions SelectionBlend;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
	/** The captured context seed: a Builder decorator's identity must change with the PCG component's seed too. */
	virtual void AddToConfigCrc(FArchive& Ar) const override;

	/** The scalar a texel gives under Channel. */
	static float ChannelValue(const FLinearColor& Color, EPCGUtilsDynMeshDisplaceChannel Channel);
};

namespace PCGUtilsDynMeshRandomDisplace
{
	/**
	 * The stable per-vertex key Random mode seeds from: the rest position rounded to 0.01 mesh units per axis, the
	 * convention GC | Transform Bones uses for a bone's rest centre. Vertices at one position (split vertices on a UV,
	 * normal or hard-edge seam) share it; it does not depend on vertex IDs, element order or threads.
	 */
	PCGKITCHENDYNMESH_API uint32 PositionKey(const FVector3d& Position);

	/** The vertex's random stream: HashCombineFast(GetTypeHash(Seed), PositionKey), as GC | Transform Bones seeds a bone. */
	PCGKITCHENDYNMESH_API FRandomStream MakeStream(int32 Seed, const FVector3d& Position);

	/**
	 * The cap Limit To Triangle Size puts on each vertex's offset length: Fraction x the smallest altitude of its
	 * triangles, the minimum over all vertices sharing a PositionKey. Indexed by vertex ID (MaxVertexID long);
	 * TNumericLimits<double>::Max() for a vertex with no triangle.
	 */
	PCGKITCHENDYNMESH_API void ComputeOffsetCaps(const UE::Geometry::FDynamicMesh3& Mesh, double Fraction, TArray<double>& OutCaps);
}
