// Copyright Max Harris

#include "Selectors/PCGUtilsConstantPointSelector.h"

#include "Serialization/ArchiveCrc32.h"

namespace PCGUtilsConstantPointSelectorPrivate
{
	/** Every point gets the same bit. Only reached by something that asks about points without checking GetConstantAnswer. */
	class FConstantPointSelectorOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		explicit FConstantPointSelectorOperation(bool bInSelectAll) : bSelectAll(bInSelectAll) {}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext*, TBitArray<>& OutMask) const override
		{
			OutMask.Init(bSelectAll, Points.NumPoints());
			return true;
		}

	private:
		bool bSelectAll = true;
	};
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsConstantPointSelectorData::CreateOperation(FPCGContext*) const
{
	return MakeShared<PCGUtilsConstantPointSelectorPrivate::FConstantPointSelectorOperation>(bSelectAll);
}

void UPCGUtilsConstantPointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	bool bLocalSelectAll = bSelectAll;
	Ar << bLocalSelectAll;
}
