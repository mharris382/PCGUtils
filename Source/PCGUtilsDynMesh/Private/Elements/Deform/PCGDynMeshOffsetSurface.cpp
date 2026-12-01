// Copyright Max Harris

#include "Elements/Deform/PCGDynMeshOffsetSurface.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshOffsetSurface"

namespace PCGDynMeshOffsetSurfacePrivate
{
	/** Union-find over vertex IDs: coincident vertices end up sharing one root. */
	struct FOffsetSurfaceVertexGroups
	{
		TArray<int32> Parent;

		explicit FOffsetSurfaceVertexGroups(int32 Num)
		{
			Parent.SetNumUninitialized(Num);
			for (int32 Index = 0; Index < Num; ++Index) { Parent[Index] = Index; }
		}

		int32 Find(int32 Index)
		{
			while (Parent[Index] != Index)
			{
				Parent[Index] = Parent[Parent[Index]];
				Index = Parent[Index];
			}
			return Index;
		}

		void Join(int32 A, int32 B)
		{
			A = Find(A);
			B = Find(B);
			if (A != B) { Parent[FMath::Max(A, B)] = FMath::Min(A, B); }
		}
	};

	/** Each vertex's group root: itself, or (bJoinCoincident) the lowest vertex ID within Tolerance of it, transitively. */
	TArray<int32> OffsetSurfaceGroupRoots(const UE::Geometry::FDynamicMesh3& Mesh, bool bJoinCoincident, double Tolerance)
	{
		const int32 MaxVertexID = Mesh.MaxVertexID();
		FOffsetSurfaceVertexGroups Groups(MaxVertexID);
		if (bJoinCoincident)
		{
			// Cells at least as wide as the tolerance, so every coincident pair is in the same or a neighbouring cell.
			// A floor keeps cell coordinates inside int32 for large meshes; distances are still checked exactly.
			const double CellSize = FMath::Max(Tolerance, 0.01);
			const double ToleranceSquared = Tolerance * Tolerance;
			auto CellOf = [CellSize](const FVector3d& P)
			{
				auto Axis = [CellSize](double V)
				{
					return static_cast<int32>(FMath::Clamp(FMath::FloorToDouble(V / CellSize), -2.0e9, 2.0e9));
				};
				return FIntVector(Axis(P.X), Axis(P.Y), Axis(P.Z));
			};
			TMap<FIntVector, TArray<int32>> Cells;
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				const FVector3d Position = Mesh.GetVertex(VertexID);
				const FIntVector Cell = CellOf(Position);
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					for (int32 DY = -1; DY <= 1; ++DY)
					{
						for (int32 DZ = -1; DZ <= 1; ++DZ)
						{
							const TArray<int32>* Others = Cells.Find(Cell + FIntVector(DX, DY, DZ));
							if (!Others) { continue; }
							for (const int32 Other : *Others)
							{
								if (FVector3d::DistSquared(Position, Mesh.GetVertex(Other)) <= ToleranceSquared)
								{
									Groups.Join(VertexID, Other);
								}
							}
						}
					}
				}
				Cells.FindOrAdd(Cell).Add(VertexID);
			}
		}
		TArray<int32> Roots;
		Roots.SetNumUninitialized(MaxVertexID);
		for (int32 VertexID = 0; VertexID < MaxVertexID; ++VertexID)
		{
			Roots[VertexID] = Groups.Find(VertexID);
		}
		return Roots;
	}

	/**
	 * Per group root, the unit-Amount offset direction: the angle-weighted average of the face normals around the
	 * group, unit length (Vertex Normals) or lengthened so each of those faces moves one unit along its own normal
	 * (Parallel Faces; the engine's SelectionTriNormalsAngleWeightedAdjusted formula from FOffsetMeshRegion, over every
	 * face of every vertex in the group). Zero where the faces cancel out or there are none.
	 */
	TArray<FVector3d> OffsetSurfaceGroupVectors(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>& Roots,
		bool bParallelFaces, double MaxCornerStretch)
	{
		using namespace UE::Geometry;
		const int32 MaxVertexID = Mesh.MaxVertexID();
		TArray<FVector3d> Average;
		Average.Init(FVector3d::Zero(), MaxVertexID);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const FVector3d Normal = Mesh.GetTriNormal(TriangleID);
			if (Normal.SquaredLength() < 0.5) { continue; } // Degenerate: no direction to contribute.
			const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Average[Roots[Triangle[Corner]]] += Mesh.GetTriInternalAngleR(TriangleID, Corner) * Normal;
			}
		}
		for (FVector3d& Vector : Average)
		{
			if (!Vector.Normalize()) { Vector = FVector3d::Zero(); }
		}
		if (!bParallelFaces)
		{
			return Average;
		}

		// Each face needs the vector lengthened by 1 / cos(angle between the face normal and the vector) to land in its
		// offset plane; the faces' needs are averaged by corner angle, and each is capped at Max Corner Stretch.
		const double MinCos = FMath::Max(UE_DOUBLE_SMALL_NUMBER, 1.0 / FMath::Max(1.0, MaxCornerStretch));
		TArray<double> AngleSum;
		TArray<double> Stretch;
		AngleSum.Init(0.0, MaxVertexID);
		Stretch.Init(0.0, MaxVertexID);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const FVector3d Normal = Mesh.GetTriNormal(TriangleID);
			if (Normal.SquaredLength() < 0.5) { continue; }
			const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Root = Roots[Triangle[Corner]];
				const double Angle = Mesh.GetTriInternalAngleR(TriangleID, Corner);
				const double Cos = FMath::Max(MinCos, Normal.Dot(Average[Root]));
				AngleSum[Root] += Angle;
				Stretch[Root] += Angle / Cos;
			}
		}
		for (int32 Root = 0; Root < MaxVertexID; ++Root)
		{
			if (AngleSum[Root] > 0.0)
			{
				Average[Root] *= Stretch[Root] / AngleSum[Root];
			}
		}
		return Average;
	}

	/**
	 * The offset of one group: its unit vector with each axis kept only if the side it faces on that axis is in
	 * Directions, then times Amount and the axis's Amount Scale.
	 */
	FVector3d OffsetSurfaceMaskedOffset(const FVector3d& Unit, int32 Directions, double Amount, const FVector& Scale)
	{
		FVector3d Result = FVector3d::Zero();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Component = Unit[Axis];
			if (Component == 0.0) { continue; }
			const int32 Bit = 1 << (Axis * 2 + (Component > 0.0 ? 0 : 1));
			if (Directions & Bit)
			{
				Result[Axis] = Component * Amount * Scale[Axis];
			}
		}
		return Result;
	}

	const TCHAR* OffsetSurfaceAxisName(int32 Axis)
	{
		return Axis == 0 ? TEXT("X") : (Axis == 1 ? TEXT("Y") : TEXT("Z"));
	}
}

