// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Curves/RichCurve.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"

#include "PCGUtilsDynMeshVertexScaleModifier.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }
struct FPCGContext;
struct FPCGPinProperties;
struct FPropertyChangedEvent;

/**
 * Where a per-vertex value is read from. (The enum and struct keep their original "Vertex Scale" names so nodes saved
 * before the Painter source and the apply modes existed still load.)
 */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshVertexScaleSource : uint8
{
	/** One channel of the mesh's primary vertex colours (the colour overlay Paint Vertex Color writes). */
	VertexColor UMETA(DisplayName="Vertex Color"),
	/**
	 * A Painter connected to the node's Painter pin, evaluated for the affected vertices only and never written to
	 * the mesh. One Painter serves every mesh on In (each mesh is its own Painter target).
	 */
	Painter UMETA(DisplayName="Painter")
};

/** Colour channel read as the value: a vertex colour channel, or the channel taken from a Painter's colour result. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshVertexScaleChannel : uint8
{
	Red UMETA(DisplayName="R"),
	Green UMETA(DisplayName="G"),
	Blue UMETA(DisplayName="B"),
	Alpha UMETA(DisplayName="A")
};

/** How a vertex's value combines with the node's amount (the per-mesh constant or @Data value). */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshVertexScaleApplyMode : uint8
{
	/** Amount x Value. A value of 1 keeps the amount, 0 removes it, 0.5 halves it. */
	Multiply,
	/** Amount + Value. The value is added in the amount's own units (a value of 5 adds 5 to the amount). */
	Add,
	/** Amount - Value. The value is subtracted in the amount's own units. */
	Subtract,
	/** The larger of Amount and Value: the value acts as a per-vertex floor under the amount. */
	Max,
	/** The smaller of Amount and Value: the value acts as a per-vertex ceiling over the amount. */
	Min
};

/**
 * Lets a node's per-mesh amount vary per vertex. Each affected vertex gets a value from its source (vertex colour, or a
 * Painter on the node's Painter pin), which is shaped (Invert, Remap with its curve) and then combined with the amount
 * by Apply Mode.
 *
 * Per vertex: read the source value (a vertex with several colour elements, at a UV or hard-colour seam, averages
 * them; a Painter colour result gives Channel). Invert flips it within Input Range (Min + Max - v). Remap maps Input
 * Range to 0..1, shapes that with the remap curve, then maps 0..1 to Output Range; Clamp To Output Range keeps the
 * result inside Output Range. Without Remap the (possibly inverted) value is used as it is. A vertex with no source
 * value gets Missing Value, which is final and is not remapped. Apply Mode then combines the value with the amount.
 *
 * Vertices the node does not affect are never evaluated. Docs/PCGUtilsDynMesh/VertexValueModifier.md has the full
 * contract and how a node adopts it.
 */
USTRUCT(BlueprintType)
struct PCGUTILSDYNMESH_API FPCGUtilsDynMeshVertexScaleModifier
{
	GENERATED_BODY()

	FPCGUtilsDynMeshVertexScaleModifier();

