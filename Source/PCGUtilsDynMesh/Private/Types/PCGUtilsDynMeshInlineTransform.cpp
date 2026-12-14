// Copyright Max Harris

#include "Types/PCGUtilsDynMeshInlineTransform.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Math/RotationMatrix.h"

FPCGUtilsDynMeshInlineTransform::FPCGUtilsDynMeshInlineTransform() = default;

namespace PCGUtilsDynMeshInlineTransformInternal
{
	bool InlineAxisOn(int32 Flags, EPCGUtilsElementAxisFlags Axis)
	{
		return (Flags & static_cast<int32>(Axis)) != 0;
	}
}

FVector FPCGUtilsDynMeshInlineTransform::GetMaskedOffset() const
{
	using namespace PCGUtilsDynMeshInlineTransformInternal;
	return FVector(InlineAxisOn(OffsetAxes, EPCGUtilsElementAxisFlags::X) ? Offset.X : 0.0,
		InlineAxisOn(OffsetAxes, EPCGUtilsElementAxisFlags::Y) ? Offset.Y : 0.0,
		InlineAxisOn(OffsetAxes, EPCGUtilsElementAxisFlags::Z) ? Offset.Z : 0.0);
}

FRotator FPCGUtilsDynMeshInlineTransform::GetMaskedRotation() const
{
	using namespace PCGUtilsDynMeshInlineTransformInternal;
	// FRotator is (Pitch about Y, Yaw about Z, Roll about X).
	return FRotator(InlineAxisOn(RotationAxes, EPCGUtilsElementAxisFlags::Y) ? Rotation.Pitch : 0.0,
		InlineAxisOn(RotationAxes, EPCGUtilsElementAxisFlags::Z) ? Rotation.Yaw : 0.0,
		InlineAxisOn(RotationAxes, EPCGUtilsElementAxisFlags::X) ? Rotation.Roll : 0.0);
}

FVector FPCGUtilsDynMeshInlineTransform::GetMaskedScale() const
{
	using namespace PCGUtilsDynMeshInlineTransformInternal;
	return FVector(InlineAxisOn(ScaleAxes, EPCGUtilsElementAxisFlags::X) ? Scale.X : 1.0,
		InlineAxisOn(ScaleAxes, EPCGUtilsElementAxisFlags::Y) ? Scale.Y : 1.0,
		InlineAxisOn(ScaleAxes, EPCGUtilsElementAxisFlags::Z) ? Scale.Z : 1.0);
}

FTransform FPCGUtilsDynMeshInlineTransform::MakeLocalTransform(double Strength) const
{
	const FRotator R = GetMaskedRotation();
	const FVector S = FVector::OneVector + (GetMaskedScale() - FVector::OneVector) * Strength;
	return FTransform(FRotator(R.Pitch * Strength, R.Yaw * Strength, R.Roll * Strength), GetMaskedOffset() * Strength, S);
}

bool FPCGUtilsDynMeshInlineTransform::IsIdentity() const
{
	return !bEnabled || (GetMaskedOffset().IsZero() && GetMaskedRotation().IsZero() && GetMaskedScale().Equals(FVector::OneVector, 0.0));
}

void FPCGUtilsDynMeshInlineTransform::AddToCrc(FArchive& Ar) const
{
	bool bLocalEnabled = bEnabled;
	Ar << bLocalEnabled;
	if (!bEnabled) { return; }
	FVector LocalOffset = Offset, LocalScale = Scale, LocalAnchor = PivotAnchor;
	FRotator LocalRotation = Rotation;
	int32 Axes[3] = { OffsetAxes, RotationAxes, ScaleAxes };
	uint8 Enums[3] = { static_cast<uint8>(Pivot), static_cast<uint8>(Orientation), static_cast<uint8>(TangentReference) };
	Ar << LocalOffset << LocalRotation << LocalScale << LocalAnchor << Axes[0] << Axes[1] << Axes[2] << Enums[0] << Enums[1] << Enums[2];
}

namespace PCGUtilsDynMeshInlineTransformInternal
{
	using namespace UE::Geometry;

