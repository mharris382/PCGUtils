#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsCaptureRestorePointProperty.generated.h"

UENUM()
enum class EPCGUtilsPointPropertyOperation : uint8
{
	Capture,
	Restore
};

/** The single property of a node saved before Properties existed. Kept only to load those nodes. */
UENUM()
enum class EPCGUtilsCapturedPointProperty : uint8
{
	Density,
	PositionZ,
	Bounds,
	Position
};

/** Point properties a Capture / Restore node handles, any number at once (a bitmask). */
UENUM(meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EPCGUtilsCapturedPointProperties : uint8
{
	None = 0 UMETA(Hidden),
	Density = 1 << 0,
	PositionZ = 1 << 1 UMETA(DisplayName="Z"),
	Bounds = 1 << 2,
	Position = 1 << 3,
	Rotation = 1 << 4,
	Scale = 1 << 5,
	Color = 1 << 6,
	Steepness = 1 << 7,
};
ENUM_CLASS_FLAGS(EPCGUtilsCapturedPointProperties);

/**
 * Capture stores the chosen point properties in point attributes; Restore writes them back from those attributes.
 * One node handles any number of properties (Properties); each has its own attribute name, shown while its flag is
 * on. The palette aliases (Capture Density, Restore Z, ...) are this node with one flag preset.
 * Out: In, mutated (metadata, tags and every property not chosen are kept).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Point Attributes")
class PCGKITCHEN_API UPCGUtilsCaptureRestorePointPropertySettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
	virtual void PostLoad() override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Metadata; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * Which point properties this node captures or restores. Each one chosen shows its attribute name below. Capture
	 * and Restore must agree on the names (the defaults do). None chosen passes the points through unchanged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, Bitmask, BitmaskEnum="/Script/PCGKitchen.EPCGUtilsCapturedPointProperties"))
	int32 Properties = static_cast<int32>(EPCGUtilsCapturedPointProperties::Density);

	/** Point attribute, Float, required while Density is chosen: written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Density", EditConditionHides))
	FName DensityAttributeName = TEXT("PrevDensity");

	/** Capture: after storing the density, set every point's density to Density Value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::Density)", EditConditionHides))
	bool bSetDensity = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::Density) && bSetDensity", EditConditionHides))
	float DensityValue = 0.0f;

	/** Point attribute, Float, required while Z is chosen: the position's Z, written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::PositionZ", EditConditionHides, DisplayName="Z Attribute Name"))
	FName ZAttributeName = TEXT("PrevZ");

	/** Capture: after storing Z, set every point's Z to Z Value (X and Y stay). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::PositionZ)", EditConditionHides, DisplayName="Set Z"))
	bool bSetZ = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::PositionZ) && bSetZ", EditConditionHides, DisplayName="Z Value"))
	float ZValue = 0.0f;

	/** Point attribute, Vector, required while Bounds is chosen: the lower bounds, written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Bounds", EditConditionHides))
	FName BoundsMinAttributeName = TEXT("PrevBoundsMin");

	/** Point attribute, Vector, required while Bounds is chosen: the upper bounds, written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Bounds", EditConditionHides))
	FName BoundsMaxAttributeName = TEXT("PrevBoundsMax");

	/** Capture: after storing the bounds, set every point's bounds to a cube of Bounds Extent each way from its centre. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::Bounds)", EditConditionHides))
	bool bSetBounds = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Capture && (Properties & EPCGUtilsCapturedPointProperties::Bounds) && bSetBounds", EditConditionHides))
	float BoundsExtent = 0.0f;

	/** Point attribute, Vector, required while Position is chosen: the XYZ location, written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Position", EditConditionHides))
	FName PositionAttributeName = TEXT("PrevPosition");

	/** Point attribute, Quaternion, required while Rotation is chosen: written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Rotation", EditConditionHides))
	FName RotationAttributeName = TEXT("PrevRotation");

	/** Point attribute, Vector, required while Scale is chosen: written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Scale", EditConditionHides))
	FName ScaleAttributeName = TEXT("PrevScale");

	/** Point attribute, Vector4, required while Color is chosen: written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Color", EditConditionHides))
	FName ColorAttributeName = TEXT("PrevColor");

	/** Point attribute, Float, required while Steepness is chosen: written by Capture, read by Restore. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Properties & EPCGUtilsCapturedPointProperties::Steepness", EditConditionHides))
	FName SteepnessAttributeName = TEXT("PrevSteepness");

	/** Restore: delete the attributes read once their values are back on the points (on by default). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGUtilsPointPropertyOperation::Restore", EditConditionHides))
	bool bDeleteAttributesAfterRestore = true;

	EPCGUtilsPointPropertyOperation GetOperation() const { return Operation; }
	EPCGUtilsCapturedPointProperties GetProperties() const { return static_cast<EPCGUtilsCapturedPointProperties>(Properties & 0xFF); }

	/** For code and tests: what the palette aliases set. */
	void Configure(EPCGUtilsPointPropertyOperation InOperation, EPCGUtilsCapturedPointProperties InProperties);

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	// Serialized alias configuration. Intentionally not editable in the Details panel.
	UPROPERTY()
	EPCGUtilsPointPropertyOperation Operation = EPCGUtilsPointPropertyOperation::Capture;

	/** Older graphs: the one property, now a flag in Properties. */
	UPROPERTY()
	EPCGUtilsCapturedPointProperty Property = EPCGUtilsCapturedPointProperty::Density;

	/** Older graphs: one switch and value for whichever property the node had, now one pair per property. */
	UPROPERTY()
	bool bSetValue = false;

	UPROPERTY()
	float SetValue = 0.0f;

	/** False on nodes saved before Properties existed; PostLoad then fills Properties from Property. */
	UPROPERTY()
	bool bUsesPropertyFlags = false;
};

class PCGKITCHEN_API FPCGUtilsCaptureRestorePointPropertyElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	/** Reads points as UPCGBasePointData: no conversion of the inputs to the legacy UPCGPointData. */
	virtual bool SupportsBasePointDataInputs(FPCGContext* Context) const override { return true; }
};
