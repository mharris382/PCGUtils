#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsComponentData.h"
#include "Elements/PCGDataFromActor.h"

#include "PCGGetPointData.generated.h"

/** Collects point data from components implementing PCGPointProvider. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Interface Data")
class PCGKITCHENCOMPONENTS_API UPCGGetPointDataSettings : public UPCGDataFromActorSettings
{
	GENERATED_BODY()

public:
	UPCGGetPointDataSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("PCGKitchen|GetPointData")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	virtual EPCGDataType GetDataFilter() const override { return EPCGDataType::Point; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ShowOnlyInnerProperties))
	FGetPointElementSettingsConfiguration PointSettings;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ShowOnlyInnerProperties))
	FGetComponentDataSettings ComponentSettings;

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

#if WITH_EDITOR
	virtual bool DisplayModeSettings() const override { return false; }
#endif
};

class PCGKITCHENCOMPONENTS_API FPCGGetPointDataElement : public FPCGDataFromActorElement
{
protected:
	virtual void ProcessActor(
		FPCGContext* Context,
		const UPCGDataFromActorSettings* Settings,
		AActor* FoundActor) const override;
};