	/** Union-find over the target's vertices: an island is a set of vertices joined by the selected faces, or by mesh edges between selected vertices. */
	TArray<TArray<int32>> InlineTransformIslands(const FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target)
	{
		TMap<int32, int32> Index;
		for (const int32 VertexID : Target.Vertices) { Index.Add(VertexID, Index.Num()); }
		TArray<int32> Parent;
		Parent.SetNum(Index.Num());
		for (int32 I = 0; I < Parent.Num(); ++I) { Parent[I] = I; }
		auto Find = [&Parent](int32 I) { while (Parent[I] != I) { Parent[I] = Parent[Parent[I]]; I = Parent[I]; } return I; };
		auto Union = [&](int32 A, int32 B)
		{
			const int32* IA = Index.Find(A);
			const int32* IB = Index.Find(B);
			if (!IA || !IB) { return; }
			const int32 RA = Find(*IA), RB = Find(*IB);
			if (RA != RB) { Parent[FMath::Max(RA, RB)] = FMath::Min(RA, RB); }
		};
		if (!Target.Triangles.IsEmpty())
		{
			for (const int32 TriangleID : Target.Triangles)
			{
				if (!Mesh.IsTriangle(TriangleID)) { continue; }
				const FIndex3i T = Mesh.GetTriangle(TriangleID);
				Union(T.A, T.B);
				Union(T.B, T.C);
			}
		}
		else
		{
			for (const int32 VertexID : Target.Vertices)
			{
				if (!Mesh.IsVertex(VertexID)) { continue; }
				for (const int32 Neighbour : Mesh.VtxVerticesItr(VertexID)) { Union(VertexID, Neighbour); }
			}
		}
		// Islands in order of their lowest target index, vertices in target order: deterministic in both execution modes.
		TMap<int32, int32> RootToIsland;
		TArray<TArray<int32>> Islands;
		for (const int32 VertexID : Target.Vertices)
		{
			const int32 Root = Find(Index[VertexID]);
			int32* Island = RootToIsland.Find(Root);
			if (!Island) { Island = &RootToIsland.Add(Root, Islands.AddDefaulted()); }
			Islands[*Island].Add(VertexID);
		}
		return Islands;
	}

	/** Area-weighted face normal of the faces among Triangles whose corners are all in Vertices (null: every face), else the vertices' normals. */
	FVector3d InlineTransformNormal(const FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target, const TSet<int32>* Vertices)
	{
		FVector3d Sum = FVector3d::Zero();
		if (!Target.Triangles.IsEmpty())
		{
			for (const int32 TriangleID : Target.Triangles)
			{
				if (!Mesh.IsTriangle(TriangleID)) { continue; }
				if (Vertices && !Vertices->Contains(Mesh.GetTriangle(TriangleID).A)) { continue; }
				FVector3d Normal, Centroid;
				double Area = 0.0;
				Mesh.GetTriInfo(TriangleID, Normal, Area, Centroid);
				Sum += Normal * Area;
			}
		}
		else
		{
			for (const int32 VertexID : Target.Vertices)
			{
				if (Vertices && !Vertices->Contains(VertexID)) { continue; }
				Sum += FMeshNormals::ComputeVertexNormal(Mesh, VertexID);
			}
		}
		return Sum;
	}

	FVector3d InlineCentroid(const FDynamicMesh3& Mesh, TConstArrayView<int32> Vertices)
	{
		FVector3d Sum = FVector3d::Zero();
		int32 Count = 0;
		for (const int32 VertexID : Vertices)
		{
			if (Mesh.IsVertex(VertexID)) { Sum += Mesh.GetVertex(VertexID); ++Count; }
		}
		return Count > 0 ? Sum / Count : Sum;
	}

	FVector3d InlineMeshCentre(const FDynamicMesh3& Mesh)
	{
		return Mesh.VertexCount() > 0 ? Mesh.GetBounds().Center() : FVector3d::Zero();
	}

	/** The normal frame's rotation: Z along Normal, X the reference flattened onto the plane at right angles to it. */
	bool InlineNormalRotation(const FVector3d& NormalSum, const FVector3d& Centre, const FVector3d& MeshCentre, EPCGUtilsDynMeshTangentReference Reference, FQuat& OutRotation)
	{
		FVector3d Z = NormalSum;
		if (!Z.Normalize(1.e-12)) { return false; }
		TArray<FVector3d, TInlineAllocator<4>> Candidates;
		switch (Reference)
		{
		case EPCGUtilsDynMeshTangentReference::Radial:
			Candidates = { Centre - MeshCentre, FVector3d::UnitZ(), FVector3d::UnitX(), FVector3d::UnitY() };
			break;
		case EPCGUtilsDynMeshTangentReference::Forward:
			Candidates = { FVector3d::UnitX(), FVector3d::UnitY() };
			break;
		case EPCGUtilsDynMeshTangentReference::Up:
		default:
			Candidates = { FVector3d::UnitZ(), FVector3d::UnitX(), FVector3d::UnitY() };
			break;
		}
		for (const FVector3d& Candidate : Candidates)
		{
			FVector3d X = Candidate - Candidate.Dot(Z) * Z;
			// A reference within about 0.1 degrees of the normal gives no stable sideways direction.
			if (X.Length() > 1.e-3 * FMath::Max(Candidate.Length(), 1.e-12) && X.Normalize(1.e-12))
			{
				OutRotation = FRotationMatrix::MakeFromZX(FVector(Z), FVector(X)).ToQuat();
				return true;
			}
		}
		return false;
	}

