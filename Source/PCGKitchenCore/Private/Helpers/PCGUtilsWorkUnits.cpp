// Copyright Max Harris

#include "Helpers/PCGUtilsWorkUnits.h"

#include "Helpers/PCGUtilsParallelInputs.h"

PCGUtilsWorkUnits::FRunResult PCGUtilsWorkUnits::Run(FPCGContext* Context, int32 Num, bool bParallel, TFunctionRef<bool(int32 Index)> Body)
{
	FRunResult Result;
	if (Num <= 0)
	{
		return Result;
	}

	Result.NumRun = 1;
	if (!Body(0))
	{
		Result.bSucceeded = false;
		Result.FirstFailed = 0;
		return Result;
	}
	if (Num == 1)
	{
		return Result;
	}

	TArray<bool> Succeeded;
	Succeeded.Init(false, Num - 1);
	Result.bRanInParallel = PCGUtilsParallelInputs::ForEach(Context, Num - 1, bParallel, [&Succeeded, &Body](int32 Index)
	{
		Succeeded[Index] = Body(Index + 1);
	});
	Result.NumRun = Num;
	for (int32 Index = 0; Index < Succeeded.Num(); ++Index)
	{
		if (!Succeeded[Index])
		{
			Result.bSucceeded = false;
			Result.FirstFailed = Index + 1;
			break;
		}
	}
	return Result;
}
