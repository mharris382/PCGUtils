// Copyright Max Harris
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#include "Factories/PCGUtilsDynMeshSelectionFactory.h"

#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"

namespace
{
	/** Tests every element of one type and records the passing ones; edges are stored once per adjacent triangle. */
	void MaterializeSelectionOperation(const FPCGUtilsDynMeshSelectionOperation& Operation,
		const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType ElementType,
		UE::Geometry::EGeometryTopologyType TopologyType, UE::Geometry::FGeometrySelection& OutSelection)
	{
		using namespace UE::Geometry;
		OutSelection.InitializeTypes(ElementType, TopologyType);
		if (ElementType == EGeometryElementType::Vertex)
		{
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				if (Operation.TestElement(VertexID))
				{
					OutSelection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded());
				}
			}
		}
		else if (ElementType == EGeometryElementType::Edge)
		{
			for (const int32 EdgeID : Mesh.EdgeIndicesItr())
			{
				if (Operation.TestElement(EdgeID))
				{
					Mesh.EnumerateTriEdgeIDsFromEdgeID(EdgeID, [&OutSelection](FMeshTriEdgeID TriEdgeID)
					{
						OutSelection.Selection.Add(FGeoSelectionID::MeshEdge(TriEdgeID).Encoded());
					});
				}
			}
		}
		else if (ElementType == EGeometryElementType::Face)
		{
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				if (Operation.TestElement(TriangleID))
				{
					OutSelection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
				}
			}
		}
	}

	/**
	 * Selection Domain: tests the inner predicate on one fixed element type and converts the result to whatever
	 * element type the consumer asked for. Sits inside the Invert wrapper, so Invert still complements in the
	 * consumer's type, which is what the Invert tooltip has always promised.
	 */
	class FFixedDomainSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		FFixedDomainSelectionOperation(TSharedPtr<FPCGUtilsDynMeshSelectionOperation> InInner,
			UE::Geometry::EGeometryElementType InFixedElementType, bool bInAllowPartialInclusion)
			: Inner(MoveTemp(InInner)), FixedElementType(InFixedElementType), bAllowPartialInclusion(bInAllowPartialInclusion)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) || !Inner)
			{
				return false;
			}
			if (InSelectionContext.Domain.ElementType == FixedElementType)
			{
				bPassThrough = true;
				return Inner->Initialize(InSelectionContext);
			}

			FPCGUtilsDynMeshSelectionDomain FixedDomain = InSelectionContext.Domain;
			FixedDomain.ElementType = FixedElementType;
			FixedContext = MakeUnique<FPCGUtilsDynMeshSelectionEvaluationContext>(
				InSelectionContext.MeshData, InSelectionContext.Mesh, FixedDomain);
			if (!Inner->Initialize(*FixedContext))
			{
				return false;
			}

			UE::Geometry::FGeometrySelection FixedSelection;
			MaterializeSelectionOperation(*Inner, InSelectionContext.Mesh, FixedElementType, FixedDomain.TopologyType, FixedSelection);
			UE::Geometry::FGeometrySelection Converted;
			if (!PCGUtilsDynMeshSelectionDomains::ConvertSelection(InSelectionContext.MeshData, InSelectionContext.Mesh,
				FixedSelection, InSelectionContext.Domain.ElementType, bAllowPartialInclusion, Converted))
			{
				return false;
			}
			if (Converted.IsEmpty())
			{
				return true;
			}
			FGeometryScriptMeshSelection ScriptSelection;
			ScriptSelection.SetSelection(Converted);
			TArray<int32> IDs;
			const EGeometryScriptIndexType IndexType =
				PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(InSelectionContext.Domain.ElementType);
			if (ScriptSelection.ConvertToMeshIndexArray(InSelectionContext.Mesh, IDs, IndexType) != IndexType)
			{
				return false;
			}
			ConvertedIDs.Append(IDs);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return bPassThrough ? Inner->TestElement(ElementID) : ConvertedIDs.Contains(ElementID);
		}

	private:
		TSharedPtr<FPCGUtilsDynMeshSelectionOperation> Inner;
		UE::Geometry::EGeometryElementType FixedElementType;
		bool bAllowPartialInclusion = true;
		bool bPassThrough = false;
		TUniquePtr<FPCGUtilsDynMeshSelectionEvaluationContext> FixedContext;
		TSet<int32> ConvertedIDs;
	};

	class FInvertedSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FInvertedSelectionOperation(TSharedPtr<FPCGUtilsDynMeshSelectionOperation> InInner)
			: Inner(MoveTemp(InInner))
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			return FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext)
				&& Inner && Inner->Initialize(InSelectionContext);
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return Inner && !Inner->TestElement(ElementID);
		}

	private:
		TSharedPtr<FPCGUtilsDynMeshSelectionOperation> Inner;
	};

	class FLiteralSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FLiteralSelectionOperation(const UPCGUtilsDynMeshLiteralSelectionFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) ||
				!Factory || !Factory->SelectionData || !InSelectionContext.MeshData ||
				Factory->SelectionData->GetSourceMeshData() != InSelectionContext.MeshData)
			{
				return false;
			}

			UE::Geometry::FGeometrySelection ConvertedSelection;
			if (!PCGUtilsDynMeshSelectionDomains::ConvertSelection(
				InSelectionContext.MeshData, InSelectionContext.Mesh,
				Factory->SelectionData->GetSelection(), InSelectionContext.Domain.ElementType,
				Factory->bAllowPartialInclusion, ConvertedSelection))
			{
				return false;
			}

			FGeometryScriptMeshSelection ScriptSelection;
			ScriptSelection.SetSelection(ConvertedSelection);
			TArray<int32> ElementIDs;
			const EGeometryScriptIndexType IndexType =
				PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(InSelectionContext.Domain.ElementType);
			if (ScriptSelection.ConvertToMeshIndexArray(
				InSelectionContext.Mesh, ElementIDs, IndexType) != IndexType)
			{
				return false;
			}

			SelectedElementIDs.Append(ElementIDs);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return SelectedElementIDs.Contains(ElementID);
		}

	private:
		TObjectPtr<const UPCGUtilsDynMeshLiteralSelectionFactoryData> Factory;
		TSet<int32> SelectedElementIDs;
	};
}

