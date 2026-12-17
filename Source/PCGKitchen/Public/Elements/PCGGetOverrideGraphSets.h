#pragma once

#include "CoreMinimal.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "PCGContext.h"
#include "PCGSettings.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGGetOverrideGraphSets.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural), Category="PCGUtils|Graph Utilities")
class PCGKITCHEN_API UPCGGetOverrideGraphSetsSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GetOverrideGraphSets")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	FName OverrideGraphAttributeName = FName(TEXT("PointOverride"));
	
	/** The metadata domain the override graph attribute is looked for in: @Data, the elements, or Any (both). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsMetadataDomain TargetDomain = EPCGUtilsMetadataDomain::Data;
};

class PCGKITCHEN_API FPCGGetOverrideGraphSetsElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