UPCGDynMeshOffsetSurfaceSettings::UPCGDynMeshOffsetSurfaceSettings()
	: Amount(10.0, TEXT("OffsetAmount"))
	, AmountScale(FVector(1.0), TEXT("AmountScale"))
{
}

#if WITH_EDITOR
FText UPCGDynMeshOffsetSurfaceSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Offset Surface");
}

FText UPCGDynMeshOffsetSurfaceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Grows (positive Amount) or shrinks (negative) a DynMesh by moving every vertex along its outward normal, keeping "
		"its topology. Parallel Faces keeps faces parallel and corners square, so a box grown by 10 is a box 20 bigger; "
		"Vertex Normals moves each vertex along its normal. Directions and Amount Scale limit or scale the offset per "
		"axis of the mesh's own (actor-local) space, as in Voxel | Offset Surface. Amount and Amount Scale are constants "
		"or read per input from @Data. With a DynMesh Selection or Selector, only the selected vertices move.");
}

EPCGChangeType UPCGDynMeshOffsetSurfaceSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshOffsetSurfaceSettings, Amount)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshOffsetSurfaceSettings, AmountScale))
	{
		// Switching between Constant and @Data decides whether the main pin accepts Builders.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FText UPCGDynMeshOffsetSurfaceSettings::GetBuilderInputRejectionReason() const
{
	return LOCTEXT("BuilderRejected",
		"Offset Surface reads Amount or Amount Scale from @Data, and a Builder has no @Data until it is realized. "
		"Realize the Builder first, or set both to Constant.");
}

FPCGElementPtr UPCGDynMeshOffsetSurfaceSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshOffsetSurfaceElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshOffsetSurfaceSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshOffsetSurfaceOperation> Operation = MakeShared<FPCGUtilsDynMeshOffsetSurfaceOperation>();
	Operation->Amount = Amount;
	Operation->AmountScale = AmountScale;
	Operation->Directions = Directions;
	Operation->Mode = Mode;
	Operation->MaxCornerStretch = MaxCornerStretch;
	Operation->bTreatCoincidentAsOne = bTreatCoincidentAsOne;
	Operation->CoincidentTolerance = CoincidentTolerance;
	Operation->bRecomputeNormals = bRecomputeNormals;
	return Operation;
}

