// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshPathSweep.h"

#include "CompGeom/PolygonTriangulation.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshIndexMappings.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/PCGUtilsMeshWeld.h"
#include "DynamicMeshEditor.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshPathSweep"

namespace PCGUtilsDynMeshPathSweep
{
	namespace
	{
		using UE::Geometry::FDynamicMesh3;
		using UE::Geometry::FIndex3i;

		/** Builds a frame from a forward direction and an up hint; falls back to PrevUp, then world axes, when they are parallel. */
		FQuat PathSweepMakeFrame(const FVector& Forward, const FVector& UpHint, const FVector* PrevUp)
		{
			auto Orthogonal = [&Forward](const FVector& Up) { return Up - Forward * FVector::DotProduct(Up, Forward); };
			FVector Up = Orthogonal(UpHint);
			if (Up.SizeSquared() < 1e-8 && PrevUp)
			{
				Up = Orthogonal(*PrevUp);
			}
			if (Up.SizeSquared() < 1e-8)
			{
				Up = Orthogonal(FVector::UpVector);
			}
			if (Up.SizeSquared() < 1e-8)
			{
				Up = Orthogonal(FVector::ForwardVector);
			}
			return FRotationMatrix::MakeFromXZ(Forward, Up.GetSafeNormal()).ToQuat();
		}

		FVector PathSweepHermite(const FVector& P0, const FVector& M0, const FVector& P1, const FVector& M1, double T)
		{
			const double T2 = T * T;
			const double T3 = T2 * T;
			return (2.0 * T3 - 3.0 * T2 + 1.0) * P0 + (T3 - 2.0 * T2 + T) * M0
				+ (-2.0 * T3 + 3.0 * T2) * P1 + (T3 - T2) * M1;
		}

		FVector PathSweepHermiteDerivative(const FVector& P0, const FVector& M0, const FVector& P1, const FVector& M1, double T)
		{
			const double T2 = T * T;
			return (6.0 * T2 - 6.0 * T) * P0 + (3.0 * T2 - 4.0 * T + 1.0) * M0
				+ (-6.0 * T2 + 6.0 * T) * P1 + (3.0 * T2 - 2.0 * T) * M1;
		}

		/** Per-axis cross-section scale: fitted to Width x Height, or Width and Height as multipliers. */
		FVector2D PathSweepSectionScale(const FSweepOptions& Options, const FVector2D& Min, const FVector2D& Max)
		{
			if (!Options.bFitToSize)
			{
				return FVector2D(Options.Width, Options.Height);
			}
			const FVector2D Size = Max - Min;
			return FVector2D(
				Size.X > UE_KINDA_SMALL_NUMBER ? Options.Width / Size.X : 1.0,
				Size.Y > UE_KINDA_SMALL_NUMBER ? Options.Height / Size.Y : 1.0);
		}

		FVector PathSweepPlace(const FSegmentSample& Sample, const FVector2D& Offset)
		{
			return Sample.Position + PlaceOffset(Sample, Offset);
		}

		/** The path as the sweep uses it: corners made sharp in Mitre mode, plus frames and mitres. */
		struct FPathSweepPrepared
		{
			FPath SharpenedPath;
			const FPath* Path = nullptr;
			TArray<FQuat> Frames;
			TArray<FCornerMitre> Mitres;
		};

		void PathSweepPrepare(const FPath& InPath, const FSweepOptions& Options, FPathSweepPrepared& Out, FSweepResult& OutResult)
		{
			Out.Path = &InPath;
			if (UsesMitre(Options))
			{
				Out.SharpenedPath = InPath;
				SharpenCorners(Out.SharpenedPath, Options);
				Out.Path = &Out.SharpenedPath;
				Out.Mitres = ComputeCornerMitres(Out.SharpenedPath, Options);
				for (int32 Index = 0; Index < Out.Mitres.Num(); ++Index)
				{
					if (Out.Mitres[Index].Ratio > Out.Mitres[Index].Scale + UE_KINDA_SMALL_NUMBER)
					{
						if (OutResult.ClampedCorners++ == 0)
						{
							OutResult.FirstClampedPoint = Index;
							OutResult.FirstClampedRatio = Out.Mitres[Index].Ratio;
						}
					}
				}
			}
			Out.Frames = ComputePointFrames(*Out.Path, Options);
		}

		bool PathSweepValidatePath(const FPath& Path, FText& OutError)
		{
			if (Path.Points.Num() < 2)
			{
				OutError = FText::Format(LOCTEXT("PathTooShort", "the path has {0} points; at least 2 are needed"),
					FText::AsNumber(Path.Points.Num()));
				return false;
			}
			if (Path.bClosed && Path.Points.Num() < 3)
			{
				OutError = FText::Format(LOCTEXT("ClosedPathTooShort", "the path is closed and has {0} points; a closed path needs at least 3"),
					FText::AsNumber(Path.Points.Num()));
				return false;
			}
			return true;
		}