	/** The frame's linear part (rotation and scale) for one group, origin not yet set. */
	FTransform InlineOrientationFrame(const FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target, const FPCGUtilsDynMeshInlineTransform& Transform,
		const FPCGUtilsDynMeshTransformFrames& Frames, const TSet<int32>* Island, TConstArrayView<int32> GroupVertices, FString* OutNote)
	{
		switch (Transform.Orientation)
		{
		case EPCGUtilsDynMeshTransformOrientation::World:
		{
			// World axes in mesh coordinates: the linear part of world -> mesh, as DynMesh | Transform's World space uses.
			const FTransform WorldToMesh = Frames.ActorTransform.Inverse();
			return FTransform(WorldToMesh.GetRotation(), FVector::ZeroVector, WorldToMesh.GetScale3D());
		}
		case EPCGUtilsDynMeshTransformOrientation::BuilderLocal:
			// Realised data has no Builder frame: Actor Local axes, the axes of DynMesh | Transform's fallback.
			return Frames.bHasBuilderFrame ? FTransform(Frames.BuilderFrame.GetRotation(), FVector::ZeroVector, Frames.BuilderFrame.GetScale3D()) : FTransform::Identity;
		case EPCGUtilsDynMeshTransformOrientation::Normal:
		case EPCGUtilsDynMeshTransformOrientation::IndividualNormals:
		{
			const bool bPerIsland = Transform.Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals;
			const FVector3d NormalSum = InlineTransformNormal(Mesh, Target, bPerIsland ? Island : nullptr);
			const FVector3d Centre = InlineCentroid(Mesh, bPerIsland ? GroupVertices : TConstArrayView<int32>(Target.Vertices));
			FQuat Rotation;
			if (InlineNormalRotation(NormalSum, Centre, InlineMeshCentre(Mesh), Transform.TangentReference, Rotation))
			{
				return FTransform(Rotation);
			}
			if (OutNote && OutNote->IsEmpty()) { *OutNote = TEXT("a Normal frame had no usable normal (the selected faces cancel out or have no area) and used Actor Local axes"); }
			return FTransform::Identity;
		}
		case EPCGUtilsDynMeshTransformOrientation::ActorLocal:
		default:
			return FTransform::Identity;
		}
	}

	/** The point at Anchor in the box of Vertices measured along the frame's axes, in mesh coordinates. */
	FVector3d InlineAnchorInBounds(const FDynamicMesh3& Mesh, TConstArrayView<int32> Vertices, const FTransform& Axes, const FVector& Anchor)
	{
		FBox Box(ForceInit);
		for (const int32 VertexID : Vertices)
		{
			if (Mesh.IsVertex(VertexID)) { Box += Axes.InverseTransformPosition(FVector(Mesh.GetVertex(VertexID))); }
		}
		if (!Box.IsValid) { return FVector3d::Zero(); }
		return FVector3d(Axes.TransformPosition(Box.Min + (Box.Max - Box.Min) * Anchor));
	}

	TArray<int32> InlineAllVertices(const FDynamicMesh3& Mesh)
	{
		TArray<int32> All;
		All.Reserve(Mesh.VertexCount());
		for (const int32 VertexID : Mesh.VertexIndicesItr()) { All.Add(VertexID); }
		return All;
	}
}

FPCGUtilsDynMeshTransformTarget PCGUtilsDynMeshInlineTransforms::TargetFromSelection(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection& Selection)
{
	FPCGUtilsDynMeshTransformTarget Target;
	if (Selection.IsEmpty()) { return Target; }
	FGeometryScriptMeshSelection Script;
	Script.SetSelection(Selection);
	TSet<int32> Seen;
	Script.ProcessByVertexID(Mesh, [&Target, &Seen](int32 VertexID)
	{
		bool bAlready = false;
		Seen.Add(VertexID, &bAlready);
		if (!bAlready) { Target.Vertices.Add(VertexID); }
	}, false);
	Target.Vertices.Sort();
	if (Selection.ElementType == UE::Geometry::EGeometryElementType::Face)
	{
		Script.ConvertToMeshIndexArray(Mesh, Target.Triangles, EGeometryScriptIndexType::Triangle);
		Target.Triangles.Sort();
	}
	return Target;
}

FPCGUtilsDynMeshTransformTarget PCGUtilsDynMeshInlineTransforms::TargetFromWholeMesh(const UE::Geometry::FDynamicMesh3& Mesh)
{
	FPCGUtilsDynMeshTransformTarget Target;
	Target.Vertices = PCGUtilsDynMeshInlineTransformInternal::InlineAllVertices(Mesh);
	Target.Triangles.Reserve(Mesh.TriangleCount());
	for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Target.Triangles.Add(TriangleID); }
	return Target;
}

