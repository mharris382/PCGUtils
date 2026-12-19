// Copyright Max Harris

#include "Elements/Conversion/PCGDynMeshBoundSelectorToPoints.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshBoundSelectorToPoints"

#if WITH_EDITOR
FText UPCGDynMeshBoundSelectorToPointsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Bound Selector To Points");
}

FText UPCGDynMeshBoundSelectorToPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Gives what a bound Selector selects on the mesh it is bound to, as points: one per selected triangle (at its "
		"centroid), edge (at its middle) or vertex, whichever the Selector is about. Point Z follows the normal, and an "
		"edge's X follows the edge. One output per bound mesh, with the Selector input's tags. Wiring a bound Selector "
		"onto a Point pin inserts this node. A Selector that is not bound is an error (bind it with Select | Bind).");
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshBoundSelectorToPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Pin = Pins.Emplace_GetRef(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin,
		FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), true, true);
	Pin.SetRequiredPin();
#if WITH_EDITOR
	Pin.Tooltip = LOCTEXT("PinTooltip", "Bound Selectors: from Select | Bind, a Result pin, or a Selector node fed a bound Selector.");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshBoundSelectorToPointsSettings::OutputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, true)};
}

FPCGElementPtr UPCGDynMeshBoundSelectorToPointsSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshBoundSelectorToPointsElement>();
}

namespace PCGDynMeshBoundSelectorToPointsPrivate
{
	using namespace UE::Geometry;

	struct FSurfacePoint
	{
		FVector3d Position = FVector3d::Zero();
		FVector3d Normal = FVector3d::Zero();
		FVector3d Tangent = FVector3d::Zero();
		FVector4f Color = FVector4f::Zero();
		int32 NumColors = 0;
	};

	EGeometryElementType ResolveElementType(EPCGUtilsDynMeshSelectorDomain Setting, const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		switch (Setting)
		{
		case EPCGUtilsDynMeshSelectorDomain::Vertices: return EGeometryElementType::Vertex;
		case EPCGUtilsDynMeshSelectorDomain::Edges: return EGeometryElementType::Edge;
		case EPCGUtilsDynMeshSelectorDomain::Triangles: return EGeometryElementType::Face;
		default: return PCGUtilsDynMeshBoundSelectors::GetOwnElementType(Selector).Get(EGeometryElementType::Face);
		}
	}

	/** Adds VertexID's colour in TriangleID. */
	void AddColor(const FDynamicMesh3& Mesh, int32 TriangleID, int32 VertexID, FSurfacePoint& Point)
	{
		const FDynamicMeshColorOverlay* Colors = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;
		if (Colors && Colors->IsSetTriangle(TriangleID))
		{
			Point.Color += Colors->GetElement(Colors->GetElementIDAtVertex(TriangleID, VertexID));
			++Point.NumColors;
		}
	}

	FSurfacePoint MakePoint(const FDynamicMesh3& Mesh, EGeometryElementType ElementType, int32 ElementID)
	{
		FSurfacePoint Point;
		if (ElementType == EGeometryElementType::Face)
		{
			Point.Position = Mesh.GetTriCentroid(ElementID);
			Point.Normal = Mesh.GetTriNormal(ElementID);
			const FIndex3i Corners = Mesh.GetTriangle(ElementID);
			for (int32 Corner = 0; Corner < 3; ++Corner) { AddColor(Mesh, ElementID, Corners[Corner], Point); }
		}
		else if (ElementType == EGeometryElementType::Edge)
		{
			const FIndex2i Ends = Mesh.GetEdgeV(ElementID);
			const FIndex2i Triangles = Mesh.GetEdgeT(ElementID);
			Point.Position = Mesh.GetEdgePoint(ElementID, 0.5);
			Point.Tangent = Mesh.GetVertex(Ends.B) - Mesh.GetVertex(Ends.A);
			for (const int32 TriangleID : { Triangles.A, Triangles.B })
			{
				if (!Mesh.IsTriangle(TriangleID)) { continue; }
				Point.Normal += Mesh.GetTriNormal(TriangleID);
				AddColor(Mesh, TriangleID, Ends.A, Point);
				AddColor(Mesh, TriangleID, Ends.B, Point);
			}
		}
		else
		{
			Point.Position = Mesh.GetVertex(ElementID);
			Mesh.EnumerateVertexTriangles(ElementID, [&](int32 TriangleID)
			{
				const int32 Corner = Mesh.GetTriangle(TriangleID).IndexOf(ElementID);
				Point.Normal += Mesh.GetTriNormal(TriangleID) * Mesh.GetTriInternalAngleR(TriangleID, Corner);
				AddColor(Mesh, TriangleID, ElementID, Point);
			});
		}
		if (!Point.Normal.Normalize()) { Point.Normal = FVector3d::UnitZ(); }
		Point.Color = Point.NumColors > 0 ? Point.Color / static_cast<float>(Point.NumColors) : FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
		return Point;
	}
}

