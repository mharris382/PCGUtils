// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGBooleanOperation.h"

#include "PCGUtilsDynMeshOperandProcessBase.generated.h"

namespace PCGUtilsDynMeshOperandProcessConstants
{
	inline const FName InputPin = TEXT("InA");
	inline const FName OperandPin = TEXT("InB");
}

/**
 * One output of an operand process: the primary input (InA index) it is made from and the operands (InB indices)
 * applied to it, in that order. An empty operand list passes the primary through unchanged, by reference.
 */
struct FPCGUtilsDynMeshOperandApplication
{
	int32 InputIndex = INDEX_NONE;
	TArray<int32> OperandIndices;
};

/**
 * Whole-mesh process with an optional operand. All three geometry pins share one type: DynMesh or Builder.
 * Selection exception: binary solid operations have no partial-mesh semantics. No Selection or Selector is
 * accepted; active Builder selections are ignored and cleared after processing. Missing operands pass through.
 * Derived nodes only implement CreateProcessOperation(), using Invocation.OperandMeshData as read-only input.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", HideCategories=("Selection Input"))
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshOperandProcessBaseSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** This node's element runs its own loop over the inputs, not the process base's, so it has no Cache Result. */
	virtual bool SupportsResultCache() const override { return false; }

	/** Own executor: its loop does not go through the process base, so the parallel path does not apply (yet: ParallelInputs.md Stage 2). */
	virtual bool SupportsParallelInputs() const override { return false; }

	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	/**
	 * Same pairing/broadcasting modes as the engine Boolean Operation. Hidden on nodes that match operands to inputs
	 * by their own rules (DynMesh | Boolean, except nodes saved before 2026-12-09: see its Pairing Mode (Legacy)).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable, EditCondition="ShowPairingMode()", EditConditionHides))
	EPCGBooleanOperationMode Mode = EPCGBooleanOperationMode::EachAWithEachB;

	/** Missing operands always preserve the primary tags, regardless of this setting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable))
	EPCGBooleanOperationTagInheritanceMode TagInheritanceMode = EPCGBooleanOperationTagInheritanceMode::Both;

	/** Whether Mode decides which operands apply to which input. False hides it; the node then plans by its own rules. */
	virtual bool UsesPairingMode() const { return true; }

	UFUNCTION()
	bool ShowPairingMode() const { return UsesPairingMode(); }

	/**
	 * Decides the outputs: one entry per output, each a primary input and the operands applied to it in order. Called
	 * with both pins holding data of one type (validated). Returns false after logging an error; nothing is emitted.
	 * The default is the Mode pairing.
	 */
	virtual bool PlanOperandApplications(FPCGContext* Context, const TArray<FPCGTaggedData>& Inputs,
		const TArray<FPCGTaggedData>& Operands, TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan) const;

	/** The engine Boolean Operation pairing for one Mode (Each A With Each B errors on a count mismatch other than 1:N/N:1). */
	static bool PlanByPairingMode(EPCGBooleanOperationMode PairingMode, FPCGContext* Context, int32 NumInputs, int32 NumOperands,
		TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan);

protected:
	virtual FName GetMainInputPinLabel() const override { return PCGUtilsDynMeshOperandProcessConstants::InputPin; }
	virtual FName GetOperandInputPinLabel() const { return PCGUtilsDynMeshOperandProcessConstants::OperandPin; }
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
#if WITH_EDITOR
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif

private:
	FPCGDataTypeIdentifier GetOperandProcessDataTypes() const;
	friend class FPCGUtilsDynMeshOperandProcessBaseElement;
};

/** Shared pairing, input validation, passthrough, ownership, and deferred composition for operand processes. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshOperandProcessBaseElement : public FPCGUtilsDynMeshProcessBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
