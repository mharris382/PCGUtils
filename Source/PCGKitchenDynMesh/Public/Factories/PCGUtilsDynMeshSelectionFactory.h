// Copyright Max Harris
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Factories/PCGUtilsDynMeshFactoryData.h"
#include "Factories/PCGUtilsDynMeshOperation.h"
#include "Selections/GeometrySelection.h"

#include "PCGUtilsDynMeshSelectionFactory.generated.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

class UPCGDynamicMeshData;
class UPCGDynamicMeshSelectionData;

namespace PCGUtilsDynMeshSelectionFactoryConstants
{
	inline const FName OutputPin = TEXT("Selector");
	inline const FName FactoriesInputPin = TEXT("Selectors");
}

/** The homogeneous element/topology domain in which a selector tree is evaluated. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectionDomain
{
	UE::Geometry::EGeometryElementType ElementType = UE::Geometry::EGeometryElementType::Face;
	UE::Geometry::EGeometryTopologyType TopologyType = UE::Geometry::EGeometryTopologyType::Triangle;
};

/** Read-only mesh state shared by every operation in one selection-factory evaluation. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectionEvaluationContext
{
	FPCGUtilsDynMeshSelectionEvaluationContext(
		const UPCGDynamicMeshData* InMeshData,
		const UE::Geometry::FDynamicMesh3& InMesh,
		const FPCGUtilsDynMeshSelectionDomain& InDomain)
		: MeshData(InMeshData), Mesh(InMesh), Domain(InDomain)
	{
	}

	const UPCGDynamicMeshData* MeshData = nullptr;
	const UE::Geometry::FDynamicMesh3& Mesh;
	FPCGUtilsDynMeshSelectionDomain Domain;
};

USTRUCT(meta=(PCG_DataTypeDisplayName="DynMesh Selector"))
struct FPCGUtilsDynMeshSelectionFactoryDataTypeInfo : public FPCGUtilsDynMeshFactoryDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENDYNMESH_API);

	/** Other plugins may register data that converts to a DynMesh Selector when wired onto its pin (PCGUtilsConversions). */
	PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(PCGKITCHENDYNMESH_API);
};

class FPCGUtilsDynMeshSelectionOperation;

/** Immutable selection predicate/configuration data transported through PCG pins. */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selection")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshSelectionFactoryData : public UPCGUtilsDynMeshFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo)

	/** Complement this selector after evaluating it in the consumer's requested domain. */
	UPROPERTY()
	bool bInvertSelection = false;

	/**
	 * Element type the predicate is tested on. Auto tests the consumer's element type (the behaviour before this
	 * setting existed). A fixed domain tests that type, then converts the result to the consumer's type; Invert
	 * is still applied afterwards, in the consumer's type.
	 */
	UPROPERTY()
	EPCGUtilsDynMeshSelectorDomain SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Auto;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const;

	/**
	 * Whether this selector can be tested on ElementType using that element's own data, which is what a fixed
	 * Selection Domain asks for. Selectors that test any element directly (bounds, distance...) return true.
	 */
	virtual bool SupportsSelectionDomain(UE::Geometry::EGeometryElementType ElementType) const;

	/** The fixed element type Selection Domain names; false for Auto. */
	bool GetFixedElementType(UE::Geometry::EGeometryElementType& OutElementType) const;

	/** Creates and context-binds a runtime operation. Common initialization cannot be bypassed by subclasses. */
	TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperation(FPCGContext* InContext) const;

	/**
	 * For descriptions of a Selector tree (the inspect panel, test reports): a short name for a Selector that
	 * combines others ("AND", "OR", "NOT"), or empty to be named after its class. The compound selectors live in
	 * PCGUtilsSelectors, which this module cannot see, so they say their own name.
	 */
	virtual FString GetCompositionLabel() const { return FString(); }

	/** The Selectors this one combines, in order (AND / OR / NOT operands). Empty for a leaf. */
	virtual void GetChildSelectors(TArray<const UPCGUtilsDynMeshSelectionFactoryData*>& OutChildren) const {}

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const;

	/**
	 * CreateOperation's first step. Defaults to CreateOperationInternal(); a Selector that wraps another (the bound
	 * Selector) overrides it to create the wrapped Selector's operation with the same context.
	 */
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationWithContextInternal(FPCGContext* InContext) const
	{
		return CreateOperationInternal();
	}

	/** Conversion rule used when a fixed Selection Domain result converts to the consumer's element type. */
	virtual bool AllowsPartialInclusionWhenConverting() const { return true; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Internal representation bridge that exposes an existing mesh-bound Selection as a deferred Selector.
 * Selection modifier nodes use this as their child so their Selection and Selector modes execute the same
 * decorator factory implementation.
 */
UCLASS()
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshLiteralSelectionFactoryData
	: public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGDynamicMeshSelectionData> SelectionData;

	UPROPERTY()
	bool bAllowPartialInclusion = true;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Runtime boolean predicate evaluated once per mesh element in the selected domain. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectionOperation : public FPCGUtilsDynMeshOperation
{
public:
	virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext);
	virtual bool TestElement(int32 ElementID) const = 0;

protected:
	const FPCGUtilsDynMeshSelectionEvaluationContext* SelectionContext = nullptr;
};

namespace PCGUtilsDynMeshFactories
{
	PCGKITCHENDYNMESH_API const TSet<FPCGDataTypeBaseId>& GetSelectionFactoryTypes();
}

namespace PCGUtilsDynMeshSelectionFactories
{
	/**
	 * Orders selectors highest Priority first (the reverse of GetInputFactories, which hands them over lowest
	 * first), so AND / OR and Realize Selection test them in that order. Equal priorities retain their connection
	 * order. The order never changes what is selected, only how soon AND / OR stop.
	 */
	PCGKITCHENDYNMESH_API void SortByPriority(
		TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& Factories);

	/** Evaluates one factory across its requested domain and materializes the matching mesh elements. */
	PCGKITCHENDYNMESH_API bool EvaluateFactory(
		const UPCGUtilsDynMeshSelectionFactoryData* Factory,
		const FPCGUtilsDynMeshSelectionEvaluationContext& EvaluationContext,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection);
}
