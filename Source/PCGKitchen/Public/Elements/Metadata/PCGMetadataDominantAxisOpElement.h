// Copyright Max Harris

#pragma once

#include "Elements/Metadata/PCGUtilsMetadataOpElementBase.h"

#include "PCGMetadataDominantAxisOpElement.generated.h"

UENUM()
enum class EPCGDominantAxisOutput : uint8
{
	/** The axis as a unit vector with the component's sign: (3, -7, 2) gives (0, -1, 0). */
	UnitAxis UMETA(DisplayName = "Unit Axis"),
	/** The dominant component kept as it is and the others zeroed: (3, -7, 2) gives (0, -7, 0). */
	KeepComponent UMETA(DisplayName = "Keep Component")
};

namespace PCGMetadataDominantAxisOp
{
	/**
	 * The component with the largest magnitude, as an axis with its sign (or the component itself), every other
	 * component zero. A tie goes to the first axis (X, then Y, Z, W); a zero vector stays zero.
	 */
	PCGKITCHEN_API FVector2D DominantAxis(const FVector2D& Value, EPCGDominantAxisOutput Output);
	PCGKITCHEN_API FVector DominantAxis(const FVector& Value, EPCGDominantAxisOutput Output);
	PCGKITCHEN_API FVector4 DominantAxis(const FVector4& Value, EPCGDominantAxisOutput Output);
}

/**
 * Snaps a vector to its dominant axis: the component with the largest magnitude, keeping its sign, every other
 * component zero. (0.3, -0.9, 0.2) becomes (0, -1, 0). Works on Vector2, Vector and Vector4 attributes or
 * properties, like the engine's Attribute Maths Op.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta = (Keywords = "dominant major largest biggest main axis cardinal snap direction vector sign component max abs axis aligned"))
class PCGKITCHEN_API UPCGMetadataDominantAxisOpSettings : public UPCGMetadataSettingsBase
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DominantAxis"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	//~End UPCGSettings interface

	//~Begin UPCGMetadataSettingsBase interface
	virtual FPCGAttributePropertyInputSelector GetInputSource(uint32 Index) const override;
	virtual FName GetInputPinLabel(uint32 Index) const override;
	virtual uint32 GetOperandNum() const override { return 1; }
	virtual uint16 GetOutputType(uint16 InputTypeId) const override { return InputTypeId; }
	virtual bool IsSupportedInputType(uint16 TypeId, uint32 InputIndex, bool& bHasSpecialRequirement) const override;
	//~End UPCGMetadataSettingsBase interface

	//~Begin IPCGSettingsDefaultValueProvider interface
	virtual EPCGMetadataTypes GetPinInitialDefaultValueType(FName PinLabel) const override { return EPCGMetadataTypes::Vector; }
	//~End IPCGSettingsDefaultValueProvider interface

protected:
	virtual FPCGElementPtr CreateElement() const override;

public:
	/** The vector to snap: a Vector2, Vector or Vector4 attribute or property. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	FPCGAttributePropertyInputSelector InputSource1;

	/** Unit Axis gives a length-1 axis with the component's sign; Keep Component keeps the component's value. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	EPCGDominantAxisOutput Output = EPCGDominantAxisOutput::UnitAxis;
};

class FPCGMetadataDominantAxisOpElement : public FPCGUtilsMetadataElementBase
{
protected:
	virtual bool DoOperation(PCGMetadataOps::FOperationData& OperationData) const override;
};