PCG_DEFINE_TYPE_INFO(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo, UPCGUtilsDynMeshSelectionFactoryData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo)

bool UPCGUtilsDynMeshSelectionFactoryData::SupportsDomain(
	const FPCGUtilsDynMeshSelectionDomain& Domain) const
{
	return Domain.TopologyType == UE::Geometry::EGeometryTopologyType::Triangle;
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGUtilsDynMeshSelectionFactoryData::CreateOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshSelectionOperation> Operation = CreateOperationWithContextInternal(InContext);
	UE::Geometry::EGeometryElementType FixedElementType;
	if (Operation && GetFixedElementType(FixedElementType))
	{
		Operation->BindContext(InContext);
		Operation = MakeShared<FFixedDomainSelectionOperation>(
			MoveTemp(Operation), FixedElementType, AllowsPartialInclusionWhenConverting());
	}
	if (Operation && bInvertSelection)
	{
		// Child selectors are often evaluated directly by composite operations, so inversion belongs in the
		// operation wrapper rather than only in the top-level materializer.
		Operation->BindContext(InContext);
		Operation = MakeShared<FInvertedSelectionOperation>(MoveTemp(Operation));
	}
	if (Operation)
	{
		Operation->BindContext(InContext);
	}
	return Operation;
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGUtilsDynMeshSelectionFactoryData::CreateOperationInternal() const
{
	return nullptr;
}

void UPCGUtilsDynMeshSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		bool bInvert = bInvertSelection;
		Ar << bInvert;
		uint8 Domain = static_cast<uint8>(SelectionDomain);
		Ar << Domain;
	}
}

