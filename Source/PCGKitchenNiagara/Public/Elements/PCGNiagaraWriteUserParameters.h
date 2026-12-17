// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGNiagaraWriteUserParameters.generated.h"

/** The Niagara type a scalar user parameter is written as. */
UENUM()
enum class EPCGNiagaraUserParameterType : uint8
{
	Auto UMETA(ToolTip="From the source attribute's type: double/float -> Float, int -> Int32, bool -> Bool, Vector2 -> Vector2, Vector -> Vector3, Vector4 -> Vector4, Quat/Rotator -> Quat, Transform -> Matrix. A soft object path is written as whatever object type the user parameter has (Texture, Static Mesh, Material, Render Target or Object). Auto also writes a Vector4 attribute into a LinearColor parameter."),
	Float,
	Int32,
	Bool,
	Vector2,
	Vector3 UMETA(ToolTip="Vector3. Also accepted by a Position parameter (and the other way round)."),
	Position UMETA(ToolTip="Large-world position. Also accepted by a Vector3 parameter (and the other way round)."),
	Vector4,
	LinearColor UMETA(ToolTip="Read from a Vector4 attribute (X=R, Y=G, Z=B, W=A)."),
	Quat,
	Matrix UMETA(ToolTip="Read from a Transform attribute (with scale)."),
	Texture UMETA(ToolTip="Soft object path to a UTexture asset, such as a texture baked upstream. A Texture Render Target path also writes to a Render Target parameter."),
	StaticMesh UMETA(DisplayName="Static Mesh", ToolTip="Soft object path to a UStaticMesh asset."),
	Material UMETA(ToolTip="Soft object path to a UMaterialInterface asset."),
	Object UMETA(ToolTip="Soft object path to any object, written to a generic Object user parameter."),
};

/** The element type of an array user parameter: one per Niagara array data interface. */
UENUM()
enum class EPCGNiagaraArrayType : uint8
{
	Float UMETA(ToolTip="Float Array. Source read as double."),
	Int32 UMETA(ToolTip="Int32 Array."),
	UInt8 UMETA(DisplayName="UInt8", ToolTip="UInt8 Array. Source read as int32 and clamped to 0-255 by Niagara."),
	Bool UMETA(ToolTip="Bool Array."),
	Vector2D UMETA(DisplayName="Vector 2D", ToolTip="Vector 2D Array."),
	Vector UMETA(ToolTip="Vector Array (float3). Use Position for world positions far from the origin."),
	Position UMETA(ToolTip="Position Array (large-world positions)."),
	Vector4 UMETA(DisplayName="Vector 4", ToolTip="Vector 4 Array."),
	Color UMETA(ToolTip="Color Array. Source read as Vector4 (X=R, Y=G, Z=B, W=A)."),
	Quat UMETA(ToolTip="Quaternion Array. Source read as Quat (a Rotator converts)."),
	Matrix UMETA(ToolTip="Matrix Array. Source read as Transform (with scale)."),
};

/** Which tagged data an array set reads when several match its tag. */
UENUM()
enum class EPCGNiagaraArraySetMatch : uint8
{
	First UMETA(ToolTip="Only the first matching data on the Arrays pin is read; a warning gives the count when more than one matched."),
	Combine UMETA(ToolTip="Every matching data is read and appended, in pin order."),
};

/** One scalar user parameter and the attribute that gives its value. */
USTRUCT(BlueprintType)
struct PCGKITCHENNIAGARA_API FPCGNiagaraUserParameterMapping
{
	GENERATED_BODY()

	FPCGNiagaraUserParameterMapping();

	/**
	 * Required. The attribute on the In data that gives the value, one value per component entry, or one value used
	 * for every entry. Expected type: whatever Type needs (a soft object path for Texture/Static Mesh/Material/Object).
	 * Any selector works, including @Data. attributes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Parameter")
	FPCGAttributePropertyInputSelector Source;

	/** Required. The user parameter on the component's Niagara System, without the "User." prefix ("User.Foo" is accepted too). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Parameter")
	FName UserParameterName;

	/** The Niagara type to write. Auto takes it from the attribute's type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Parameter")
	EPCGNiagaraUserParameterType Type = EPCGNiagaraUserParameterType::Auto;
};

/** One array user parameter and the attribute whose values fill it. */
USTRUCT(BlueprintType)
struct PCGKITCHENNIAGARA_API FPCGNiagaraArrayParameterMapping
{
	GENERATED_BODY()

