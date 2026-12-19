// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "GeometryScript/GeometryScriptTypes.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGPaintPoints.generated.h"

/** Where Point | Paint writes the Painter result. */
UENUM()
enum class EPCGPaintPointsOutput : uint8
{
	/** The point's $Color property, limited to Write Channels; the other channels keep their base color. */
	Color UMETA(DisplayName="$Color"),
	/** A point attribute named by Output Attribute, of the type chosen by Attribute Type. */
	Attribute
};

/** Type of the attribute Point | Paint writes in Attribute mode. */
UENUM()
enum class EPCGPaintPointsAttributeType : uint8
{
	/** float. A scalar Painter writes its value; a color Painter writes the channel chosen by Float Channel. */
	Float,
	/** FVector2D. A scalar Painter writes (v, v); a color Painter writes (R, G). */
	Vector2 UMETA(DisplayName="Vector2"),
	/** FVector. A scalar Painter writes (v, v, v); a color Painter writes (R, G, B). */
	Vector,
	/** FVector4. A scalar Painter writes (v, v, v, v); a color Painter writes (R, G, B, A). */
	Vector4 UMETA(DisplayName="Vector4")
};

/** One color channel, used to reduce a color Painter result to a float. */
UENUM(BlueprintType)
enum class EPCGPaintPointsFloatChannel : uint8
{
	R,
	G,
	B,
	A
};

/** Starting $Color of each point before the Painter changes its Write Channels. */
UENUM()
enum class EPCGPaintPointsBaseColor : uint8
{
	/** The point's own $Color. */
	Existing UMETA(DisplayName="Existing $Color"),
	/** Constant Base Color, for every point. */
	Constant UMETA(DisplayName="Constant Base Color")
};

/** Where on each point the Painter is sampled. */
UENUM()
enum class EPCGPaintPointsSamplePosition : uint8
{
	/** The point's own position (its pivot). */
	Pivot UMETA(DisplayName="Point Position"),
	/** A point of the point's bounds, chosen per axis by Sample Alignment. */
	BoundsRelative UMETA(DisplayName="Bounds Relative")
};

/**
 * Point | Paint: evaluates a Painter once per point and writes the result to the point's $Color or to a point
 * attribute. The same Painters that paint DynMesh vertex colors paint points: each point is one sample, at its
 * position or at a chosen point of its bounds, with the point's up axis as the sample normal. Painters that need
 * mesh triangles or DynMesh vertex IDs (By Vertex ID, Random Value By Mesh Island, Selection Switch / From
 * Selection, Blur with Keep Islands Separate) fail with an error naming the reason.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGKitchen",
	meta=(Keywords="Point Points Paint Painter DynMesh Color Colour Attribute Sample Field Gradient"))
class PCGKITCHENPAINTER_API UPCGPaintPointsSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
	UPCGPaintPointsSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("PaintPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/** Write the Painter result to the point's $Color (default) or to a point attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGPaintPointsOutput Output = EPCGPaintPointsOutput::Color;

	/** $Color mode: the color each point starts from before the Painter changes its Write Channels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Output==EPCGPaintPointsOutput::Color", EditConditionHides))
	EPCGPaintPointsBaseColor BaseColorMode = EPCGPaintPointsBaseColor::Existing;

	/** $Color mode with Constant Base Color: the color every point starts from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Output==EPCGPaintPointsOutput::Color && BaseColorMode==EPCGPaintPointsBaseColor::Constant", EditConditionHides))
	FLinearColor ConstantBaseColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);

	/**
	 * $Color mode: the channels the Painter may change. A scalar Painter value is written to every enabled channel; a
	 * color Painter value is written to the enabled channels it defines. Every other channel keeps the base color.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ShowOnlyInnerProperties, EditCondition="Output==EPCGPaintPointsOutput::Color", EditConditionHides))
	FGeometryScriptColorFlags WriteChannels;

	/**
	 * Attribute mode, required: the point attribute the Painter result is written to, with the type chosen by
	 * Attribute Type. Created when missing; overwritten when present (an attribute of another type is replaced).
	 * A point property name such as $Density is also accepted and written with the same conversion.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Output==EPCGPaintPointsOutput::Attribute", EditConditionHides))
	FName OutputAttribute = TEXT("PaintValue");

	/**
	 * Attribute mode: type of Output Attribute. A scalar Painter value is broadcast to every component (Float v,
	 * Vector2 (v, v), Vector (v, v, v), Vector4 (v, v, v, v)). A color Painter value fills the components from its
	 * first channels in order (Vector2 = R, G; Vector = R, G, B; Vector4 = R, G, B, A); Float takes the one channel
	 * chosen by Float Channel. A channel the color Painter does not define keeps the attribute's existing value when
	 * it already has this type, otherwise 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Output==EPCGPaintPointsOutput::Attribute", EditConditionHides))
	EPCGPaintPointsAttributeType AttributeType = EPCGPaintPointsAttributeType::Float;

	/** Attribute mode with Float: which channel of a color Painter value is written. A scalar Painter ignores it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Output==EPCGPaintPointsOutput::Attribute && AttributeType==EPCGPaintPointsAttributeType::Float", EditConditionHides))
	EPCGPaintPointsFloatChannel FloatChannel = EPCGPaintPointsFloatChannel::R;

	/**
	 * Where each point is sampled. Point Position (default) uses the point's position. Bounds Relative uses a point
	 * of the point's bounds chosen per axis by Sample Alignment (for example the bottom of the bounds on Z). The
	 * bounds are the point's local bounds, so the sample turns and scales with the point's transform.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Sampling", meta=(PCG_Overridable))
	EPCGPaintPointsSamplePosition SamplePosition = EPCGPaintPointsSamplePosition::Pivot;

	/**
	 * Bounds Relative: per axis, which point of the point's local bounds is sampled (Min, Center, Max, Pivot, or a
	 * Custom 0-1 fraction in To). An axis whose toggle is off stays at the pivot. Defaults: center X and Y, bottom Z.
	 * The same alignment controls as Painter | Axis Gradient's Origin Alignment.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Sampling",
		meta=(PCG_Overridable, EditCondition="SamplePosition==EPCGPaintPointsSamplePosition::BoundsRelative", EditConditionHides))
	FPCGUtilsJustificationDetails SampleAlignment;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENPAINTER_API FPCGPaintPointsElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	/** Reads points as UPCGBasePointData: no conversion of the inputs to the legacy UPCGPointData. */
	virtual bool SupportsBasePointDataInputs(FPCGContext* Context) const override { return true; }
};