bool UPCGUtilsDynMeshSelectionFactoryData::SupportsSelectionDomain(UE::Geometry::EGeometryElementType ElementType) const
{
	FPCGUtilsDynMeshSelectionDomain Domain;
	Domain.ElementType = ElementType;
	return SupportsDomain(Domain);
}

bool UPCGUtilsDynMeshSelectionFactoryData::GetFixedElementType(UE::Geometry::EGeometryElementType& OutElementType) const
{
	switch (SelectionDomain)
	{
	case EPCGUtilsDynMeshSelectorDomain::Vertices: OutElementType = UE::Geometry::EGeometryElementType::Vertex; return true;
	case EPCGUtilsDynMeshSelectorDomain::Edges: OutElementType = UE::Geometry::EGeometryElementType::Edge; return true;
	case EPCGUtilsDynMeshSelectorDomain::Triangles: OutElementType = UE::Geometry::EGeometryElementType::Face; return true;
	default: return false;
	}
}

bool UPCGUtilsDynMeshLiteralSelectionFactoryData::SupportsDomain(
	const FPCGUtilsDynMeshSelectionDomain& Domain) const
{
	return Domain.TopologyType == UE::Geometry::EGeometryTopologyType::Triangle &&
		(Domain.ElementType == UE::Geometry::EGeometryElementType::Vertex ||
		 Domain.ElementType == UE::Geometry::EGeometryElementType::Edge ||
		 Domain.ElementType == UE::Geometry::EGeometryElementType::Face);
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation>
UPCGUtilsDynMeshLiteralSelectionFactoryData::CreateOperationInternal() const
{
	return MakeShared<FLiteralSelectionOperation>(this);
}

void UPCGUtilsDynMeshLiteralSelectionFactoryData::AddToCrc(
	FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint32 SelectionCrc = SelectionData ? SelectionData->GetOrComputeCrc(true).GetValue() : 0;
		bool bAllowPartial = bAllowPartialInclusion;
		Ar << SelectionCrc;
		Ar << bAllowPartial;
	}
}

bool FPCGUtilsDynMeshSelectionOperation::Initialize(
	const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext)
{
	SelectionContext = &InSelectionContext;
	return true;
}

namespace PCGUtilsDynMeshFactories
{
	const TSet<FPCGDataTypeBaseId>& GetSelectionFactoryTypes()
	{
		static const TSet<FPCGDataTypeBaseId> Types = {FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId()};
		return Types;
	}
}

void PCGUtilsDynMeshSelectionFactories::SortByPriority(
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& Factories)
{
	Factories.StableSort([](const UPCGUtilsDynMeshSelectionFactoryData& A,
		const UPCGUtilsDynMeshSelectionFactoryData& B)
	{
		return A.Priority > B.Priority;
	});
}

bool PCGUtilsDynMeshSelectionFactories::EvaluateFactory(
	const UPCGUtilsDynMeshSelectionFactoryData* Factory,
	const FPCGUtilsDynMeshSelectionEvaluationContext& EvaluationContext,
	FPCGContext* Context,
	UE::Geometry::FGeometrySelection& OutSelection)
{
	using namespace UE::Geometry;
	if (!Factory || !Factory->SupportsDomain(EvaluationContext.Domain))
	{
		return false;
	}

	TSharedPtr<FPCGUtilsDynMeshSelectionOperation> Operation = Factory->CreateOperation(Context);
	if (!Operation || !Operation->Initialize(EvaluationContext))
	{
		return false;
	}

	const EGeometryElementType ElementType = EvaluationContext.Domain.ElementType;
	if (ElementType != EGeometryElementType::Vertex && ElementType != EGeometryElementType::Edge &&
		ElementType != EGeometryElementType::Face)
	{
		return false;
	}
	MaterializeSelectionOperation(*Operation, EvaluationContext.Mesh, ElementType,
		EvaluationContext.Domain.TopologyType, OutSelection);
	return true;
}