	FPCGNiagaraArrayParameterMapping();

	/** Required. The array user parameter (a Niagara array data interface), without the "User." prefix ("User.Foo" is accepted too). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array")
	FName UserParameterName;

	/** The array data interface type the user parameter must have. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array")
	EPCGNiagaraArrayType ArrayType = EPCGNiagaraArrayType::Vector;

	/**
	 * Required. The attribute or point property read from every matched data, one array element per point or entry.
	 * Expected type: the one ArrayType reads (see its tooltip). Point properties such as $Position work.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array")
	FPCGAttributePropertyInputSelector Source;
};

/** A group of arrays filled from the same data on the Arrays pin, selected by tag. */
USTRUCT(BlueprintType)
struct PCGKITCHENNIAGARA_API FPCGNiagaraArraySet
{
	GENERATED_BODY()

	/** The tag that selects data on the Arrays pin. Empty (None) means any data on the pin, for the common case of one input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array Set")
	FName SourceTag;

	/** When several data carry the tag: read the first only, or append all of them in pin order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array Set")
	EPCGNiagaraArraySetMatch Match = EPCGNiagaraArraySetMatch::Combine;

	/** Also write the number of elements read (points or entries over all matched data) to an int32 user parameter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array Set")
	bool bWriteCount = false;

	/** Required when Write Count is on. The int32 user parameter that receives the element count, without the "User." prefix. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array Set", meta=(EditCondition="bWriteCount", EditConditionHides))
	FName CountParameterName = TEXT("Count");

	/** The arrays filled from this set's data. Several arrays can read the same data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Array Set", meta=(TitleProperty="{UserParameterName} <- {Source}"))
	TArray<FPCGNiagaraArrayParameterMapping> Arrays;
};

/**
 * Writes Niagara user parameters on existing Niagara components named by a component reference attribute. The
 * main use: bake a texture upstream and hand its asset path to a Texture user parameter. With Write Arrays on, an
 * Arrays pin fills array user parameters (Niagara array data interfaces) from point data or attribute sets.
 * Side effect only: Out passes In through unchanged.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Niagara",
	meta=(Keywords="Niagara user parameter texture array data interface FX VFX component set write"))
class PCGKITCHENNIAGARA_API UPCGNiagaraWriteUserParametersSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
	UPCGNiagaraWriteUserParametersSettings();

	static const FName ArraysPinLabel;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("NiagaraWriteUserParameters")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Niagara); }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

	/** Out follows the type of In. */
	virtual bool HasDynamicPins() const override { return true; }

	/**
	 * Required. The attribute on the In data holding each target Niagara Component as a soft object path; one entry
	 * names one component. The default, ComponentReference, is what Spawn/Add Component-style engine nodes write on
	 * their entries. The PCGUtils Get ... Component Data nodes write it in the data domain: use
	 * @Data.ComponentReference for those.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGAttributePropertyInputSelector ComponentReferenceAttribute;

	/** Scalar user parameters to write. Not overridable: PCG cannot override an array of structs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(TitleProperty="{UserParameterName} <- {Source}"))
	TArray<FPCGNiagaraUserParameterMapping> Parameters;

	/** Adds the Arrays pin and writes array user parameters from it. Not overridable: it changes the pins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Arrays")
	bool bWriteArrays = false;

	/** Array sets read from the Arrays pin. Every array is written to every component In names. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Arrays", meta=(EditCondition="bWriteArrays", EditConditionHides, TitleProperty="Tag {SourceTag}"))
	TArray<FPCGNiagaraArraySet> ArraySets;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENNIAGARA_API FPCGNiagaraWriteUserParametersElement : public IPCGElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings*) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
