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

	/**
	 * How far a face with this normal goes along it: Amount, times the share of the normal that lies on axes whose
	 * Direction is on, times those axes' scale. On a face square to an axis that is what OffsetSurfaceMaskedOffset gives.
	 */
	double OffsetSurfaceFaceDistance(const FVector3d& Normal, int32 Directions, double Amount, const FVector& Scale)
	{
		return Normal.Dot(OffsetSurfaceMaskedOffset(Normal, Directions, Amount, Scale));
	}

	/**
	 * The three axes of a symmetric 3x3 matrix and their strengths, by Jacobi rotations (which always settle, and a
	 * handful of sweeps is plenty at this size).
	 */
	void OffsetSurfaceEigen(double (&M)[3][3], FVector3d (&OutAxes)[3], double (&OutStrengths)[3])
	{
		double V[3][3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
		for (int32 Sweep = 0; Sweep < 12; ++Sweep)
		{
			for (int32 P = 0; P < 2; ++P)
			{
				for (int32 Q = P + 1; Q < 3; ++Q)
				{
					if (FMath::Abs(M[P][Q]) < 1.e-15) { continue; }
					const double Angle = 0.5 * FMath::Atan2(2.0 * M[P][Q], M[P][P] - M[Q][Q]);
					const double C = FMath::Cos(Angle);
					const double S = FMath::Sin(Angle);
					for (int32 K = 0; K < 3; ++K)
					{
						const double A = M[K][P], B = M[K][Q];
						M[K][P] = C * A + S * B;
						M[K][Q] = C * B - S * A;
					}
					for (int32 K = 0; K < 3; ++K)
					{
						const double A = M[P][K], B = M[Q][K];
						M[P][K] = C * A + S * B;
						M[Q][K] = C * B - S * A;
					}
					for (int32 K = 0; K < 3; ++K)
					{
						const double A = V[K][P], B = V[K][Q];
						V[K][P] = C * A + S * B;
						V[K][Q] = C * B - S * A;
					}
				}
			}
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutAxes[Axis] = FVector3d(V[0][Axis], V[1][Axis], V[2][Axis]);
			OutStrengths[Axis] = M[Axis][Axis];
		}
	}

	/** The faces around one vertex group that moves, for Keep Their Planes. Kept is empty away from the rim. */
	struct FOffsetSurfaceRim
	{
		struct FFace
		{
			FVector3d Normal;
			double Angle = 0.0;
		};
		TArray<FFace, TInlineAllocator<8>> Moving;
		TArray<FFace, TInlineAllocator<8>> Kept;
	};

	/**
	 * The shortest move that stays in the plane of every kept face and puts each moving face its own distance away (as
	 * near as it can where they disagree, by corner angle). Without kept faces that is the exact form of Parallel Faces,
	 * whose average falls a little short at a corner of unequal faces.
	 */
	FVector3d OffsetSurfaceSolveRim(const FOffsetSurfaceRim& Rim, int32 Directions, double Amount, const FVector& Scale,
		double ToleranceRadians, double MaxCornerStretch)
	{
		// Faces of one plane first: a flat cut face is many triangles, and a noisy one many slightly different ones.
		TArray<FOffsetSurfaceRim::FFace, TInlineAllocator<8>> Planes;
		const double CosTolerance = FMath::Cos(ToleranceRadians);
		for (const FOffsetSurfaceRim::FFace& Face : Rim.Kept)
		{
			FOffsetSurfaceRim::FFace* Plane = Planes.FindByPredicate([&](const FOffsetSurfaceRim::FFace& Other)
			{
				return Other.Normal.GetSafeNormal().Dot(Face.Normal) >= CosTolerance;
			});
			if (!Plane) { Plane = &Planes.AddDefaulted_GetRef(); Plane->Normal = FVector3d::Zero(); }
			Plane->Normal += Face.Normal * Face.Angle;
			Plane->Angle += Face.Angle;
		}
		Planes.Sort([](const FOffsetSurfaceRim::FFace& A, const FOffsetSurfaceRim::FFace& B) { return A.Angle > B.Angle; });

		TArray<FVector3d, TInlineAllocator<3>> Blocked;
		const double SinTolerance = FMath::Sin(ToleranceRadians);
		for (const FOffsetSurfaceRim::FFace& Plane : Planes)
		{
			FVector3d Rest = Plane.Normal.GetSafeNormal();
			for (const FVector3d& Direction : Blocked) { Rest -= Direction * Rest.Dot(Direction); }
			if (Rest.Length() > SinTolerance && Rest.Normalize()) { Blocked.Add(Rest); }
			if (Blocked.Num() == 3) { return FVector3d::Zero(); }
		}

		// Weighted least squares over the moving faces, seen only in the directions that are still free.
		double M[3][3] = {};
		FVector3d Right = FVector3d::Zero();
		double Total = 0.0, Farthest = 0.0;
		for (const FOffsetSurfaceRim::FFace& Face : Rim.Moving)
		{
			FVector3d Free = Face.Normal;
			for (const FVector3d& Direction : Blocked) { Free -= Direction * Free.Dot(Direction); }
			const double Distance = OffsetSurfaceFaceDistance(Face.Normal, Directions, Amount, Scale);
			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Column = 0; Column < 3; ++Column) { M[Row][Column] += Face.Angle * Free[Row] * Free[Column]; }
			}
			Right += Free * (Face.Angle * Distance);
			Total += Face.Angle;
			Farthest = FMath::Max(Farthest, FMath::Abs(Distance));
		}

		// Solved along the matrix's own axes, leaving out those the faces say next to nothing about: there a tiny
		// disagreement between almost parallel faces would become a huge sideways move.
		const double Smallest = Total * FMath::Square(FMath::Sin(0.5 * ToleranceRadians));
		FVector3d Axes[3];
		double Strengths[3];
		OffsetSurfaceEigen(M, Axes, Strengths);
		FVector3d Result = FVector3d::Zero();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (Strengths[Axis] > FMath::Max(Smallest, UE_DOUBLE_SMALL_NUMBER))
			{
				Result += Axes[Axis] * (Axes[Axis].Dot(Right) / Strengths[Axis]);
			}
		}
		const double Longest = Farthest * MaxCornerStretch;
		const double Length = Result.Length();
		return Length > Longest && Length > 0.0 ? Result * (Longest / Length) : Result;
	}

	/** Faces that turned inside out, over the pieces of one input. */
	struct FOffsetSurfaceReport final : public FPCGUtilsDynMeshIslandReport
	{
		int32 Flipped = 0;
		int32 Meshes = 0;
		virtual void Merge(const FPCGUtilsDynMeshIslandReport& Other) override
		{
			Flipped += static_cast<const FOffsetSurfaceReport&>(Other).Flipped;
			Meshes += static_cast<const FOffsetSurfaceReport&>(Other).Meshes;
		}
	};

	constexpr int32 OffsetSurfacePreset = 0;
	constexpr int32 OffsetOriginalSurfacePreset = 1;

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
TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshOffsetSurfaceSettings::GetPreconfiguredInfo() const
{
	return {
		{ PCGDynMeshOffsetSurfacePrivate::OffsetSurfacePreset, LOCTEXT("PresetLabel", "DynMesh | Offset Surface"),
			LOCTEXT("PresetTooltip", "Grows or shrinks a DynMesh, or every piece of a Geometry Collection, by moving its surface.") },
		{ PCGDynMeshOffsetSurfacePrivate::OffsetOriginalSurfacePreset, LOCTEXT("OriginalPresetLabel", "DynMesh | Offset Original Surface"),
			LOCTEXT("OriginalPresetTooltip", "Moves only the original surface of fractured pieces, and keeps the cut faces in their planes: the fronts of the bricks in a wall.") },
	};
}
#endif

void UPCGDynMeshOffsetSurfaceSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	if (PreconfiguredInfo.PreconfiguredIndex == PCGDynMeshOffsetSurfacePrivate::OffsetOriginalSurfacePreset)
	{
		Surface = EPCGUtilsDynMeshOffsetSurfaceFaces::OriginalSurface;
		UnmovedFaces = EPCGUtilsDynMeshOffsetUnmovedFaces::KeepTheirPlanes;
	}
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
		"or read per input from @Data. With a DynMesh Selection or Selector, only the selected vertices move. Also takes a "
		"Geometry Collection and offsets each piece, with Amount read per bone in @Data mode; Surface limits it to the "
		"original surface or the cut faces, and Unmoved Faces set to Keep Their Planes stops the others from tilting.");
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
	Operation->Surface = Surface;
	Operation->InternalFacesLayerName = InternalFacesLayerName;
	Operation->UnmovedFaces = UnmovedFaces;
	Operation->PlaneTolerance = PlaneTolerance;
	Operation->MaxCornerStretch = MaxCornerStretch;
	Operation->bTreatCoincidentAsOne = bTreatCoincidentAsOne;
	Operation->CoincidentTolerance = CoincidentTolerance;
	Operation->bRecomputeNormals = bRecomputeNormals;
	return Operation;
}

