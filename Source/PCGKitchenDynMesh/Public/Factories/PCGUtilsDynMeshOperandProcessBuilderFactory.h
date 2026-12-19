// Copyright Max Harris

#pragma once

#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Elements/PCGUtilsDynMeshProcessOperation.h"

#include "PCGUtilsDynMeshOperandProcessBuilderFactory.generated.h"

/**
 * Binary Builder expression. The primary (InA) is the frame: the operand (InB) is placed in the primary's bounding box by
 * the operand's own fitting settings, and then the two are combined (2026-12-18). The result is one finished mesh that
 * carries the primary's fitting. A legacy rerun of the chain (Rerun Builder Chain) fits the primary to the seed first,
 * and then the operand to the primary.
 */
UCLASS(ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Builders")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshOperandProcessBuilderFactoryData : public UPCGUtilsDynMeshBuilderFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> PrimaryBuilder;

	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> OperandBuilder;

	/** Immutable settings snapshot; contains no hard UObject references or authoring context. */
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation;

	UPROPERTY()
	uint32 OperationConfigCrc = 0;

	/** A sequential fold's second or later operand: handed to the operation as Invocation.bContinuesFold. */
	UPROPERTY()
	bool bContinuesFold = false;

	virtual bool GetCarriedFitting(FPCGUtilsFittingDetails& OutFitting) const override
	{
		return PrimaryBuilder && OperandBuilder && PrimaryBuilder->GetCarriedFitting(OutFitting);
	}

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