	/** Vary the amount per vertex. Off: every vertex uses the node's amount and nothing is read or evaluated. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, DisplayName="Enabled"))
	bool bEnabled = false;

	/**
	 * What the per-vertex value is read from. Painter adds a Painter pin to the node (after the required pins); the
	 * Painter is evaluated only for affected vertices and never written to the mesh. Not overridable, because it
	 * changes the node's pins. While Source is Painter the node does not accept Builder inputs: realize them first.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(EditCondition="bEnabled"))
	EPCGUtilsDynMeshVertexScaleSource Source = EPCGUtilsDynMeshVertexScaleSource::VertexColor;

	/** The colour channel read as the value: the vertex colour channel, or the channel taken from a Painter's colour result. A scalar Painter ignores it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	EPCGUtilsDynMeshVertexScaleChannel Channel = EPCGUtilsDynMeshVertexScaleChannel::Red;

	/** How the value combines with the node's amount. Multiply (the default) scales it; Add and Subtract offset it in the amount's units; Max and Min floor or cap it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	EPCGUtilsDynMeshVertexScaleApplyMode ApplyMode = EPCGUtilsDynMeshVertexScaleApplyMode::Multiply;

	/** Flip the value within Input Range before remapping: Min + Max - value (1 - value for the default 0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	bool bInvert = false;

	/** Map Input Range to Output Range through the remap curve, so a 0..1 channel can become, say, a 0.5..1 multiplier or a 0..20 offset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	bool bRemap = false;

	/** Source values mapped to Output Range's ends (X = low, Y = high). Also the range Invert flips within. X must differ from Y when Remap is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	FVector2D InputRange = FVector2D(0.0, 1.0);

	/** Value given to a source value of Input Range X (low) and Y (high), after the curve. Y may be below X to reverse the mapping. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled && bRemap"))
	FVector2D OutputRange = FVector2D(0.0, 1.0);

	/**
	 * Keep the remapped value inside Output Range. On (the default, and how nodes saved before this setting behave):
	 * source values outside Input Range clamp to its ends, and a curve that overshoots 0..1 is cut at Output Range.
	 * Off: values outside Input Range extrapolate along the curve, and the curve may overshoot.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled && bRemap"))
	bool bClampToOutputRange = true;

	/**
	 * Shapes the remap: X is the source value's position in Input Range (0 at X, 1 at Y), and the curve's output is the
	 * position in Output Range. The default is a straight line from (0,0) to (1,1), which changes nothing. Ignored when
	 * Use External Remap Curve is on. Not overridable (curves cannot be overridden); use the external curve to vary it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(EditCondition="bEnabled && bRemap && !bUseExternalRemapCurve"))
	FRuntimeFloatCurve RemapCurve;

	/** Use the Curve Float asset in External Remap Curve instead of the inline Remap Curve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled && bRemap"))
	bool bUseExternalRemapCurve = false;

	/** Curve Float asset used as the remap curve (same axes as Remap Curve). Required while Use External Remap Curve is on; a missing or unloadable asset is an error. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled && bRemap && bUseExternalRemapCurve"))
	TSoftObjectPtr<UCurveFloat> ExternalRemapCurve;

	/** Value for a vertex with no source value (no vertex colour on it, or a Painter colour result without Channel). Final: not remapped, but still combined by Apply Mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vertex Scale", meta=(PCG_Overridable, EditCondition="bEnabled"))
	float MissingValue = 1.0f;
};

namespace PCGUtilsDynMeshVertexScale
{
	/** Label of the pin a node adds while Source is Painter. */
	inline const FName PainterPinLabel = TEXT("Painter");

	/** Result of one evaluation, for the caller's own logging. */
	struct FPCGUtilsDynMeshVertexScaleReport
	{
		/** Vertices that had no source value and got Missing Value. */
		int32 MissingCount = 0;
		/** Vertices evaluated (the affected vertices). */
		int32 EvaluatedCount = 0;
		/** True when the source is Vertex Color and the mesh has no colour overlay at all (every vertex is missing). */
		bool bSourceAbsent = false;
	};

	/**
	 * Everything resolved once, on the game thread, while the node executes (pin read, external curve loaded). It is
	 * immutable afterwards and shared by every input's invocation, so it is safe to read from parallel operations.
	 */
	struct PCGUTILSDYNMESH_API FPCGUtilsDynMeshVertexScaleResolved
	{
		FPCGUtilsDynMeshVertexScaleModifier Modifier;
		/** The remap curve in effect (inline or external). Only used when Modifier.bRemap. */
		FRichCurve Curve;
		/**
		 * The Painter when Source is Painter. A raw pointer to node input data, alive while the node executes. Nodes
		 * refuse Builder inputs while a Painter is used, so it is never kept beyond that.
		 */
		const UPCGUtilsDynMeshVertexValueFactoryData* ValueSource = nullptr;

		bool IsEnabled() const { return Modifier.bEnabled; }
		/** The value one source value maps to (Invert, Remap with the curve, clamp). */
		float MapValue(float Value) const;
	};

	/** One mesh's values, indexed by vertex ID. */
	struct PCGUTILSDYNMESH_API FPCGUtilsDynMeshVertexScaleValues
	{
		bool bEnabled = false;
		EPCGUtilsDynMeshVertexScaleApplyMode ApplyMode = EPCGUtilsDynMeshVertexScaleApplyMode::Multiply;
		TArray<float> Values;
		TBitArray<> Evaluated;
		FPCGUtilsDynMeshVertexScaleReport Report;

		bool HasValue(int32 VertexID) const { return bEnabled && Evaluated.IsValidIndex(VertexID) && Evaluated[VertexID]; }
		/** Amount combined with VertexID's value by Apply Mode; Amount unchanged when disabled or the vertex was not evaluated. */
		double Apply(int32 VertexID, double Amount) const;
	};

	/** Amount combined with Value by Mode. */
	PCGUTILSDYNMESH_API double ApplyValue(EPCGUtilsDynMeshVertexScaleApplyMode Mode, double Amount, double Value);