void PCGUtilsDynMeshInlineTransforms::ResolveGroups(const UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target,
	const FPCGUtilsDynMeshInlineTransform& Transform, const FPCGUtilsDynMeshTransformFrames& Frames,
	TArray<FPCGUtilsDynMeshTransformGroup>& OutGroups, FString* OutNote)
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshInlineTransformInternal;
	OutGroups.Reset();
	if (Target.Vertices.IsEmpty()) { return; }

	const bool bPerIsland = Transform.Pivot == EPCGUtilsDynMeshTransformPivot::IndividualOrigins ||
		Transform.Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals;
	TArray<TArray<int32>> Groups;
	if (bPerIsland) { Groups = InlineTransformIslands(Mesh, Target); }
	else { Groups.Add(Target.Vertices); }

	// Whole-selection and whole-mesh quantities are read before anything moves, so every group sees the same mesh.
	OutGroups.Reserve(Groups.Num());
	TArray<int32> MeshVertices;
	for (TArray<int32>& Group : Groups)
	{
		TSet<int32> IslandSet;
		if (bPerIsland) { IslandSet.Append(Group); }
		FTransform Frame = InlineOrientationFrame(Mesh, Target, Transform, Frames, bPerIsland ? &IslandSet : nullptr, Group, OutNote);
		FVector3d Pivot = FVector3d::Zero();
		switch (Transform.Pivot)
		{
		case EPCGUtilsDynMeshTransformPivot::SelectionMedian:
			Pivot = InlineCentroid(Mesh, Target.Vertices);
			break;
		case EPCGUtilsDynMeshTransformPivot::SelectionBounds:
			Pivot = InlineAnchorInBounds(Mesh, Target.Vertices, Frame, Transform.PivotAnchor);
			break;
		case EPCGUtilsDynMeshTransformPivot::IndividualOrigins:
			Pivot = InlineAnchorInBounds(Mesh, Group, Frame, Transform.PivotAnchor);
			break;
		case EPCGUtilsDynMeshTransformPivot::MeshBounds:
			if (MeshVertices.IsEmpty()) { MeshVertices = InlineAllVertices(Mesh); }
			Pivot = InlineAnchorInBounds(Mesh, MeshVertices, Frame, Transform.PivotAnchor);
			break;
		case EPCGUtilsDynMeshTransformPivot::WorldOrigin:
			Pivot = FVector3d(Frames.ActorTransform.InverseTransformPosition(FVector::ZeroVector));
			break;
		case EPCGUtilsDynMeshTransformPivot::BuilderOrigin:
			// Realised data has no Builder frame: the mesh's bounds centre, DynMesh | Transform's fallback.
			Pivot = Frames.bHasBuilderFrame ? FVector3d(Frames.BuilderFrame.GetLocation()) : InlineMeshCentre(Mesh);
			break;
		case EPCGUtilsDynMeshTransformPivot::ActorOrigin:
		default:
			break;
		}
		Frame.SetTranslation(FVector(Pivot));
		FPCGUtilsDynMeshTransformGroup& Out = OutGroups.AddDefaulted_GetRef();
		Out.Vertices = MoveTemp(Group);
		Out.Frame = Frame;
	}
}

int32 PCGUtilsDynMeshInlineTransforms::Apply(UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target,
	const FPCGUtilsDynMeshInlineTransform& Transform, const FPCGUtilsDynMeshTransformFrames& Frames, double Strength, FString* OutNote)
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshInlineTransformInternal;
	if (Transform.IsIdentity() || Strength == 0.0 || Target.Vertices.IsEmpty()) { return 0; }
	const FTransform Local = Transform.MakeLocalTransform(Strength);

	TArray<FPCGUtilsDynMeshTransformGroup> Groups;
	ResolveGroups(Mesh, Target, Transform, Frames, Groups, OutNote);

	int32 Moved = 0;
	TSet<int32> Affected;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		const FTransform& Frame = Groups[GroupIndex].Frame;
		for (const int32 VertexID : Groups[GroupIndex].Vertices)
		{
			if (!Mesh.IsVertex(VertexID)) { continue; }
			// Applied one transform at a time, never composed: FTransform cannot hold the shear a non-uniform scale in a
			// turned frame needs.
			const FVector Position(Mesh.GetVertex(VertexID));
			Mesh.SetVertex(VertexID, FVector3d(Frame.TransformPosition(Local.TransformPosition(Frame.InverseTransformPosition(Position)))));
			for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID)) { Affected.Add(TriangleID); }
			++Moved;
		}
	}
	if (Moved > 0 && Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
	{
		FMeshNormals::RecomputeOverlayTriNormals(Mesh, Affected.Array(), /*bWeightByArea=*/true, /*bWeightByAngle=*/true);
	}
	return Moved;
}
