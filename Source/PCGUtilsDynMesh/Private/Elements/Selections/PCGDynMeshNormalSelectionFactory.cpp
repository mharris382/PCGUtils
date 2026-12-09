// Copyright Max Harris

#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Data/PCGDynamicMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Selections/PCGDynMeshSelectionNormalHelpers.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshNormalSelectionFactory"

namespace
{
	class FNormalSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		FNormalSelectionOperation(FVector InReferenceDirection, const FPCGUtilsDynMeshDotComparison& InComparison,
			bool bInAngleWeightedVertexNormals)
			: ReferenceDirection(InReferenceDirection), Comparison(InComparison)
			, bAngleWeightedVertexNormals(bInAngleWeightedVertexNormals)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext))
			{
				return false;
			}

			if (!ReferenceDirection.Normalize())
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("ZeroReferenceDirection", "Select by Normal requires a non-zero Reference Direction."),
					Context);
				return false;
			}

			// One threshold for the whole mesh: the constant, or a Data-domain attribute of the mesh.
			TArray<double> Thresholds;
			FText ThresholdError;
			if (!Comparison.ResolveThresholds(SelectionContext->MeshData, 1, Thresholds, ThresholdError))
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("BadThreshold", "Select by Normal: {0}. It is read from the mesh, as a Data-domain attribute."),
					ThresholdError), Context);
				return false;
			}
			ThresholdDot = Thresholds[0];

			const UE::Geometry::FDynamicMesh3& Mesh = SelectionContext->Mesh;
			Normals = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryNormals() : nullptr;
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			check(SelectionContext);
			const UE::Geometry::FDynamicMesh3& Mesh = SelectionContext->Mesh;

			if (SelectionContext->Domain.ElementType == UE::Geometry::EGeometryElementType::Face)
			{
				return Mesh.IsTriangle(ElementID) && Comparison.Test(
					FVector::DotProduct(FVector(Mesh.GetTriNormal(ElementID)), ReferenceDirection), ThresholdDot);
			}

			if (SelectionContext->Domain.ElementType == UE::Geometry::EGeometryElementType::Edge)
			{
				// An edge's own normal: the normalized average of its face normals, or its one face on a boundary.
				if (!Mesh.IsEdge(ElementID))
				{
					return false;
				}
				const UE::Geometry::FIndex2i Faces = Mesh.GetEdgeT(ElementID);
				FVector3d EdgeNormal = FVector3d::Zero();
				for (const int32 TriangleID : {Faces.A, Faces.B})
				{
					if (TriangleID != UE::Geometry::FDynamicMesh3::InvalidID && Mesh.IsTriangle(TriangleID))
					{
						EdgeNormal += Mesh.GetTriNormal(TriangleID);
					}
				}
				if (!EdgeNormal.Normalize())
				{
					return false;
				}
				return Comparison.Test(FVector::DotProduct(FVector(EdgeNormal), ReferenceDirection), ThresholdDot);
			}

			if (SelectionContext->Domain.ElementType == UE::Geometry::EGeometryElementType::Vertex &&
				Mesh.IsVertex(ElementID) && bAngleWeightedVertexNormals)
			{
				FVector3d VertexNormal = PCGDynMeshSelectionNormalHelpers::GetAngleWeightedFaceNormal(Mesh, ElementID);
				if (!VertexNormal.Normalize())
				{
					return false;
				}
				return Comparison.Test(FVector::DotProduct(FVector(VertexNormal), ReferenceDirection), ThresholdDot);
			}

			if (SelectionContext->Domain.ElementType == UE::Geometry::EGeometryElementType::Vertex &&
				Mesh.IsVertex(ElementID))
			{
				FVector3f VertexNormal = PCGDynMeshSelectionNormalHelpers::GetVertexNormal(
					Mesh, Normals, ElementID, FVector3f::UnitZ());
				if (!VertexNormal.Normalize())
				{
					return false;
				}
				return Comparison.Test(FVector::DotProduct(FVector(VertexNormal), ReferenceDirection), ThresholdDot);
			}

			return false;
		}

	private:
		FVector ReferenceDirection;
		FPCGUtilsDynMeshDotComparison Comparison;
		double ThresholdDot = 0.9;
		const UE::Geometry::FDynamicMeshNormalOverlay* Normals = nullptr;
		/** Selection Domain Vertices: geometric angle-weighted normal. Auto keeps the first normal-overlay element. */
		bool bAngleWeightedVertexNormals = false;
	};
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation>
UPCGDynMeshNormalSelectionFactoryData::CreateNativeOperationInternal() const
{
	return MakeShared<FNormalSelectionOperation>(ReferenceDirection, Comparison,
		SelectionDomain == EPCGUtilsDynMeshSelectorDomain::Vertices);
}

void UPCGDynMeshNormalSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		FVector Direction = ReferenceDirection;
		Ar << Direction;
		Comparison.AddToCrc(Ar);
	}
}

#if WITH_EDITOR
FText UPCGDynMeshNormalSelectionFactoryProviderSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Select | By Normal");
}

FText UPCGDynMeshNormalSelectionFactoryProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Selects elements whose normal points along Reference Direction. With Selection Domain Auto, vertex and face consumers test their own normals and edge consumers get the edges of the passing faces. Set Selection Domain to Edges to test each edge's own normal (the average of its two faces), for example to pick the nosing edges of stairs.");
}
#endif

void UPCGDynMeshNormalSelectionFactoryProviderSettings::PostLoad()
{
	Super::PostLoad();

	// A node saved before Comparison existed kept its threshold in DotThreshold, as a dot product that an
	// element's normal had to reach. A node that never changed that threshold saved nothing, and Comparison's
	// own defaults are that same rule.
	if (DotThreshold_DEPRECATED != UnsetLegacyDotThreshold)
	{
		Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Comparison.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater;
		Comparison.bUnsignedComparison = false;
		Comparison.ThresholdInput = EPCGUtilsDynMeshInputValueType::Constant;
		Comparison.DotConstant = FMath::Clamp(static_cast<double>(DotThreshold_DEPRECATED), -1.0, 1.0);
		DotThreshold_DEPRECATED = UnsetLegacyDotThreshold;
	}
}

const FPCGDataTypeBaseId& UPCGDynMeshNormalSelectionFactoryProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshNormalSelectionFactoryProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	UPCGDynMeshNormalSelectionFactoryData* Factory = InFactory
		? Cast<UPCGDynMeshNormalSelectionFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshNormalSelectionFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->ReferenceDirection = ReferenceDirection;
	Factory->Comparison = Comparison;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
