// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsConstantPointSelector.generated.h"

/**
 * The constant point selector (Selector | All, Selector | None): selects every point, or none. It never looks at
 * what it is given; the wrappers see GetConstantAnswer and answer each domain's elements directly.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsConstantPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	/** True: everything is selected (All). False: nothing is (None). */
	UPROPERTY()
	bool bSelectAll = true;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;
	virtual TOptional<bool> GetConstantAnswer() const override { return bSelectAll; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
