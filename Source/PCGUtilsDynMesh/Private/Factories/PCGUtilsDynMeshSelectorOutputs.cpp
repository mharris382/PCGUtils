// Copyright Max Harris

#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"

#include "Algo/AllOf.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

FPCGUtilsDynMeshLayerRule& FPCGUtilsDynMeshLayerRule::AddFaces(TArray<int32> Values)
{
	FPCGUtilsDynMeshLayerRuleTerm& Term = Terms.AddDefaulted_GetRef();
	Term.Kind = EPCGUtilsDynMeshLayerRuleTermKind::Faces;
	Term.Values = MoveTemp(Values);
	return *this;
}

FPCGUtilsDynMeshLayerRule& FPCGUtilsDynMeshLayerRule::AddInterface(TArray<int32> Values, TArray<int32> OtherValues, bool bFacesInFaceDomain)
{
	FPCGUtilsDynMeshLayerRuleTerm& Term = Terms.AddDefaulted_GetRef();
	Term.Kind = EPCGUtilsDynMeshLayerRuleTermKind::Interface;
	Term.Values = MoveTemp(Values);
	Term.OtherValues = MoveTemp(OtherValues);
	Term.bFacesInFaceDomain = bFacesInFaceDomain;
	return *this;
}

FPCGUtilsDynMeshLayerRule& FPCGUtilsDynMeshLayerRule::AddOpenEdges(TArray<int32> Values, bool bFacesInFaceDomain)
{
	FPCGUtilsDynMeshLayerRuleTerm& Term = Terms.AddDefaulted_GetRef();
	Term.Kind = EPCGUtilsDynMeshLayerRuleTermKind::OpenEdges;
	Term.Values = MoveTemp(Values);
	Term.bFacesInFaceDomain = bFacesInFaceDomain;
	return *this;
}

FPCGUtilsDynMeshLayerRule& FPCGUtilsDynMeshLayerRule::Append(const FPCGUtilsDynMeshLayerRule& Other, bool bFacesInFaceDomain)
{
	for (FPCGUtilsDynMeshLayerRuleTerm Term : Other.Terms)
	{
		Term.bFacesInFaceDomain = Term.bFacesInFaceDomain && bFacesInFaceDomain;
		Terms.Add(MoveTemp(Term));
	}
	return *this;
}

UE::Geometry::EGeometryElementType FPCGUtilsDynMeshLayerRule::GetNaturalElementType() const
{
	const bool bAllEdges = !Terms.IsEmpty() && Algo::AllOf(Terms, [](const FPCGUtilsDynMeshLayerRuleTerm& Term) { return Term.IsEdgeTerm(); });
	return bAllEdges ? UE::Geometry::EGeometryElementType::Edge : UE::Geometry::EGeometryElementType::Face;
}

bool PCGUtilsDynMeshLayerRules::IsBetween(int32 First, int32 Second, TConstArrayView<int32> A, TConstArrayView<int32> B)
{
	auto InB = [B, A](int32 Value) { return B.IsEmpty() ? !A.Contains(Value) : B.Contains(Value); };
	return (A.Contains(First) && InB(Second)) || (A.Contains(Second) && InB(First));
}

void PCGUtilsDynMeshLayerRules::StampLayer(UE::Geometry::FDynamicMesh3& Mesh, FName LayerName, TFunctionRef<int32(int32)> ValueOf)
{
	using namespace UE::Geometry;
	if (LayerName.IsNone()) { return; }
	if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
	FDynamicMeshPolygroupAttribute* Layer = nullptr;
	for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
	{
		if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName() == LayerName) { Layer = Mesh.Attributes()->GetPolygroupLayer(Index); break; }
	}
	if (!Layer)
	{
		const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
		Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
		Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
		Layer->SetName(LayerName);
	}
	for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, ValueOf(TriangleID)); }
}