bool FPCGUtilsDynMeshOffsetSurfaceOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGDynMeshOffsetSurfacePrivate;

	// Only vertex positions change, so a selection that was valid on the way in is still valid on the way out.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	UDynamicMesh* TargetMesh = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!TargetMesh)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoMesh",
			"Offset Surface (input {0}): the input has no DynMesh to offset."), FText::AsNumber(Invocation.InputIndex)),
			Invocation.Context);
		return false;
	}

	// The operation is shared across inputs, so per-input values are resolved into locals.
	const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
	double AmountValue = 0.0;
	FVector ScaleValue = FVector::OneVector;
	FText Error;
	if (!Amount.TryReadDataValue(Source, AmountValue, Error, LOCTEXT("AmountLabel", "Amount"), Invocation.InputIndex)
		|| !AmountScale.TryReadDataValue(Source, ScaleValue, Error, LOCTEXT("AmountScaleLabel", "Amount Scale"), Invocation.InputIndex))
	{
		PCGLog::LogErrorOnGraph(Error, Invocation.Context);
		return false;
	}

	if (!FMath::IsFinite(AmountValue))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AmountNotFinite",
			"Offset Surface (input {0}): Amount is {1}; it must be a finite number."),
			FText::AsNumber(Invocation.InputIndex), FText::FromString(FString::SanitizeFloat(AmountValue))), Invocation.Context);
		return false;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (!FMath::IsFinite(ScaleValue[Axis]))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ScaleNotFinite",
				"Offset Surface (input {0}): Amount Scale {1} is {2}; each axis must be a finite number."),
				FText::AsNumber(Invocation.InputIndex), FText::FromString(OffsetSurfaceAxisName(Axis)),
				FText::FromString(FString::SanitizeFloat(ScaleValue[Axis]))), Invocation.Context);
			return false;
		}
	}
	const bool bParallelFaces = Mode == EPCGUtilsDynMeshOffsetMode::ParallelFaces;
	if (bParallelFaces && !(MaxCornerStretch >= 1.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("StretchTooSmall",
			"Offset Surface: Max Corner Stretch is {0}; it must be 1 or more."),
			FText::FromString(FString::SanitizeFloat(MaxCornerStretch))), Invocation.Context);
		return false;
	}
	if (bTreatCoincidentAsOne && !(CoincidentTolerance >= 0.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ToleranceNegative",
			"Offset Surface: Coincident Tolerance is {0}; it must be 0 or more."),
			FText::FromString(FString::SanitizeFloat(CoincidentTolerance))), Invocation.Context);
		return false;
	}

	const int32 DirectionMask = Directions & static_cast<int32>(EPCGUtilsDynMeshOffsetDirections::All);
	if (AmountValue == 0.0 || DirectionMask == 0 || ScaleValue.IsZero())
	{
		return true; // Nothing moves.
	}

	FGeometryScriptMeshSelection Selection;
	if (Invocation.SelectionData)
	{
		Selection.SetSelection(Invocation.SelectionData->GetSelection());
	}
	const bool bHasSelection = Invocation.SelectionData != nullptr;
	const bool bJoinCoincident = bTreatCoincidentAsOne;
	const double Tolerance = CoincidentTolerance;
	const double Stretch = MaxCornerStretch;
	const bool bRecompute = bRecomputeNormals;

	TargetMesh->EditMesh([&](FDynamicMesh3& Mesh)
	{
		const int32 MaxVertexID = Mesh.MaxVertexID();
		const TArray<int32> Roots = OffsetSurfaceGroupRoots(Mesh, bJoinCoincident, Tolerance);

		// Which groups move: all of them, or those with a selected vertex (a coincident group moves as one so split
		// vertices never separate; without joining, each vertex is its own group).
		TArray<bool> RootMoves;
		RootMoves.Init(!bHasSelection, MaxVertexID);
		if (bHasSelection)
		{
			bool bAny = false;
			Selection.ProcessByVertexID(Mesh, [&RootMoves, &Roots, &bAny, MaxVertexID](int32 VertexID)
			{
				if (VertexID >= 0 && VertexID < MaxVertexID)
				{
					RootMoves[Roots[VertexID]] = true;
					bAny = true;
				}
			}, false);
			if (!bAny) { return; }
		}

		const TArray<FVector3d> Unit = OffsetSurfaceGroupVectors(Mesh, Roots, bParallelFaces, Stretch);

		// Offsets come from the original shape only, so the order vertices move in does not matter.
		TArray<int32> Moved;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const int32 Root = Roots[VertexID];
			if (!RootMoves[Root]) { continue; }
			const FVector3d Offset = OffsetSurfaceMaskedOffset(Unit[Root], DirectionMask, AmountValue, ScaleValue);
			if (Offset.IsZero()) { continue; }
			Mesh.SetVertex(VertexID, Mesh.GetVertex(VertexID) + Offset);
			Moved.Add(VertexID);
		}

		if (!bRecompute || Moved.IsEmpty())
		{
			return;
		}
		TSet<int32> AffectedSet;
		for (const int32 VertexID : Moved)
		{
			for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID)) { AffectedSet.Add(TriangleID); }
		}
		const TArray<int32> Affected = AffectedSet.Array();
		if (Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
		{
			// Recomputes the overlay's element normals in place, so its hard edges (split elements) stay hard.
			FMeshNormals::RecomputeOverlayTriNormals(Mesh, Affected, /*bWeightByArea=*/true, /*bWeightByAngle=*/true);
		}
		if (Mesh.HasVertexNormals())
		{
			FMeshNormals::QuickComputeVertexNormalsForTriangles(Mesh, Affected);
		}
	});
	return true;
}

#undef LOCTEXT_NAMESPACE