	/** True when Modifier needs the Painter pin (Source is Painter). The pin exists whether or not Enabled is on, so overriding Enabled never needs a pin change. */
	PCGUTILSDYNMESH_API bool HasPainterPin(const FPCGUtilsDynMeshVertexScaleModifier& Modifier);

	/** True when Modifier evaluates a Painter (Enabled and Source is Painter): Builders must be refused. */
	PCGUTILSDYNMESH_API bool UsesPainter(const FPCGUtilsDynMeshVertexScaleModifier& Modifier);

	/** Appends the optional Painter pin when Modifier has one. Call last in InputPinProperties: optional pins go after required ones. */
	PCGUTILSDYNMESH_API void AddPainterPin(TArray<FPCGPinProperties>& Pins, const FPCGUtilsDynMeshVertexScaleModifier& Modifier);

#if WITH_EDITOR
	/** True when the edit changed Modifier's Source (a pin change): OR EPCGChangeType::Structural into the change type. ModifierMember is the settings' property holding the modifier. */
	PCGUTILSDYNMESH_API bool IsPinChange(const FPropertyChangedEvent& Event, FName ModifierMember);
#endif

	/** Builder rejection reason while a Painter is used. Feed GetBuilderInputRejectionReason. */
	PCGUTILSDYNMESH_API FText GetBuilderRejectionReason();

	/**
	 * Game thread, once per node execution (CreateProcessOperation). Validates Modifier (each invariant on its own),
	 * loads the external curve, reads the Painter pin. Returns false after logging on the graph. A disabled modifier
	 * always resolves.
	 */
	PCGUTILSDYNMESH_API bool Resolve(FPCGContext* Context, const FPCGUtilsDynMeshVertexScaleModifier& Modifier,
		FPCGUtilsDynMeshVertexScaleResolved& OutResolved);

	/**
	 * Any thread, once per mesh. Evaluates the value of each vertex in VertexIDs (every vertex of the mesh when null) and
	 * nothing else. ValueContext.Mesh is the mesh the IDs belong to; it must not change during the call. Returns false
	 * with OutError when the source cannot run on the mesh (the Painter failed to prepare; it has already logged).
	 */
	PCGUTILSDYNMESH_API bool EvaluateVertices(const FPCGUtilsDynMeshVertexScaleResolved& Resolved,
		const FPCGUtilsDynMeshVertexValueContext& ValueContext, const TArray<int32>* VertexIDs,
		FPCGUtilsDynMeshVertexScaleValues& OutValues, FText& OutError);

	/**
	 * EvaluateVertices for one process input, building the value context itself: MeshData is the input's graph data
	 * (for @Data and target actor), Mesh the unmodified geometry whose vertex IDs the caller uses, and the pairing is
	 * InputIndex of InputCount. The mesh-local to world transform is only resolved (from MeshData's target actor) when
	 * a Painter is evaluated. Logs a failure on the graph, prefixed with the input index, and returns false.
	 */
	PCGUTILSDYNMESH_API bool EvaluateForInput(const FPCGUtilsDynMeshVertexScaleResolved& Resolved, FPCGContext* Context,
		const UPCGDynamicMeshData* MeshData, const UE::Geometry::FDynamicMesh3& Mesh, int32 InputIndex, int32 InputCount,
		const TArray<int32>* VertexIDs, FPCGUtilsDynMeshVertexScaleValues& OutValues);

	/** Logs the per-input warnings worth knowing (Vertex Color source on a mesh without colours). */
	PCGUTILSDYNMESH_API void LogReport(FPCGContext* Context, const FPCGUtilsDynMeshVertexScaleResolved& Resolved,
		const FPCGUtilsDynMeshVertexScaleValues& Values, int32 InputIndex);

	/**
	 * Vertex Color source only, kept for callers written before the Painter source: fills OutScale (sized
	 * Mesh.MaxVertexID(); unused IDs and a disabled modifier give 1) with each vertex's mapped value, using the inline
	 * curve. Returns false with OutError when misconfigured. Prefer Resolve + EvaluateVertices.
	 */
	PCGUTILSDYNMESH_API bool Evaluate(const UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshVertexScaleModifier& Modifier,
		TArray<float>& OutScale, FPCGUtilsDynMeshVertexScaleReport* OutReport, FText& OutError);

	/** The value one source value maps to under Modifier (Invert, Remap with the inline curve, clamp). */
	PCGUTILSDYNMESH_API float MapValue(const FPCGUtilsDynMeshVertexScaleModifier& Modifier, float Value);
}