TSet<int32> FPCGUtilsDynMeshLayerRule::Evaluate(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer,
	UE::Geometry::EGeometryElementType ElementType) const
{
	using namespace UE::Geometry;
	TSet<int32> Result;
	if (!Layer) { return Result; }
	auto Value = [Layer](int32 TriangleID) { return Layer->GetValue(TriangleID); };

	for (const FPCGUtilsDynMeshLayerRuleTerm& Term : Terms)
	{
		if (Term.Kind == EPCGUtilsDynMeshLayerRuleTermKind::Faces)
		{
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				if (!Term.Values.Contains(Value(TriangleID))) { continue; }
				switch (ElementType)
				{
				case EGeometryElementType::Edge:
				{
					const FIndex3i Edges = Mesh.GetTriEdges(TriangleID);
					Result.Add(Edges.A); Result.Add(Edges.B); Result.Add(Edges.C);
					break;
				}
				case EGeometryElementType::Vertex:
				{
					const FIndex3i Corners = Mesh.GetTriangle(TriangleID);
					Result.Add(Corners.A); Result.Add(Corners.B); Result.Add(Corners.C);
					break;
				}
				default:
					Result.Add(TriangleID);
					break;
				}
			}
			continue;
		}
		if (ElementType == EGeometryElementType::Face && !Term.bFacesInFaceDomain) { continue; }
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			int32 First = INDEX_NONE, Second = INDEX_NONE;
			const bool bTwoFaces = PCGUtilsDynMeshLayerRules::EdgeGroups(Mesh, EdgeID, Value, First, Second);
			const bool bMember = Term.Kind == EPCGUtilsDynMeshLayerRuleTermKind::OpenEdges
				? !bTwoFaces && Term.Values.Contains(First)
				: bTwoFaces && PCGUtilsDynMeshLayerRules::IsBetween(First, Second, Term.Values, Term.OtherValues);
			if (!bMember) { continue; }
			const FIndex2i V = Mesh.GetEdgeV(EdgeID);
			const FIndex2i T = Mesh.GetEdgeT(EdgeID);
			switch (ElementType)
			{
			case EGeometryElementType::Edge:
				Result.Add(EdgeID);
				break;
			case EGeometryElementType::Vertex:
				Result.Add(V.A);
				Result.Add(V.B);
				if (bAdjacentCornersInVertexDomain)
				{
					for (const int32 TriangleID : { T.A, T.B })
					{
						if (!Mesh.IsTriangle(TriangleID)) { continue; }
						const FIndex3i Corners = Mesh.GetTriangle(TriangleID);
						Result.Add(Corners.A); Result.Add(Corners.B); Result.Add(Corners.C);
					}
				}
				break;
			default:
				if (Mesh.IsTriangle(T.A)) { Result.Add(T.A); }
				if (Mesh.IsTriangle(T.B)) { Result.Add(T.B); }
				break;
			}
		}
	}
	return Result;
}

FString FPCGUtilsDynMeshLayerRule::Describe() const
{
	auto Join = [](const TArray<int32>& Values)
	{
		TArray<FString> Parts;
		for (const int32 Value : Values) { Parts.Add(FString::FromInt(Value)); }
		return FString::Join(Parts, TEXT(", "));
	};
	TArray<FString> Parts;
	for (const FPCGUtilsDynMeshLayerRuleTerm& Term : Terms)
	{
		switch (Term.Kind)
		{
		case EPCGUtilsDynMeshLayerRuleTermKind::Faces:
			Parts.Add(TEXT("faces ") + Join(Term.Values));
			break;
		case EPCGUtilsDynMeshLayerRuleTermKind::Interface:
			Parts.Add(FString::Printf(TEXT("edges %s / %s"), *Join(Term.Values), Term.OtherValues.IsEmpty() ? TEXT("other") : *Join(Term.OtherValues)));
			break;
		default:
			Parts.Add(TEXT("open edges of ") + Join(Term.Values));
			break;
		}
	}
	return Parts.IsEmpty() ? FString(TEXT("nothing")) : FString::Join(Parts, TEXT(" | "));
}

void FPCGUtilsDynMeshLayerRule::AddToCrc(FArchive& Ar) const
{
	int32 Count = Terms.Num();
	Ar << Count;
	for (const FPCGUtilsDynMeshLayerRuleTerm& Term : Terms)
	{
		uint8 Kind = static_cast<uint8>(Term.Kind);
		TArray<int32> Values = Term.Values;
		TArray<int32> Other = Term.OtherValues;
		bool bFaces = Term.bFacesInFaceDomain;
		Ar << Kind << Values << Other << bFaces;
	}
	bool bAdjacent = bAdjacentCornersInVertexDomain;
	Ar << bAdjacent;
}