		/**
		 * Sets each normal element at the given vertices to the average of the elements around the vertex that point
		 * within HardEdgeAngle of it, so two welded copies shade as one surface across the seam.
		 */
		void PathSweepSmoothSeamNormals(FDynamicMesh3& Mesh, TConstArrayView<int32> Vertices, double HardEdgeAngle)
		{
			if (!Mesh.HasAttributes() || !Mesh.Attributes()->PrimaryNormals())
			{
				return;
			}
			UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
			const double CosLimit = FMath::Cos(FMath::DegreesToRadians(HardEdgeAngle));
			TArray<int32> Elements;
			TArray<FVector3f> Values;
			for (const int32 VertexID : Vertices)
			{
				if (!Mesh.IsVertex(VertexID))
				{
					continue;
				}
				Elements.Reset();
				for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID))
				{
					if (!Normals->IsSetTriangle(TriangleID))
					{
						continue;
					}
					const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
					const FIndex3i ElementTri = Normals->GetTriangle(TriangleID);
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						if (Tri[Corner] == VertexID)
						{
							Elements.AddUnique(ElementTri[Corner]);
						}
					}
				}
				Values.Reset();
				for (const int32 Element : Elements)
				{
					Values.Add(Normals->GetElement(Element));
				}
				for (int32 Index = 0; Index < Elements.Num(); ++Index)
				{
					FVector3f Sum = FVector3f::ZeroVector;
					for (int32 Other = 0; Other < Elements.Num(); ++Other)
					{
						if (FVector3f::DotProduct(Values[Index], Values[Other]) >= CosLimit)
						{
							Sum += Values[Other];
						}
					}
					if (!Sum.IsNearlyZero())
					{
						Normals->SetElement(Elements[Index], Sum.GetSafeNormal());
					}
				}
			}
		}

		/** One source mesh, measured in X-forward sweep space. */
		struct FPathSweepSourceInfo
		{
			double MinX = 0.0;
			double MaxX = 0.0;
			FVector2D CrossMin = FVector2D::ZeroVector;
			FVector2D CrossMax = FVector2D::ZeroVector;
			/** Per vertex ID: 0 middle, 1 front (bounds min plane), 2 back (bounds max plane). */
			TArray<uint8> Side;
			TArray<int32> FrontFaces;
			TArray<int32> BackFaces;
		};

		bool PathSweepAnalyseSource(const FDynamicMesh3& Mesh, const FMeshOptions& Options, int32 Segment,
			FPathSweepSourceInfo& OutInfo, FText& OutError)
		{
			if (Mesh.TriangleCount() == 0)
			{
				OutError = FText::Format(LOCTEXT("NoTriangles", "the mesh for segment {0} has no triangles"), FText::AsNumber(Segment));
				return false;
			}
			FBox Bounds(ForceInit);
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				Bounds += ToForwardSpace(Mesh.GetVertex(VertexID), Options.ForwardAxis);
			}
			OutInfo.MinX = Bounds.Min.X;
			OutInfo.MaxX = Bounds.Max.X;
			OutInfo.CrossMin = FVector2D(Bounds.Min.Y, Bounds.Min.Z);
			OutInfo.CrossMax = FVector2D(Bounds.Max.Y, Bounds.Max.Z);
			const double Length = OutInfo.MaxX - OutInfo.MinX;
			if (Length <= FMath::Max(2.0 * Options.PlaneTolerance, UE_KINDA_SMALL_NUMBER))
			{
				OutError = FText::Format(LOCTEXT("NoLength",
					"the mesh for segment {0} is {1} long on its forward axis; it must be longer than twice Plane Tolerance ({2})"),
					FText::AsNumber(Segment), FText::AsNumber(Length), FText::AsNumber(2.0 * Options.PlaneTolerance));
				return false;
			}

			OutInfo.Side.SetNumZeroed(Mesh.MaxVertexID());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				const double X = ToForwardSpace(Mesh.GetVertex(VertexID), Options.ForwardAxis).X;
				if (X - OutInfo.MinX <= Options.PlaneTolerance)
				{
					OutInfo.Side[VertexID] = 1;
				}
				else if (OutInfo.MaxX - X <= Options.PlaneTolerance)
				{
					OutInfo.Side[VertexID] = 2;
				}
			}
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
				const uint8 A = OutInfo.Side[Tri.A];
				if (A != 0 && A == OutInfo.Side[Tri.B] && A == OutInfo.Side[Tri.C])
				{
					(A == 1 ? OutInfo.FrontFaces : OutInfo.BackFaces).Add(TriangleID);
				}
			}
			return true;
		}

		struct FPathSweepRingVertex
		{
			int32 VertexID = INDEX_NONE;
			/** Fitted cross-section offset, before point scale: equal offsets land on equal positions at a seam. */
			FVector2D Offset = FVector2D::ZeroVector;
		};

		struct FPathSweepSeamGroup
		{
			FVector2D Offset = FVector2D::ZeroVector;
			TArray<int32> Back;
			TArray<int32> Front;
		};

		/**
		 * Groups the back ring of one segment and the front ring of the next by cross-section offset. A group with only
		 * one side joins the nearest group that has the other side. Returns false when the rings did not match one to one.
		 */
		bool PathSweepMatchSeam(TConstArrayView<FPathSweepRingVertex> BackRing, TConstArrayView<FPathSweepRingVertex> FrontRing,
			double Tolerance, TArray<FPathSweepSeamGroup>& OutGroups, int32& OutBackPositions, int32& OutFrontPositions)
		{
			const double ToleranceSquared = FMath::Square(FMath::Max(Tolerance, UE_KINDA_SMALL_NUMBER));
			auto FindGroup = [&OutGroups, ToleranceSquared](const FVector2D& Offset) -> FPathSweepSeamGroup&
			{
				for (FPathSweepSeamGroup& Group : OutGroups)
				{
					if (FVector2D::DistSquared(Group.Offset, Offset) <= ToleranceSquared)
					{
						return Group;
					}
				}
				FPathSweepSeamGroup& Group = OutGroups.AddDefaulted_GetRef();
				Group.Offset = Offset;
				return Group;
			};
			for (const FPathSweepRingVertex& Vertex : BackRing)
			{
				FindGroup(Vertex.Offset).Back.Add(Vertex.VertexID);
			}
			for (const FPathSweepRingVertex& Vertex : FrontRing)
			{
				FindGroup(Vertex.Offset).Front.Add(Vertex.VertexID);
			}

			OutBackPositions = 0;
			OutFrontPositions = 0;
			bool bMatched = true;
			for (const FPathSweepSeamGroup& Group : OutGroups)
			{
				OutBackPositions += Group.Back.IsEmpty() ? 0 : 1;
				OutFrontPositions += Group.Front.IsEmpty() ? 0 : 1;
				bMatched &= !Group.Back.IsEmpty() && !Group.Front.IsEmpty();
			}
			if (bMatched)
			{
				return true;
			}

			// Collapse: every one-sided group joins the nearest group that has the side it lacks.
			TArray<int32> Complete;
			for (int32 Index = 0; Index < OutGroups.Num(); ++Index)
			{
				if (!OutGroups[Index].Back.IsEmpty() && !OutGroups[Index].Front.IsEmpty())
				{
					Complete.Add(Index);
				}
			}
			TArray<FPathSweepSeamGroup> Result;
			TMap<int32, int32> TargetToResult;
			for (const int32 Index : Complete)
			{
				TargetToResult.Add(Index, Result.Add(OutGroups[Index]));
			}
			for (int32 Index = 0; Index < OutGroups.Num(); ++Index)
			{
				const FPathSweepSeamGroup& Group = OutGroups[Index];
				if (!Group.Back.IsEmpty() && !Group.Front.IsEmpty())
				{
					continue;
				}
				const bool bNeedsFront = Group.Front.IsEmpty();
				int32 Best = INDEX_NONE;
				double BestDistance = TNumericLimits<double>::Max();
				for (int32 Other = 0; Other < OutGroups.Num(); ++Other)
				{
					const FPathSweepSeamGroup& Candidate = OutGroups[Other];
					if (Other == Index || (bNeedsFront ? Candidate.Front.IsEmpty() : Candidate.Back.IsEmpty()))
					{
						continue;
					}
					const double Distance = FVector2D::DistSquared(Candidate.Offset, Group.Offset);
					if (Distance < BestDistance)
					{
						BestDistance = Distance;
						Best = Other;
					}
				}
				if (Best == INDEX_NONE)
				{
					// The other ring is empty: nothing to weld to.
					continue;
				}
				int32* ResultIndex = TargetToResult.Find(Best);
				if (!ResultIndex)
				{
					ResultIndex = &TargetToResult.Add(Best, Result.Add(OutGroups[Best]));
				}
				Result[*ResultIndex].Back.Append(Group.Back);
				Result[*ResultIndex].Front.Append(Group.Front);
			}
			OutGroups = MoveTemp(Result);
			return false;
		}
	}

	FVector ToForwardSpace(const FVector& P, EForwardAxis ForwardAxis)
	{
		switch (ForwardAxis)
		{
		case EForwardAxis::Y: return FVector(P.Y, -P.X, P.Z);
		case EForwardAxis::Z: return FVector(P.Z, P.Y, -P.X);
		default: return P;
		}
	}

	FVector FromForwardSpace(const FVector& P, EForwardAxis ForwardAxis)
	{
		switch (ForwardAxis)
		{
		case EForwardAxis::Y: return FVector(-P.Y, P.X, P.Z);
		case EForwardAxis::Z: return FVector(-P.Z, P.Y, P.X);
		default: return P;
		}
	}

	void DeriveTangents(FPath& Path)
	{
		const int32 Num = Path.Points.Num();
		if (Num < 2)
		{
			return;
		}
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const bool bHasPrev = Path.bClosed || Index > 0;
			const bool bHasNext = Path.bClosed || Index < Num - 1;
			const FVector& Here = Path.Points[Index].Position;
			const FVector Prev = bHasPrev ? Path.Points[(Index - 1 + Num) % Num].Position : Here;
			const FVector Next = bHasNext ? Path.Points[(Index + 1) % Num].Position : Here;
			// An end point uses its one segment's chord: the spline's auto tangent at an open end.
			const FVector Tangent = (bHasPrev && bHasNext) ? (Next - Prev) * 0.5 : (Next - Prev);
			Path.Points[Index].ArriveTangent = Tangent;
			Path.Points[Index].LeaveTangent = Tangent;
		}
		Path.bTangentsDerived = true;
	}

	bool UsesMitre(const FSweepOptions& Options)
	{
		return Options.CornerMode == ECornerMode::Mitre && FollowsTangent(Options.Orientation);
	}

	bool FollowsTangent(EOrientation Orientation)
	{
		return Orientation == EOrientation::FollowPath || Orientation == EOrientation::MinimumTwist;
	}

	void SharpenCorners(FPath& Path, const FSweepOptions& Options)
	{
		if (!UsesMitre(Options) || !Options.bUseTangents || !Path.bTangentsDerived)
		{
			return;
		}
		const int32 Num = Path.Points.Num();
		const double CosThreshold = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Options.SharpAngleThreshold, 0.0, 180.0)));
		if (Options.SharpAngleThreshold >= 180.0)
		{
			return;
		}
		// Measured on the original positions, so sharpening one point never changes another's verdict.
		TArray<FVector> Positions;
		Positions.Reserve(Num);
		for (const FPathPoint& Point : Path.Points)
		{
			Positions.Add(Point.Position);
		}
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const bool bHasPrev = Path.bClosed || Index > 0;
			const bool bHasNext = Path.bClosed || Index < Num - 1;
			if (!bHasPrev || !bHasNext)
			{
				continue;
			}
			const FVector In = Positions[Index] - Positions[(Index - 1 + Num) % Num];
			const FVector Out = Positions[(Index + 1) % Num] - Positions[Index];
			if (In.IsNearlyZero() || Out.IsNearlyZero())
			{
				continue;
			}
			// Turn angle >= threshold  <=>  cos(turn) <= cos(threshold).
			if (FVector::DotProduct(In.GetSafeNormal(), Out.GetSafeNormal()) <= CosThreshold + UE_DOUBLE_KINDA_SMALL_NUMBER)
			{
				Path.Points[Index].ArriveTangent = In;
				Path.Points[Index].LeaveTangent = Out;
			}
		}
	}

	TArray<FCornerMitre> ComputeCornerMitres(const FPath& Path, const FSweepOptions& Options)
	{
		TArray<FCornerMitre> Mitres;
		if (!UsesMitre(Options))
		{
			return Mitres;
		}
		const int32 Num = Path.Points.Num();
		Mitres.SetNum(Num);
		const double Limit = FMath::Max(1.0, Options.MitreLimit);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const bool bHasPrev = Path.bClosed || Index > 0;
			const bool bHasNext = Path.bClosed || Index < Num - 1;
			if (!bHasPrev || !bHasNext)
			{
				continue;
			}
			const FPathPoint& Point = Path.Points[Index];
			const FVector ChordIn = (Point.Position - Path.Points[(Index - 1 + Num) % Num].Position).GetSafeNormal();
			const FVector ChordOut = (Path.Points[(Index + 1) % Num].Position - Point.Position).GetSafeNormal();
			// The same two directions ComputePointFrames bisects, so the stretch axis lies in the cross-section plane.
			FVector In = Options.bUseTangents ? Point.ArriveTangent.GetSafeNormal() : FVector::ZeroVector;
			FVector Out = Options.bUseTangents ? Point.LeaveTangent.GetSafeNormal() : FVector::ZeroVector;
			if (In.IsNearlyZero() || Out.IsNearlyZero())
			{
				In = ChordIn;
				Out = ChordOut;
			}
			if (In.IsNearlyZero() || Out.IsNearlyZero())
			{
				continue;
			}
			const double Cos = FMath::Clamp(FVector::DotProduct(In, Out), -1.0, 1.0);
			const FVector Axis = (Out - In).GetSafeNormal();
			if (Cos > 1.0 - 1e-9 || Axis.IsNearlyZero())
			{
				continue;
			}
			// 1 / cos(turn / 2), with cos(turn / 2)^2 = (1 + cos(turn)) / 2.
			const double HalfCosSquared = 0.5 * (1.0 + Cos);
			const double Ratio = HalfCosSquared > 1e-12 ? 1.0 / FMath::Sqrt(HalfCosSquared) : TNumericLimits<double>::Max();
			FCornerMitre& Mitre = Mitres[Index];
			Mitre.Axis = Axis;
			Mitre.Ratio = Ratio;
			Mitre.Scale = FMath::Min(Ratio, Limit);
		}
		return Mitres;
	}

	FVector PlaceOffset(const FSegmentSample& Sample, const FVector2D& Offset)
	{
		FVector Placed = Sample.Rotation.RotateVector(FVector(0.0, Offset.X * Sample.Scale.X, Offset.Y * Sample.Scale.Y));
		if (Sample.MitreScale != 1.0)
		{
			Placed += Sample.MitreAxis * (FVector::DotProduct(Placed, Sample.MitreAxis) * (Sample.MitreScale - 1.0));
		}
		return Placed;
	}

	TArray<FQuat> ComputePointFrames(const FPath& Path, const FSweepOptions& Options)
	{
		const int32 Num = Path.Points.Num();
		TArray<FQuat> Frames;
		Frames.Reserve(Num);
		if (Options.Orientation == EOrientation::PointRotation)
		{
			for (const FPathPoint& Point : Path.Points)
			{
				Frames.Add(Point.Rotation.GetNormalized());
			}
			return Frames;
		}

		const bool bMinimumTwist = Options.Orientation == EOrientation::MinimumTwist;
		TArray<FVector> Forwards;
		if (bMinimumTwist)
		{
			Forwards.Reserve(Num);
		}
		FVector PrevForward = FVector::ForwardVector;
		FVector PrevUp = FVector::UpVector;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FPathPoint& Point = Path.Points[Index];
			const bool bHasPrev = Path.bClosed || Index > 0;
			const bool bHasNext = Path.bClosed || Index < Num - 1;
			FVector Forward = FVector::ZeroVector;
			if (Options.bUseTangents)
			{
				Forward = (bHasPrev ? Point.ArriveTangent.GetSafeNormal() : FVector::ZeroVector)
					+ (bHasNext ? Point.LeaveTangent.GetSafeNormal() : FVector::ZeroVector);
			}
			if (Forward.IsNearlyZero())
			{
				// Bisector of the two chords: the corner direction of a straight-segment path.
				const FVector In = bHasPrev ? (Point.Position - Path.Points[(Index - 1 + Num) % Num].Position).GetSafeNormal() : FVector::ZeroVector;
				const FVector Out = bHasNext ? (Path.Points[(Index + 1) % Num].Position - Point.Position).GetSafeNormal() : FVector::ZeroVector;
				Forward = In + Out;
				if (Forward.IsNearlyZero())
				{
					Forward = Out.IsNearlyZero() ? In : Out;
				}
			}
			Forward = Forward.IsNearlyZero() ? PrevForward : Forward.GetSafeNormal();
			// Follow Path reads every point's up axis. Minimum Twist reads only the first one and carries the up
			// after that by the smallest rotation from the previous forward to this one, so the roll never jumps
			// where a point's up axis runs close to the path.
			const FVector UpHint = (bMinimumTwist && Index > 0)
				? FQuat::FindBetweenNormals(PrevForward, Forward).RotateVector(PrevUp)
				: Point.Rotation.GetUpVector();
			const FQuat Frame = PathSweepMakeFrame(Forward, UpHint, Index > 0 ? &PrevUp : nullptr);
			Frames.Add(Frame);
			if (bMinimumTwist)
			{
				Forwards.Add(Forward);
			}
			PrevForward = Forward;
			PrevUp = Frame.GetUpVector();
		}

		if (bMinimumTwist && Path.bClosed && Num > 2)
		{
			// Carried once round a closed path, the up comes back rolled by the path's total twist. Spread that roll
			// evenly so the seam between the last point and the first is as smooth as every other segment.
			const FVector FirstUp = Frames[0].GetUpVector();
			const FVector ReturnedUp = FQuat::FindBetweenNormals(Forwards.Last(), Forwards[0]).RotateVector(PrevUp);
			const double Twist = FMath::Atan2(FVector::DotProduct(FVector::CrossProduct(FirstUp, ReturnedUp), Forwards[0]),
				FVector::DotProduct(FirstUp, ReturnedUp));
			for (int32 Index = 1; Index < Num; ++Index)
			{
				const FQuat Roll(Forwards[Index], -Twist * static_cast<double>(Index) / Num);
				Frames[Index] = (Roll * Frames[Index]).GetNormalized();
			}
		}
		return Frames;
	}

	FSegmentSample EvaluateSegment(const FPath& Path, TConstArrayView<FQuat> Frames, int32 Segment, double T,
		const FSweepOptions& Options, TConstArrayView<FCornerMitre> Mitres)
	{
		const int32 Num = Path.Points.Num();
		const int32 IndexA = Segment;
		const int32 IndexB = (Segment + 1) % Num;
		const FPathPoint& A = Path.Points[IndexA];
		const FPathPoint& B = Path.Points[IndexB];

		FSegmentSample Sample;
		const FVector2D ScaleA = Options.bUsePointScale ? A.Scale : FVector2D(1.0, 1.0);
		const FVector2D ScaleB = Options.bUsePointScale ? B.Scale : FVector2D(1.0, 1.0);
		if (T <= 0.0)
		{
			Sample.Position = A.Position;
			Sample.Rotation = Frames[IndexA];
			Sample.Scale = ScaleA;
			if (Mitres.IsValidIndex(IndexA))
			{
				Sample.MitreAxis = Mitres[IndexA].Axis;
				Sample.MitreScale = Mitres[IndexA].Scale;
			}
			return Sample;
		}
		if (T >= 1.0)
		{
			Sample.Position = B.Position;
			Sample.Rotation = Frames[IndexB];
			Sample.Scale = ScaleB;
			if (Mitres.IsValidIndex(IndexB))
			{
				Sample.MitreAxis = Mitres[IndexB].Axis;
				Sample.MitreScale = Mitres[IndexB].Scale;
			}
			return Sample;
		}

		Sample.Scale = FMath::Lerp(ScaleA, ScaleB, T);
		Sample.Rotation = FQuat::Slerp(Frames[IndexA], Frames[IndexB], T);
		if (Options.bUseTangents)
		{
			Sample.Position = PathSweepHermite(A.Position, A.LeaveTangent, B.Position, B.ArriveTangent, T);
			if (FollowsTangent(Options.Orientation))
			{
				const FVector Direction = PathSweepHermiteDerivative(A.Position, A.LeaveTangent, B.Position, B.ArriveTangent, T);
				if (!Direction.IsNearlyZero())
				{
					// Turn the interpolated frame so it faces along the curve; the roll stays interpolated.
					Sample.Rotation = FQuat::FindBetweenNormals(Sample.Rotation.GetForwardVector(), Direction.GetSafeNormal()) * Sample.Rotation;
				}
			}
		}
		else
		{
			Sample.Position = FMath::Lerp(A.Position, B.Position, T);
			if (UsesMitre(Options))
			{
				// A straight segment between two mitred corners: inner rings face along it, square to both offset
				// lines, instead of turning between the two bisectors (which would thin them).
				const FVector Chord = (B.Position - A.Position).GetSafeNormal();
				if (!Chord.IsNearlyZero())
				{
					Sample.Rotation = FQuat::FindBetweenNormals(Sample.Rotation.GetForwardVector(), Chord) * Sample.Rotation;
				}
			}
		}
		return Sample;
	}

	bool BuildProfileSweep(const FPath& InPath, TConstArrayView<FVector2D> Profile, const FProfileOptions& Options,
		FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError)
	{
		if (!PathSweepValidatePath(InPath, OutError))
		{
			return false;
		}
		FPathSweepPrepared Prepared;
		PathSweepPrepare(InPath, Options, Prepared, OutResult);
		const FPath& Path = *Prepared.Path;
		const int32 NumProfile = Profile.Num();
		if (NumProfile < 2 || (Options.bProfileClosed && NumProfile < 3))
		{
			OutError = FText::Format(LOCTEXT("ProfileTooShort", "the profile has {0} points; an open profile needs at least 2 and a closed one at least 3"),
				FText::AsNumber(NumProfile));
			return false;
		}

		// Cross-section offsets.
		FVector2D Min(TNumericLimits<double>::Max()), Max(TNumericLimits<double>::Lowest());
		for (const FVector2D& P : Profile)
		{
			Min = FVector2D::Min(Min, P);
			Max = FVector2D::Max(Max, P);
		}
		const FVector2D SectionScale = PathSweepSectionScale(Options, Min, Max);
		TArray<FVector2D> Offsets;
		Offsets.Reserve(NumProfile);
		double SignedArea = 0.0;
		for (int32 Index = 0; Index < NumProfile; ++Index)
		{
			Offsets.Add(Profile[Index] * SectionScale);
		}
		for (int32 Index = 0; Index < NumProfile; ++Index)
		{
			const FVector2D& P = Offsets[Index];
			const FVector2D& Q = Offsets[(Index + 1) % NumProfile];
			SignedArea += P.X * Q.Y - Q.X * P.Y;
		}
		// Faces point out of a closed profile whichever way it winds.
		const bool bReverse = (Options.bProfileClosed && SignedArea < 0.0) != Options.bFlipNormals;

		// Ring samples.
		const TArray<FQuat>& Frames = Prepared.Frames;
		const TConstArrayView<FCornerMitre> Mitres = Prepared.Mitres;
		const int32 NumSegments = Path.NumSegments();
		const int32 Steps = FMath::Max(0, Options.RingsPerSegment) + 1;
		TArray<FSegmentSample> Rings;
		TArray<float> RingKeys;
		TArray<int32> SeamRings;
		for (int32 Segment = 0; Segment < NumSegments; ++Segment)
		{
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				if (Step == 0 && (Segment > 0 || Path.bClosed))
				{
					SeamRings.Add(Rings.Num());
				}
				Rings.Add(EvaluateSegment(Path, Frames, Segment, static_cast<double>(Step) / Steps, Options, Mitres));
				RingKeys.Add(static_cast<float>(Segment + static_cast<double>(Step) / Steps));
			}
		}
		if (!Path.bClosed)
		{
			Rings.Add(EvaluateSegment(Path, Frames, NumSegments - 1, 1.0, Options, Mitres));
			RingKeys.Add(static_cast<float>(NumSegments));
		}
		const int32 NumRings = Rings.Num();

		OutMesh.Clear();
		OutMesh.EnableTriangleGroups();
		OutMesh.EnableAttributes();
		OutMesh.Attributes()->EnableMaterialID();
		UE::Geometry::FDynamicMeshUVOverlay* UVs = OutMesh.Attributes()->PrimaryUV();
		UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = OutMesh.Attributes()->GetMaterialID();

		TArray<int32> Vertices;
		Vertices.SetNumUninitialized(NumRings * NumProfile);
		for (int32 Ring = 0; Ring < NumRings; ++Ring)
		{
			for (int32 Index = 0; Index < NumProfile; ++Index)
			{
				Vertices[Ring * NumProfile + Index] = OutMesh.AppendVertex(PathSweepPlace(Rings[Ring], Offsets[Index]));
			}
		}
		OutResult.VertexPathKeys.Init(-1.0f, OutMesh.MaxVertexID());
		for (int32 Ring = 0; Ring < NumRings; ++Ring)
		{
			for (int32 Index = 0; Index < NumProfile; ++Index)
			{
				OutResult.VertexPathKeys[Vertices[Ring * NumProfile + Index]] = RingKeys[Ring];
			}
		}

		// UVs by distance: U around the profile, V along the path. Closed loops get a seam column / row.
		TArray<double> U;
		U.Add(0.0);
		const int32 NumUColumns = NumProfile + (Options.bProfileClosed ? 1 : 0);
		for (int32 Index = 1; Index < NumUColumns; ++Index)
		{
			U.Add(U.Last() + FVector2D::Distance(Offsets[Index - 1], Offsets[Index % NumProfile]));
		}
		TArray<double> V;
		V.Add(0.0);
		const int32 NumVRows = NumRings + (Path.bClosed ? 1 : 0);
		for (int32 Ring = 1; Ring < NumVRows; ++Ring)
		{
			V.Add(V.Last() + FVector::Distance(Rings[Ring - 1].Position, Rings[Ring % NumRings].Position));
		}
		TArray<int32> UVElements;
		UVElements.SetNumUninitialized(NumVRows * NumUColumns);
		for (int32 Row = 0; Row < NumVRows; ++Row)
		{
			for (int32 Column = 0; Column < NumUColumns; ++Column)
			{
				UVElements[Row * NumUColumns + Column] = UVs->AppendElement(
					FVector2f(static_cast<float>(U[Column] * Options.UVScale), static_cast<float>(V[Row] * Options.UVScale)));
			}
		}

		auto AddTriangle = [&](const FIndex3i& Tri, const FIndex3i& UVTri, int32 Group, int32 MaterialID) -> int32
		{
			const int32 TriangleID = OutMesh.AppendTriangle(Tri, Group);
			if (TriangleID >= 0)
			{
				UVs->SetTriangle(TriangleID, UVTri);
				MaterialIDs->SetValue(TriangleID, MaterialID);
			}
			return TriangleID;
		};

		const int32 NumRingPairs = Path.bClosed ? NumRings : NumRings - 1;
		const int32 NumEdges = Options.bProfileClosed ? NumProfile : NumProfile - 1;
		for (int32 Ring = 0; Ring < NumRingPairs; ++Ring)
		{
			const int32 NextRing = (Ring + 1) % NumRings;
			for (int32 Index = 0; Index < NumEdges; ++Index)
			{
				const int32 Next = (Index + 1) % NumProfile;
				const int32 A = Vertices[Ring * NumProfile + Index];
				const int32 B = Vertices[Ring * NumProfile + Next];
				const int32 C = Vertices[NextRing * NumProfile + Next];
				const int32 D = Vertices[NextRing * NumProfile + Index];
				const int32 UA = UVElements[Ring * NumUColumns + Index];
				const int32 UB = UVElements[Ring * NumUColumns + Index + 1];
				const int32 UC = UVElements[(Ring + 1) * NumUColumns + Index + 1];
				const int32 UD = UVElements[(Ring + 1) * NumUColumns + Index];
				// GetTriNormal is (C - A) x (B - A): this order faces out of a counter-clockwise profile.
				if (bReverse)
				{
					AddTriangle(FIndex3i(A, B, D), FIndex3i(UA, UB, UD), 0, Options.MaterialID);
					AddTriangle(FIndex3i(B, C, D), FIndex3i(UB, UC, UD), 0, Options.MaterialID);
				}
				else
				{
					AddTriangle(FIndex3i(A, D, B), FIndex3i(UA, UD, UB), 0, Options.MaterialID);
					AddTriangle(FIndex3i(B, D, C), FIndex3i(UB, UD, UC), 0, Options.MaterialID);
				}
			}
		}

		// Caps: a fill of the profile at each open end, sharing the ring vertices.
		if (Options.bCapEnds && Options.bProfileClosed && !Path.bClosed)
		{
			TArray<FIndex3i> CapTris;
			PolygonTriangulation::TriangulateSimplePolygon<double>(Offsets, CapTris, /*bOrientAsHoleFill=*/false);
			for (int32 End = 0; End < 2; ++End)
			{
				const int32 Ring = End == 0 ? 0 : NumRings - 1;
				TArray<int32> CapUVs;
				for (int32 Index = 0; Index < NumProfile; ++Index)
				{
					CapUVs.Add(UVs->AppendElement(FVector2f(Offsets[Index] * Options.UVScale)));
				}
				for (const FIndex3i& Tri : CapTris)
				{
					// With the mesh's normal convention a clockwise triangle in (right, up) faces forward; the start cap faces backward.
					const double Cross = (Offsets[Tri.B] - Offsets[Tri.A]) ^ (Offsets[Tri.C] - Offsets[Tri.A]);
					const bool bFacesForward = Cross < 0.0;
					const bool bWantForward = (End == 1) != Options.bFlipNormals;
					const FIndex3i Ordered = bFacesForward == bWantForward ? Tri : FIndex3i(Tri.A, Tri.C, Tri.B);
					const int32 TriangleID = AddTriangle(
						FIndex3i(Vertices[Ring * NumProfile + Ordered.A], Vertices[Ring * NumProfile + Ordered.B], Vertices[Ring * NumProfile + Ordered.C]),
						FIndex3i(CapUVs[Ordered.A], CapUVs[Ordered.B], CapUVs[Ordered.C]), 1 + End, Options.CapMaterialID);
					if (TriangleID >= 0)
					{
						OutResult.CapTriangles.Add(TriangleID);
					}
				}
			}
		}

		UE::Geometry::FMeshNormals::InitializeOverlayTopologyFromOpeningAngle(&OutMesh, OutMesh.Attributes()->PrimaryNormals(), Options.HardEdgeAngle);
		UE::Geometry::FMeshNormals::QuickRecomputeOverlayNormals(OutMesh);

		for (const int32 Ring : SeamRings)
		{
			for (int32 Index = 0; Index < NumProfile; ++Index)
			{
				OutResult.SeamVertices.Add(Vertices[Ring * NumProfile + Index]);
			}
		}
		return true;
	}

	bool BuildMeshSweep(const FPath& InPath, TFunctionRef<const FDynamicMesh3*(int32 Segment)> GetSegmentSource,
		const FMeshOptions& Options, FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError)
	{
		if (!PathSweepValidatePath(InPath, OutError))
		{
			return false;
		}
		FPathSweepPrepared Prepared;
		PathSweepPrepare(InPath, Options, Prepared, OutResult);
		const FPath& Path = *Prepared.Path;
		const TArray<FQuat>& Frames = Prepared.Frames;
		const TConstArrayView<FCornerMitre> Mitres = Prepared.Mitres;
		const int32 NumSegments = Path.NumSegments();

		OutMesh.Clear();
		TMap<const FDynamicMesh3*, FPathSweepSourceInfo> Infos;
		TArray<TArray<FPathSweepRingVertex>> FrontRings, BackRings;
		FrontRings.SetNum(NumSegments);
		BackRings.SetNum(NumSegments);
		bool bAttributesMatched = false;

		for (int32 Segment = 0; Segment < NumSegments; ++Segment)
		{
			const FDynamicMesh3* Source = GetSegmentSource(Segment);
			if (!Source)
			{
				OutError = FText::Format(LOCTEXT("NoSource", "no mesh was given for segment {0}"), FText::AsNumber(Segment));
				return false;
			}
			FPathSweepSourceInfo* Info = Infos.Find(Source);
			if (!Info)
			{
				FPathSweepSourceInfo NewInfo;
				if (!PathSweepAnalyseSource(*Source, Options, Segment, NewInfo, OutError))
				{
					return false;
				}
				Info = &Infos.Add(Source, MoveTemp(NewInfo));
			}
			const double Length = Info->MaxX - Info->MinX;
			const FVector2D SectionScale = PathSweepSectionScale(Options, Info->CrossMin, Info->CrossMax);

			// Interior faces go; the two open ends keep theirs as caps when Cap Ends is on.
			const bool bKeepFront = Segment == 0 && !Path.bClosed && Options.bCapEnds;
			const bool bKeepBack = Segment == NumSegments - 1 && !Path.bClosed && Options.bCapEnds;
			FDynamicMesh3 Copy(*Source);
			if (!bKeepFront)
			{
				for (const int32 TriangleID : Info->FrontFaces)
				{
					Copy.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
				}
			}
			if (!bKeepBack)
			{
				for (const int32 TriangleID : Info->BackFaces)
				{
					Copy.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
				}
			}

			auto OffsetOf = [&](const FVector& Local) { return FVector2D(Local.Y, Local.Z) * SectionScale; };
			auto SegmentT = [&](int32 VertexID, const FVector3d& Position) -> double
			{
				const FVector Local = ToForwardSpace(Position, Options.ForwardAxis);
				const uint8 Side = Info->Side.IsValidIndex(VertexID) ? Info->Side[VertexID] : 0;
				return Side == 1 ? 0.0 : Side == 2 ? 1.0 : FMath::Clamp((Local.X - Info->MinX) / Length, 0.0, 1.0);
			};
			auto PlaceVertex = [&](int32 VertexID, const FVector3d& Position) -> FVector3d
			{
				const FVector Local = ToForwardSpace(Position, Options.ForwardAxis);
				return PathSweepPlace(EvaluateSegment(Path, Frames, Segment, SegmentT(VertexID, Position), Options, Mitres), OffsetOf(Local));
			};

			if (!bAttributesMatched)
			{
				OutMesh.EnableMatchingAttributes(Copy);
				if (Copy.HasTriangleGroups())
				{
					OutMesh.EnableTriangleGroups();
				}
				bAttributesMatched = true;
			}
			UE::Geometry::FDynamicMeshEditor Editor(&OutMesh);
			UE::Geometry::FMeshIndexMappings Maps;
			Editor.AppendMesh(&Copy, Maps, PlaceVertex);
			if (OutResult.VertexPathKeys.Num() < OutMesh.MaxVertexID())
			{
				OutResult.VertexPathKeys.SetNumUninitialized(OutMesh.MaxVertexID());
			}
			for (const int32 VertexID : Copy.VertexIndicesItr())
			{
				// Read before the weld below: a welded seam keeps one vertex of each pair, whose key is the seam's either way.
				OutResult.VertexPathKeys[Maps.GetNewVertex(VertexID)] = static_cast<float>(Segment + SegmentT(VertexID, Copy.GetVertex(VertexID)));
			}

			for (const int32 VertexID : Copy.VertexIndicesItr())
			{
				const uint8 Side = Info->Side[VertexID];
				if (Side == 0)
				{
					continue;
				}
				FPathSweepRingVertex Ring;
				Ring.VertexID = Maps.GetNewVertex(VertexID);
				Ring.Offset = OffsetOf(ToForwardSpace(Copy.GetVertex(VertexID), Options.ForwardAxis));
				(Side == 1 ? FrontRings : BackRings)[Segment].Add(Ring);
			}
			if (bKeepFront)
			{
				for (const int32 TriangleID : Info->FrontFaces)
				{
					OutResult.CapTriangles.Add(Maps.GetNewTriangle(TriangleID));
				}
			}
			if (bKeepBack)
			{
				for (const int32 TriangleID : Info->BackFaces)
				{
					OutResult.CapTriangles.Add(Maps.GetNewTriangle(TriangleID));
				}
			}
		}

		// Weld each segment's back ring to the next segment's front ring.
		TArray<PCGUtilsMeshWeld::FCluster> Clusters;
		const int32 NumSeams = Path.bClosed ? NumSegments : NumSegments - 1;
		for (int32 Seam = 0; Seam < NumSeams; ++Seam)
		{
			TArray<FPathSweepSeamGroup> Groups;
			int32 BackPositions = 0, FrontPositions = 0;
			if (!PathSweepMatchSeam(BackRings[Seam], FrontRings[(Seam + 1) % NumSegments], Options.PlaneTolerance,
				Groups, BackPositions, FrontPositions))
			{
				if (OutResult.MismatchedSeams++ == 0)
				{
					OutResult.FirstMismatchSegment = Seam;
					OutResult.FirstMismatchBackCount = BackPositions;
					OutResult.FirstMismatchFrontCount = FrontPositions;
				}
			}
			for (const FPathSweepSeamGroup& Group : Groups)
			{
				if (Group.Back.IsEmpty() || Group.Front.IsEmpty())
				{
					continue;
				}
				PCGUtilsMeshWeld::FCluster& Cluster = Clusters.AddDefaulted_GetRef();
				Cluster.Vertices = Group.Back;
				Cluster.Vertices.Append(Group.Front);
				// Collapsed groups land on the side that kept its position; matched groups are coincident anyway.
				Cluster.KeepVertex = Group.Back.Num() <= Group.Front.Num() ? Group.Back[0] : Group.Front[0];
				Cluster.Position = OutMesh.GetVertex(Cluster.KeepVertex);
			}
		}
		const PCGUtilsMeshWeld::FResult WeldResult = PCGUtilsMeshWeld::MergeClusters(OutMesh, Clusters);
		OutResult.UnweldedVertices = WeldResult.UnmergedVertices;
		for (const PCGUtilsMeshWeld::FCluster& Cluster : Clusters)
		{
			if (OutMesh.IsVertex(Cluster.KeepVertex))
			{
				OutResult.SeamVertices.AddUnique(Cluster.KeepVertex);
			}
		}
		OutResult.CapTriangles.RemoveAll([&OutMesh](int32 TriangleID) { return !OutMesh.IsTriangle(TriangleID); });

		// The shape is bent, so normals are recomputed on the source's own hard-edge layout, then joined across seams.
		if (OutMesh.HasAttributes() && OutMesh.Attributes()->PrimaryNormals())
		{
			UE::Geometry::FMeshNormals::QuickRecomputeOverlayNormals(OutMesh);
			PathSweepSmoothSeamNormals(OutMesh, OutResult.SeamVertices, Options.HardEdgeAngle);
		}
		if (Options.bFlipNormals)
		{
			OutMesh.ReverseOrientation(/*bFlipNormals=*/true);
			if (OutMesh.HasAttributes() && OutMesh.Attributes()->PrimaryNormals())
			{
				UE::Geometry::FDynamicMeshNormalOverlay* Normals = OutMesh.Attributes()->PrimaryNormals();
				for (const int32 ElementID : Normals->ElementIndicesItr())
				{
					Normals->SetElement(ElementID, -Normals->GetElement(ElementID));
				}
			}
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