bool FPCGDynMeshBoundSelectorToPointsElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshBoundSelectorToPointsElement::ExecuteInternal);
	using namespace PCGDynMeshBoundSelectorToPointsPrivate;
	check(Context);
	const UPCGDynMeshBoundSelectorToPointsSettings* Settings = Context->GetInputSettings<UPCGDynMeshBoundSelectorToPointsSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Inputs[Index].Data);
		if (!Selector)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotSelector",
				"DynMesh | Bound Selector To Points: input {0} on pin 'Bound Selector' is not a DynMesh Selector."), FText::AsNumber(Index)), Context);
			continue;
		}
		const TArray<const UPCGData*> Targets = PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Selector);
		if (Targets.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotBound",
				"DynMesh | Bound Selector To Points: Selector {0} on pin 'Bound Selector' is not bound to a mesh. Bind it with Select | Bind."),
				FText::AsNumber(Index)), Context);
			continue;
		}

		const EGeometryElementType ElementType = ResolveElementType(Settings->PointPer, Selector);
		for (const UPCGData* Target : Targets)
		{
			const UPCGDynamicMeshData* MeshData = Cast<UPCGDynamicMeshData>(Target);
			FPCGUtilsDynMeshBuildResult BuilderResult;
			if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Target))
			{
				if (!PCGUtilsDynMeshBuilderRealization::BuildAuthored(Context, *Builder, Settings->BuilderSpace,
					LOCTEXT("NodeName", "DynMesh | Bound Selector To Points"), BuilderResult))
				{
					continue;
				}
				MeshData = BuilderResult.MeshData;
			}
			const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
			if (!DynamicMesh)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoMesh",
					"DynMesh | Bound Selector To Points: Selector {0} on pin 'Bound Selector' is bound to {1}, which holds no mesh."),
					FText::AsNumber(Index), FText::FromString(PCGUtilsDynMeshBoundSelectors::DescribeTarget(Target))), Context);
				continue;
			}

			const FDynamicMesh3& Mesh = DynamicMesh->GetMeshRef();
			FPCGUtilsDynMeshSelectionDomain Domain;
			Domain.ElementType = ElementType;
			FGeometrySelection Selection;
			if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(
				Selector, FPCGUtilsDynMeshSelectionEvaluationContext(MeshData, Mesh, Domain), Context, Selection))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EvaluationFailed",
					"DynMesh | Bound Selector To Points: Selector {0} on pin 'Bound Selector' could not be evaluated on {1}."),
					FText::AsNumber(Index), FText::FromString(PCGUtilsDynMeshBoundSelectors::DescribeTarget(Target))), Context);
				continue;
			}

			// An edge is listed once per side, as a triangle and its side; both resolve to the same mesh edge.
			TSet<int32> UniqueIDs;
			UniqueIDs.Reserve(Selection.Selection.Num());
			for (const uint64 EncodedID : Selection.Selection)
			{
				const uint32 GeometryID = FGeoSelectionID(EncodedID).GeometryID;
				if (ElementType != EGeometryElementType::Edge)
				{
					UniqueIDs.Add(static_cast<int32>(GeometryID));
					continue;
				}
				const FMeshTriEdgeID TriEdge(GeometryID);
				if (Mesh.IsTriangle(TriEdge.TriangleID))
				{
					UniqueIDs.Add(Mesh.GetTriEdge(TriEdge.TriangleID, TriEdge.TriEdgeIndex));
				}
			}
			TArray<int32> ElementIDs = UniqueIDs.Array();
			ElementIDs.Sort();

			const FTransform MeshToOutput = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
				Context, MeshData, Settings->bConvertWorldToLocal);
			UPCGPointArrayData* Points = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
			Points->SetNumPoints(ElementIDs.Num(), /*bInitializeValues=*/true);
			{
				auto Transforms = Points->GetTransformValueRange();
				auto Colors = Points->GetColorValueRange();
				auto Densities = Points->GetDensityValueRange();
				auto BoundsMin = Points->GetBoundsMinValueRange();
				auto BoundsMax = Points->GetBoundsMaxValueRange();
				for (int32 PointIndex = 0; PointIndex < ElementIDs.Num(); ++PointIndex)
				{
					const FSurfacePoint Point = MakePoint(Mesh, ElementType, ElementIDs[PointIndex]);
					Transforms[PointIndex] = PCGUtilsDynMeshSpaceHelpers::TransformSurfaceFrameToWorld(
						MeshToOutput, FVector(Point.Position), FVector(Point.Normal), FVector(Point.Tangent));
					Colors[PointIndex] = FVector4(Point.Color);
					Densities[PointIndex] = 1.0f;
					BoundsMin[PointIndex] = FVector::ZeroVector;
					BoundsMax[PointIndex] = FVector::ZeroVector;
				}
			}

			UPCGMetadata* Metadata = Points->MutableMetadata();
			const FName IDAttribute = ElementType == EGeometryElementType::Vertex ? Settings->VertexIndexAttribute
				: ElementType == EGeometryElementType::Edge ? Settings->EdgeIdAttribute : Settings->TriangleIdAttribute;
			if (!IDAttribute.IsNone())
			{
				FPCGMetadataDomain* Elements = Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
				FPCGMetadataAttribute<int32>* Attribute = Elements
					? Elements->FindOrCreateAttribute<int32>(IDAttribute, INDEX_NONE, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true) : nullptr;
				if (!Attribute)
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("BadAttributeName",
						"DynMesh | Bound Selector To Points: '{0}' is not a valid attribute name; the element IDs were not written."),
						FText::FromName(IDAttribute)), Context);
				}
				else
				{
					auto Entries = Points->GetMetadataEntryValueRange();
					for (int32 PointIndex = 0; PointIndex < ElementIDs.Num(); ++PointIndex)
					{
						Elements->InitializeOnSet(Entries[PointIndex]);
						Attribute->SetValue(Entries[PointIndex], ElementIDs[PointIndex]);
					}
				}
			}
			if (Settings->bCopyDataAttributes)
			{
				if (FPCGMetadataDomain* DataDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Data))
				{
					PCGUtilsDataDomain::CopyDataAttributes(MeshData, *DataDomain);
				}
			}
			if (Settings->bWriteMeshID)
			{
				PCGUtilsDynMeshIdentity::Stamp(*Points, *MeshData, Settings->Identity, /*bTopologyChanged=*/false);
			}

			FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Inputs[Index]);
			Output.Data = Points;
			Output.Pin = PCGPinConstants::DefaultOutputLabel;
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
