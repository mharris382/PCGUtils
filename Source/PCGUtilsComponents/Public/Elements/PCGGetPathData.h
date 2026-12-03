#pragma once

#include "Data/PCGUtilsComponentData.h"
#include "Elements/PCGDataFromActor.h"
#include "PCGSettings.h"

#include "PCGGetPathData.generated.h"

class UPCGMetadata;
class UPCGData;

UENUM(BlueprintType)
enum class EPCGPathDataOutputMode : uint8
{
	PointData UMETA(DisplayName="Point Data"),
	SplineData UMETA(DisplayName="Spline Data")
};

/** Collects point paths from actors and actor components implementing PCGPathProvider. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Interface Data")
class PCGUTILSCOMPONENTS_API UPCGGetPathDataSettings : public UPCGDataFromActorSettings
{
	GENERATED_BODY()

public:
	UPCGGetPathDataSettings();

	/** Selects whether each provider produces sampled points or a PCG spline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	EPCGPathDataOutputMode OutputMode = EPCGPathDataOutputMode::PointData;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GetPathData")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

	virtual EPCGDataType GetDataFilter() const override
	{
		return OutputMode == EPCGPathDataOutputMode::SplineData ? EPCGDataType::Spline : EPCGDataType::Point;
	}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FGetPathElementSettingsConfiguration PathSettings;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FGetComponentDataSettings ComponentSettings;

	/**
	 * Write the path's index within its provider to @Data (Integer32, optional). Only providers that supply several
	 * paths, such as an Image Path's contours, emit one data per path and write this; single-path providers do not.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Multiple Paths")
	bool bOutputPathIndex = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Multiple Paths", meta = (EditCondition = "bOutputPathIndex", EditConditionHides))
	FName PathIndexAttributeName = TEXT("PathIndex");

	/**
	 * Write whether the path bounds a hole inside another path to @Data (Boolean, optional), e.g. the inside of an
	 * O traced from an image. Multi-path providers only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Multiple Paths")
	bool bOutputIsHole = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Multiple Paths", meta = (EditCondition = "bOutputIsHole", EditConditionHides))
	FName IsHoleAttributeName = TEXT("IsHole");

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

#if WITH_EDITOR
	virtual bool DisplayModeSettings() const override { return false; }
#endif
};

class PCGUTILSCOMPONENTS_API FPCGGetPathElement : public FPCGDataFromActorElement
{
public:
	/** Path providers may be implemented in Blueprint and must be dispatched on the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	/** Allows specialized path elements to reject a provider before extracting or allocating its path data. */
	virtual bool ShouldProcessPathProvider(
		FPCGContext* Context,
		const UPCGGetPathDataSettings* Settings,
		const UObject* PathProvider) const { return true; }

	virtual void ProcessActor(
		FPCGContext* Context,
		const UPCGDataFromActorSettings* Settings,
		AActor* FoundActor) const override;
	
	/** Extension hook shared by point and spline outputs for specialized metadata and tags. */
	virtual void ProcessPathComponent(
		FPCGContext* Context,
		const UPCGGetPathDataSettings* Settings,
		const AActor* Actor,
		const UObject* PathProvider,
		UPCGData* ProducedData,
		UPCGMetadata* MutableMetadata,
		TSet<FString>& OutTags) const;
};