void FPCGUtilsDynMeshOffsetSurfaceOperation::LogIslandReport(
	const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& InReport) const
{
	const PCGDynMeshOffsetSurfacePrivate::FOffsetSurfaceReport& Report =
		static_cast<const PCGDynMeshOffsetSurfacePrivate::FOffsetSurfaceReport&>(InReport);
	if (Report.Flipped > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InsideOut",
			"Offset Surface (input {0}): {1} faces turned inside out, on {2} {2}|plural(one=mesh or piece,other=meshes or pieces). The offset is larger than the mesh is thick there, or than a hollow is wide; use a smaller Amount."),
			FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Report.Flipped), Report.Meshes), Invocation.Context);
	}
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
	const bool bKeepPlanes = bParallelFaces && UnmovedFaces == EPCGUtilsDynMeshOffsetUnmovedFaces::KeepTheirPlanes;
	if (bKeepPlanes && !(PlaneTolerance > 0.0 && PlaneTolerance < 90.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PlaneToleranceRange",
			"Offset Surface: Plane Tolerance is {0}; it must be above 0 and below 90 degrees."),
			FText::FromString(FString::SanitizeFloat(PlaneTolerance))), Invocation.Context);
		return false;
	}
	if (bTreatCoincidentAsOne && !(CoincidentTolerance >= 0.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ToleranceNegative",
			"Offset Surface: Coincident Tolerance is {0}; it must be 0 or more."),
			FText::FromString(FString::SanitizeFloat(CoincidentTolerance))), Invocation.Context);
		return false;
	}

	// Which faces a fracture made. Looked up before anything returns early, so a missing layer is always reported.
	int32 LayerIndex = INDEX_NONE;
	if (Surface != EPCGUtilsDynMeshOffsetSurfaceFaces::All)
	{
		if (InternalFacesLayerName.IsNone())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoLayerName",
				"Offset Surface: Surface is not All, but Internal Faces Layer Name is None; name the PolyGroup layer that marks the cut faces."),
				Invocation.Context);
			return false;
		}
		const FDynamicMesh3& Mesh = *TargetMesh->GetMeshPtr();
		for (int32 Index = 0; Mesh.HasAttributes() && Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName() == InternalFacesLayerName) { LayerIndex = Index; break; }
		}
		if (LayerIndex == INDEX_NONE)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoLayer",
				"Offset Surface (input {0}): Surface is not All, but the mesh has no PolyGroup layer '{1}', which says which faces a fracture made. Turn on Tag Internal Faces on GC | To DynMesh, wire the GC itself, or set Surface to All."),
				FText::AsNumber(Invocation.InputIndex), FText::FromName(InternalFacesLayerName)), Invocation.Context);
			return false;
		}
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
	const int32 WantedFaces = Surface == EPCGUtilsDynMeshOffsetSurfaceFaces::CutFaces ? 2 : 1;
	const double ToleranceRadians = FMath::DegreesToRadians(PlaneTolerance);
	int32 NumFlipped = 0;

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

		// Which faces move. Follow moves vertices, so there a face only says which of them may; Keep Their Planes needs to
		// know the faces themselves.
		const FDynamicMeshPolygroupAttribute* Layer = LayerIndex != INDEX_NONE ? Mesh.Attributes()->GetPolygroupLayer(LayerIndex) : nullptr;
		TArray<bool> FaceMoves;
		if (Layer || (bKeepPlanes && bHasSelection))
		{
			FaceMoves.Init(false, Mesh.MaxTriangleID());
			const EGeometryScriptMeshSelectionType SelectionType = Selection.GetSelectionType();
			const bool bFaceSelection = SelectionType == EGeometryScriptMeshSelectionType::Triangles || SelectionType == EGeometryScriptMeshSelectionType::Polygroups;
			if (bKeepPlanes && bHasSelection && bFaceSelection)
			{
				Selection.ProcessByTriangleID(Mesh, [&FaceMoves](int32 TriangleID) { FaceMoves[TriangleID] = true; }, false);
			}
			else
			{
				for (const int32 TriangleID : Mesh.TriangleIndicesItr())
				{
					const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
					FaceMoves[TriangleID] = !bKeepPlanes || (RootMoves[Roots[Triangle.A]] && RootMoves[Roots[Triangle.B]] && RootMoves[Roots[Triangle.C]]);
				}
			}
			TArray<bool> TouchesMovingFace;
			TouchesMovingFace.Init(false, MaxVertexID);
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				FaceMoves[TriangleID] = FaceMoves[TriangleID] && (!Layer || Layer->GetValue(TriangleID) == WantedFaces);
				if (FaceMoves[TriangleID])
				{
					const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
					for (int32 Corner = 0; Corner < 3; ++Corner) { TouchesMovingFace[Roots[Triangle[Corner]]] = true; }
				}
			}
			for (int32 Root = 0; Root < MaxVertexID; ++Root)
			{
				RootMoves[Root] = RootMoves[Root] && TouchesMovingFace[Root];
			}
		}

		const TArray<FVector3d> Unit = OffsetSurfaceGroupVectors(Mesh, Roots, bParallelFaces, Stretch);

		// Keep Their Planes solves every moving group from the faces around it.
		TMap<int32, FOffsetSurfaceRim> Rims;
		if (bKeepPlanes)
		{
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				const FVector3d Normal = Mesh.GetTriNormal(TriangleID);
				if (Normal.SquaredLength() < 0.5) { continue; } // Degenerate: it has no plane.
				const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 Root = Roots[Triangle[Corner]];
					if (!RootMoves[Root]) { continue; }
					FOffsetSurfaceRim& Rim = Rims.FindOrAdd(Root);
					(FaceMoves.IsEmpty() || FaceMoves[TriangleID] ? Rim.Moving : Rim.Kept).Add({Normal, Mesh.GetTriInternalAngleR(TriangleID, Corner)});
				}
			}
		}

		// Offsets come from the original shape only, so the order vertices move in does not matter.
		TMap<int32, FVector3d> RimOffsets;
		for (const TPair<int32, FOffsetSurfaceRim>& Rim : Rims)
		{
			RimOffsets.Add(Rim.Key, OffsetSurfaceSolveRim(Rim.Value, DirectionMask, AmountValue, ScaleValue, ToleranceRadians, Stretch));
		}
		TArray<TPair<int32, FVector3d>> Moves;
		TSet<int32> AffectedSet;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const int32 Root = Roots[VertexID];
			if (!RootMoves[Root]) { continue; }
			const FVector3d* RimOffset = RimOffsets.Find(Root);
			const FVector3d Offset = RimOffset ? *RimOffset : OffsetSurfaceMaskedOffset(Unit[Root], DirectionMask, AmountValue, ScaleValue);
			if (Offset.IsZero()) { continue; }
			Moves.Emplace(VertexID, Offset);
			for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID)) { AffectedSet.Add(TriangleID); }
		}
		if (Moves.IsEmpty())
		{
			return;
		}
		const TArray<int32> Affected = AffectedSet.Array();
		TArray<FVector3d> NormalsBefore;
		NormalsBefore.Reserve(Affected.Num());
		for (const int32 TriangleID : Affected) { NormalsBefore.Add(Mesh.GetTriNormal(TriangleID)); }
		for (const TPair<int32, FVector3d>& Move : Moves)
		{
			Mesh.SetVertex(Move.Key, Mesh.GetVertex(Move.Key) + Move.Value);
		}
		for (int32 Index = 0; Index < Affected.Num(); ++Index)
		{
			// A face with no area has a zero normal, and is not inside out.
			NumFlipped += Mesh.GetTriNormal(Affected[Index]).Dot(NormalsBefore[Index]) < -UE_DOUBLE_KINDA_SMALL_NUMBER ? 1 : 0;
		}

		if (!bRecompute)
		{
			return;
		}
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

	if (NumFlipped > 0)
	{
		const TSharedRef<FOffsetSurfaceReport> Report = MakeShared<FOffsetSurfaceReport>();
		Report->Flipped = NumFlipped;
		Report->Meshes = 1;
		// One of several runs for one input (a GC's pieces): the base adds the reports up and logs them once.
		if (Invocation.bIsIsland) { OutOutcome.IslandReport = Report; }
		else { LogIslandReport(Invocation, *Report); }
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
