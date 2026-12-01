// Copyright Max Harris

#include "Elements/PCGVoxelPackPoints.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSpatialData.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Math/RandomStream.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Serialization/CustomVersion.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelGrid.h"
#include "Voxel/PCGVoxelPointIO.h"

#define LOCTEXT_NAMESPACE "PCGVoxelPackPoints"

namespace PCGVoxelPackPointsPrivate
{
	/** This node's own save version. 1 = Grid Cells and Output Unfilled Cells exist (2026-12-01). */
	const FGuid PackPointsVersionGuid(0x73A3B575, 0xB6EA4FBA, 0x8BB926A9, 0xF71C555B);
	constexpr int32 PackPointsVersionGridCells = 1;
	FCustomVersionRegistration RegisterPackPointsVersion(PackPointsVersionGuid, PackPointsVersionGridCells, TEXT("PCGUtilsVoxelPackPoints"));

	/** The Distance settle: 1 within MinRadius, falling in a straight line to 0 at MaxRadius. */
	double DistanceSettle(double Distance, double MinRadius, double MaxRadius)
	{
		if (Distance <= MinRadius || MaxRadius <= MinRadius)
		{
			return 1.0;
		}
		return FMath::Clamp(1.0 - (Distance - MinRadius) / (MaxRadius - MinRadius), 0.0, 1.0);
	}

	struct FBoxRotation
	{
		int32 Perm[3];
		FQuat Quat;
	};

	/** The 24 rotations of a cube: local axis i goes to grid axis Perm[i], flipped or not, with determinant +1. */
	const TArray<FBoxRotation>& AllBoxRotations()
	{
		static const TArray<FBoxRotation> Rotations = []
		{
			TArray<FBoxRotation> Out;
			const int32 Perms[6][3] = { {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0} };
			const int32 Parity[6] = { 1, -1, -1, 1, 1, -1 };
			for (int32 P = 0; P < 6; ++P)
			{
				for (int32 Signs = 0; Signs < 8; ++Signs)
				{
					const int32 S[3] = { (Signs & 1) ? -1 : 1, (Signs & 2) ? -1 : 1, (Signs & 4) ? -1 : 1 };
					if (Parity[P] * S[0] * S[1] * S[2] != 1)
					{
						continue;
					}
					FVector Rows[3];
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						Rows[Axis] = FVector::ZeroVector;
						Rows[Axis][Perms[P][Axis]] = S[Axis];
					}
					const FMatrix Matrix(FPlane(Rows[0], 0.0), FPlane(Rows[1], 0.0), FPlane(Rows[2], 0.0), FPlane(0.0, 0.0, 0.0, 1.0));
					FBoxRotation& Rotation = Out.AddDefaulted_GetRef();
					Rotation.Perm[0] = Perms[P][0];
					Rotation.Perm[1] = Perms[P][1];
					Rotation.Perm[2] = Perms[P][2];
					Rotation.Quat = FQuat(Matrix).GetNormalized();
				}
			}
			return Out;
		}();
		return Rotations;
	}

	/** One In point on its way to the output. */
	struct FPiece
	{
		int32 Input = 0;
		int32 Point = 0;
		bool bPacked = false;
		FIntVector First = FIntVector::ZeroValue;
		FIntVector Span = FIntVector(1);
		int32 TargetIndex = INDEX_NONE;
		FTransform Original;
		FVector TargetLocation = FVector::ZeroVector;
		FQuat TargetRotation = FQuat::Identity;
		FVector Half = FVector(50.0);
		double PositionSettle = 1.0;
		double RotationSettle = 1.0;

		// Result.
		bool bRemoved = false;
		bool bOverlapping = false;
		double UsedSettle = 1.0;
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;

		void Pose(double Position, double Turn, FVector& OutLocation, FQuat& OutRotation) const
		{
			OutLocation = FMath::Lerp(Original.GetLocation(), TargetLocation, Position);
			OutRotation = FQuat::Slerp(Original.GetRotation(), TargetRotation, Turn).GetNormalized();
		}
	};

	/** Placed boxes, bucketed by centre for overlap queries. */
	struct FPlacedBoxes
	{
		double BucketSize = 100.0;
		double Shrink = 0.0;
		TMap<FIntVector, TArray<int32>> Buckets;
		TArray<const FPiece*> Pieces;

		FIntVector Bucket(const FVector& Location) const
		{
			return FIntVector(FMath::FloorToInt(Location.X / BucketSize), FMath::FloorToInt(Location.Y / BucketSize), FMath::FloorToInt(Location.Z / BucketSize));
		}

		bool Collides(const FVector& Location, const FQuat& Rotation, const FVector& Half) const
		{
			const FIntVector Center = Bucket(Location);
			const FVector Shrunk = (Half - FVector(Shrink)).ComponentMax(FVector(0.0));
			for (int32 Z = -1; Z <= 1; ++Z)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 X = -1; X <= 1; ++X)
					{
						const TArray<int32>* InBucket = Buckets.Find(Center + FIntVector(X, Y, Z));
						if (!InBucket)
						{
							continue;
						}
						for (const int32 Placed : *InBucket)
						{
							const FPiece& Other = *Pieces[Placed];
							if (PCGVoxelPackPoints::BoxesOverlap(Location, Rotation, Shrunk, Other.Location, Other.Rotation,
								(Other.Half - FVector(Shrink)).ComponentMax(FVector(0.0))))
							{
								return true;
							}
						}
					}
				}
			}
			return false;
		}

		void Add(const FPiece& Piece)
		{
			Buckets.FindOrAdd(Bucket(Piece.Location)).Add(Pieces.Add(&Piece));
		}
	};

	bool ReadSettle(FPCGContext* Context, const UPCGBasePointData* Points, const FPCGVoxelSettleAmount& Amount, int32 NodeSeed, int32 Salt,
		TArray<double>& OutValues, const FText& Title, int32 InputIndex, const FText& SettingName)
	{
		const int32 Num = Points->GetNumPoints();
		switch (Amount.Source)
		{
		case EPCGVoxelSettleSource::Constant:
			OutValues.Init(FMath::Clamp(Amount.Value, 0.0, 1.0), Num);
			return true;
		case EPCGVoxelSettleSource::Distance:
			// Filled in once each point knows its cell.
			OutValues.Init(0.0, Num);
			return true;
		case EPCGVoxelSettleSource::Random:
		{
			if (Amount.Min > Amount.Max)
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
					LOCTEXT("RandomRange", "{0}: Min is {1} and Max is {2}; Min must not be above Max."),
					SettingName, FText::AsNumber(Amount.Min), FText::AsNumber(Amount.Max))), Context);
				return false;
			}
			const TConstPCGValueRange<int32> Seeds = Points->GetConstSeedValueRange();
			OutValues.SetNumUninitialized(Num);
			for (int32 Point = 0; Point < Num; ++Point)
			{
				FRandomStream Stream(PCGHelpers::ComputeSeed(Seeds[Point], NodeSeed, Salt));
				OutValues[Point] = FMath::Clamp(Amount.Min + (Amount.Max - Amount.Min) * Stream.FRand(), 0.0, 1.0);
			}
			return true;
		}
		default:
		{
			if (!PCGVoxelPointIO::ReadPointValues<double>(Context, Points, Amount.Attribute, OutValues, Title, InputIndex,
				SettingName, LOCTEXT("SettleType", "a number from 0 to 1")))
			{
				return false;
			}
			for (int32 Point = 0; Point < OutValues.Num(); ++Point)
			{
				if (OutValues[Point] < 0.0 || OutValues[Point] > 1.0)
				{
					PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, InputIndex, FText::Format(
						LOCTEXT("SettleRange", "point {0}: {1} is {2}; a settle amount must be from 0 to 1 (it is not clamped)."),
						FText::AsNumber(Point), SettingName, FText::AsNumber(OutValues[Point]))), Context);
					return false;
				}
			}
			return true;
		}
		}
	}

	/**
	 * The free box of Span cells nearest to WorldLocation (by centre) within MaxRadius, moving only along the axes in
	 * AxisOn (a locked axis keeps the point's own layer). Targets: free = every cell is a Grid cell nobody claimed.
	 * Solid: free = no cell is a Grid cell or claimed, and a face of the box across an allowed axis touches one that is.
	 * OutDistance is the distance from WorldLocation to the box centre, in world units.
	 */
	bool FindFreeBox(const FPCGVoxelGrid& Grid, const TSet<FIntVector>& Claimed, const FVector& WorldLocation, const FIntVector& Span,
		double MaxRadius, bool bSolid, const bool (&AxisOn)[3], FIntVector& OutFirst, double& OutDistance)
	{
		const FVector Exact = Grid.GridToWorld.InverseTransformPositionNoScale(WorldLocation) / Grid.VoxelSize
			- (FVector(Span) - FVector(1.0)) * 0.5;
		const FIntVector Center(FMath::RoundToInt(Exact.X), FMath::RoundToInt(Exact.Y), FMath::RoundToInt(Exact.Z));
		// Targets can only use boxes inside the grid's bounds. Solid boxes sit outside the body, so only the radius limits them.
		const FIntVector Lo = Grid.MinCell;
		const FIntVector Hi = Grid.MaxCell - Span + FIntVector(1);
		if (!bSolid && (Hi.X < Lo.X || Hi.Y < Lo.Y || Hi.Z < Lo.Z))
		{
			return false;
		}

		auto Filled = [&](const FIntVector& Cell)
		{
			return Grid.IsOccupied(Cell) || Claimed.Contains(Cell);
		};
		auto IsFree = [&](const FIntVector& First)
		{
			for (int32 Z = 0; Z < Span.Z; ++Z)
			{
				for (int32 Y = 0; Y < Span.Y; ++Y)
				{
					for (int32 X = 0; X < Span.X; ++X)
					{
						const FIntVector Cell = First + FIntVector(X, Y, Z);
						const bool bUsable = bSolid ? !Filled(Cell) : (Grid.IsOccupied(Cell) && !Claimed.Contains(Cell));
						if (!bUsable)
						{
							return false;
						}
					}
				}
			}
			if (!bSolid)
			{
				return true;
			}
			// Solid: the box must lie against the body (or a packed point) across an allowed axis.
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (!AxisOn[Axis])
				{
					continue;
				}
				const int32 U = (Axis + 1) % 3;
				const int32 V = (Axis + 2) % 3;
				for (int32 B = 0; B < Span[V]; ++B)
				{
					for (int32 A = 0; A < Span[U]; ++A)
					{
						FIntVector Before = First;
						Before[U] += A;
						Before[V] += B;
						FIntVector After = Before;
						Before[Axis] -= 1;
						After[Axis] += Span[Axis];
						if (Filled(Before) || Filled(After))
						{
							return true;
						}
					}
				}
			}
			return false;
		};

		const double MinVoxel = Grid.VoxelSize.GetMin();
		const bool bAnyAxis = AxisOn[0] || AxisOn[1] || AxisOn[2];
		const int32 MaxShell = bAnyAxis ? FMath::CeilToInt(MaxRadius / MinVoxel) + 1 : 0;
		bool bFound = false;
		double Best = MaxRadius;
		auto Consider = [&](const FIntVector& First)
		{
			if (!bSolid && (First.X < Lo.X || First.Y < Lo.Y || First.Z < Lo.Z || First.X > Hi.X || First.Y > Hi.Y || First.Z > Hi.Z))
			{
				return;
			}
			const double Distance = ((FVector(First) - Exact) * Grid.VoxelSize).Size();
			if (Distance > MaxRadius)
			{
				return;
			}
			const bool bBetter = !bFound || Distance < Best || (Distance == Best && FPCGVoxelGrid::CellLess(First, OutFirst));
			if (bBetter && IsFree(First))
			{
				bFound = true;
				Best = Distance;
				OutFirst = First;
			}
		};

		for (int32 Shell = 0; Shell <= MaxShell; ++Shell)
		{
			// Every box in this shell is at least (Shell - 0.5) cells away; stop once none can beat the best.
			if (Shell > 0 && (Shell - 0.5) * MinVoxel > Best)
			{
				break;
			}
			// The shell's surface, over the allowed axes only (a locked axis stays at offset 0).
			const int32 RX = AxisOn[0] ? Shell : 0;
			const int32 RY = AxisOn[1] ? Shell : 0;
			const int32 RZ = AxisOn[2] ? Shell : 0;
			for (int32 DZ = -RZ; DZ <= RZ; ++DZ)
			{
				for (int32 DY = -RY; DY <= RY; ++DY)
				{
					const bool bOnFace = FMath::Abs(DZ) == Shell || FMath::Abs(DY) == Shell;
					if (bOnFace)
					{
						for (int32 DX = -RX; DX <= RX; ++DX)
						{
							Consider(Center + FIntVector(DX, DY, DZ));
						}
					}
					else if (RX > 0)
					{
						Consider(Center + FIntVector(-Shell, DY, DZ));
						Consider(Center + FIntVector(Shell, DY, DZ));
					}
				}
			}
		}
		OutDistance = Best;
		return bFound;
	}
}

namespace PCGVoxelPackPoints
{
	bool BoxesOverlap(const FVector& CenterA, const FQuat& RotationA, const FVector& HalfA,
		const FVector& CenterB, const FQuat& RotationB, const FVector& HalfB)
	{
		// Separating axis test for two oriented boxes (Ericson, Real-Time Collision Detection 4.4.1).
		const FVector A[3] = { RotationA.GetAxisX(), RotationA.GetAxisY(), RotationA.GetAxisZ() };
		const FVector B[3] = { RotationB.GetAxisX(), RotationB.GetAxisY(), RotationB.GetAxisZ() };
		double R[3][3];
		double AbsR[3][3];
		for (int32 I = 0; I < 3; ++I)
		{
			for (int32 J = 0; J < 3; ++J)
			{
				R[I][J] = A[I] | B[J];
				AbsR[I][J] = FMath::Abs(R[I][J]) + 1e-9;
			}
		}
		const FVector D = CenterB - CenterA;
		const double T[3] = { D | A[0], D | A[1], D | A[2] };
		const double a0 = HalfA.X, a1 = HalfA.Y, a2 = HalfA.Z;
		const double b0 = HalfB.X, b1 = HalfB.Y, b2 = HalfB.Z;

		for (int32 I = 0; I < 3; ++I)
		{
			if (FMath::Abs(T[I]) >= HalfA[I] + (b0 * AbsR[I][0] + b1 * AbsR[I][1] + b2 * AbsR[I][2])) return false;
		}
		for (int32 J = 0; J < 3; ++J)
		{
			if (FMath::Abs(T[0] * R[0][J] + T[1] * R[1][J] + T[2] * R[2][J]) >= (a0 * AbsR[0][J] + a1 * AbsR[1][J] + a2 * AbsR[2][J]) + HalfB[J]) return false;
		}
		if (FMath::Abs(T[2] * R[1][0] - T[1] * R[2][0]) >= a1 * AbsR[2][0] + a2 * AbsR[1][0] + b1 * AbsR[0][2] + b2 * AbsR[0][1]) return false;
		if (FMath::Abs(T[2] * R[1][1] - T[1] * R[2][1]) >= a1 * AbsR[2][1] + a2 * AbsR[1][1] + b0 * AbsR[0][2] + b2 * AbsR[0][0]) return false;
		if (FMath::Abs(T[2] * R[1][2] - T[1] * R[2][2]) >= a1 * AbsR[2][2] + a2 * AbsR[1][2] + b0 * AbsR[0][1] + b1 * AbsR[0][0]) return false;
		if (FMath::Abs(T[0] * R[2][0] - T[2] * R[0][0]) >= a0 * AbsR[2][0] + a2 * AbsR[0][0] + b1 * AbsR[1][2] + b2 * AbsR[1][1]) return false;
		if (FMath::Abs(T[0] * R[2][1] - T[2] * R[0][1]) >= a0 * AbsR[2][1] + a2 * AbsR[0][1] + b0 * AbsR[1][2] + b2 * AbsR[1][0]) return false;
		if (FMath::Abs(T[0] * R[2][2] - T[2] * R[0][2]) >= a0 * AbsR[2][2] + a2 * AbsR[0][2] + b0 * AbsR[1][1] + b1 * AbsR[1][0]) return false;
		if (FMath::Abs(T[1] * R[0][0] - T[0] * R[1][0]) >= a0 * AbsR[1][0] + a1 * AbsR[0][0] + b1 * AbsR[2][2] + b2 * AbsR[2][1]) return false;
		if (FMath::Abs(T[1] * R[0][1] - T[0] * R[1][1]) >= a0 * AbsR[1][1] + a1 * AbsR[0][1] + b0 * AbsR[2][2] + b2 * AbsR[2][0]) return false;
		if (FMath::Abs(T[1] * R[0][2] - T[0] * R[1][2]) >= a0 * AbsR[1][2] + a1 * AbsR[0][2] + b0 * AbsR[2][1] + b1 * AbsR[2][0]) return false;
		return true;
	}

	FQuat ClosestBoxRotation(const FQuat& Rotation, const FVector& Half)
	{
		const double Tolerance = 1e-6 * FMath::Max(1.0, Half.GetMax());
		FQuat Best = FQuat::Identity;
		double BestScore = -1.0;
		for (const PCGVoxelPackPointsPrivate::FBoxRotation& Candidate : PCGVoxelPackPointsPrivate::AllBoxRotations())
		{
			bool bKeepsShape = true;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				bKeepsShape &= FMath::Abs(Half[Axis] - Half[Candidate.Perm[Axis]]) <= Tolerance;
			}
			if (!bKeepsShape)
			{
				continue;
			}
			const double Score = FMath::Abs(Rotation | Candidate.Quat);
			if (Score > BestScore)
			{
				BestScore = Score;
				Best = Candidate.Quat;
			}
		}
		return Best;
	}
}

UPCGVoxelPackPointsSettings::UPCGVoxelPackPointsSettings()
{
	PositionSettle.Attribute.SetAttributeName(TEXT("Settle"));
	RotationSettle.Attribute.SetAttributeName(TEXT("Settle"));
}

void UPCGVoxelPackPointsSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(PCGVoxelPackPointsPrivate::PackPointsVersionGuid);
	Super::Serialize(Ar);
}

void UPCGVoxelPackPointsSettings::PostLoad()
{
	Super::PostLoad();
	// Max Radius was a plain double; the saved number loads into MaxRadius.Constant by itself (SerializeFromMismatchedTag).
	if (GetLinkerCustomVersion(PCGVoxelPackPointsPrivate::PackPointsVersionGuid) < PCGVoxelPackPointsPrivate::PackPointsVersionGridCells)
	{
		MigrateFromBeforeGridCells();
	}
}

void UPCGVoxelPackPointsSettings::MigrateFromBeforeGridCells()
{
	GridCells = EPCGVoxelPackGridCells::Targets;
	// Keep the pin until the node's pins can be looked at; a node that is never asked keeps its old output.
	bOutputUnfilledCells = true;
	bCheckUnfilledPinOnLoad = true;
}

#if WITH_EDITOR
void UPCGVoxelPackPointsSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (!bCheckUnfilledPinOnLoad)
	{
		return;
	}
	bCheckUnfilledPinOnLoad = false;
	// An older node always had the Unfilled Cells pin: keep it only where something was plugged into it.
	bool bConnected = false;
	for (const UPCGPin* Pin : OutputPins)
	{
		if (Pin && Pin->Properties.Label == PCGVoxelPackPoints::UnfilledLabel)
		{
			bConnected = Pin->EdgeCount() > 0;
		}
	}
	bOutputUnfilledCells = bConnected;
}

EPCGChangeType UPCGVoxelPackPointsSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType Change = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGVoxelPackPointsSettings, bOutputUnfilledCells))
	{
		Change |= EPCGChangeType::Structural;
	}
	return Change;
}

FText UPCGVoxelPackPointsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Voxel | Pack Points");
}

FText UPCGVoxelPackPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Packs loose points into free cells of a voxel grid, as if each were a voxel that fell out of it. Grid Cells = Solid "
		"(default) packs them into the empty cells against the Grid body; Targets fills the Grid's own cells. In input order, each "
		"point takes the nearest free cell within Max Radius, moving only along the allowed Axes. Position and rotation settle "
		"amounts (constant, random, attribute or distance) leave points part way, and Prevent Overlaps keeps the cell-sized output "
		"boxes from intersecting. Out matches In point for point; Output Unfilled Cells adds a pin with the Grid cells nothing claimed.");
}
#endif

TArray<FPCGPinProperties> UPCGVoxelPackPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("InTooltip", "Loose points to pack, any number of data sets and points. Handled in order; sort upstream to change priority."))
		.SetRequiredPin();
	Pins.Emplace_GetRef(PCGVoxelPackPoints::GridLabel, EPCGDataType::Point, false, false,
		LOCTEXT("GridTooltip", "Exactly one voxel set: its cells are the targets to fill."))
		.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGVoxelPackPointsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("OutTooltip", "The In points, moved, with their metadata. Removed points (unpacked or unresolved) are left out."));
	if (bOutputUnfilledCells)
	{
		Pins.Emplace(PCGVoxelPackPoints::UnfilledLabel, EPCGDataType::Point, false, false,
			LOCTEXT("UnfilledTooltip", "The Grid cells nothing claimed, as a voxel set (Grid Cells = Targets; in Solid, the whole Grid)."));
	}
	return Pins;
}

FPCGElementPtr UPCGVoxelPackPointsSettings::CreateElement() const
{
	return MakeShared<FPCGVoxelPackPointsElement>();
}

bool FPCGVoxelPackPointsElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGVoxelPackPointsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGVoxelPackPointsElement::ExecuteInternal);
	check(Context);

	const UPCGVoxelPackPointsSettings* Settings = Context->GetInputSettings<UPCGVoxelPackPointsSettings>();
	check(Settings);
	const FText Title = LOCTEXT("ErrorTitle", "Voxel | Pack Points");

	if (Settings->MaxRadius.IsConstant() && !(Settings->MaxRadius.Constant > 0.0))
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("Radius", "Max Radius is {0}; it must be greater than 0."), FText::AsNumber(Settings->MaxRadius.Constant))), Context);
		return true;
	}
	const bool bUsesDistance = Settings->PositionSettle.Source == EPCGVoxelSettleSource::Distance
		|| Settings->RotationSettle.Source == EPCGVoxelSettleSource::Distance;
	if (bUsesDistance && Settings->MaxRadius.IsConstant() && Settings->MinRadius.IsConstant()
		&& Settings->MinRadius.Constant > Settings->MaxRadius.Constant)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("MinAboveMax", "Min Radius is {0} and Max Radius is {1}; Min Radius must not be above Max Radius."),
			FText::AsNumber(Settings->MinRadius.Constant), FText::AsNumber(Settings->MaxRadius.Constant))), Context);
		return true;
	}
	const bool bSolid = Settings->GridCells == EPCGVoxelPackGridCells::Solid;
	const bool AxisOn[3] = {
		(Settings->Axes & static_cast<int32>(EPCGVoxelAxes::X)) != 0,
		(Settings->Axes & static_cast<int32>(EPCGVoxelAxes::Y)) != 0,
		(Settings->Axes & static_cast<int32>(EPCGVoxelAxes::Z)) != 0 };

	const TArray<FPCGTaggedData> GridInputs = Context->InputData.GetInputsByPin(PCGVoxelPackPoints::GridLabel);
	if (GridInputs.Num() != 1)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("GridCount", "the Grid pin has {0} inputs; it needs exactly one voxel set."), FText::AsNumber(GridInputs.Num()))), Context);
		return true;
	}
	const UPCGBasePointData* GridPoints = Cast<const UPCGBasePointData>(GridInputs[0].Data);
	FPCGVoxelGrid Grid;
	if (!FPCGVoxelGrid::Build(Context, GridPoints, Settings->Grid, FText::Format(LOCTEXT("GridTitle", "{0} (Grid)"), Title), 0, Grid))
	{
		return true;
	}

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	const int32 NodeSeed = Context->GetSeed();
	const FQuat GridRotation = Grid.GridToWorld.GetRotation();

	// ---- 1. Assignment, in input order.
	TArray<TArray<FPiece>> PiecesByInput;
	PiecesByInput.SetNum(Inputs.Num());
	TArray<bool> InputValid;
	InputValid.Init(false, Inputs.Num());
	TSet<FIntVector> Claimed;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Inputs[Index].Data);
		if (!Points)
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, LOCTEXT("NotPoints", "the input is not point data.")), Context);
			continue;
		}
		TArray<double> PositionSettle, RotationSettle;
		if (!ReadSettle(Context, Points, Settings->PositionSettle, NodeSeed, 1, PositionSettle, Title, Index, LOCTEXT("PositionSettle", "Position Settle"))
			|| !ReadSettle(Context, Points, Settings->RotationSettle, NodeSeed, 2, RotationSettle, Title, Index, LOCTEXT("RotationSettle", "Rotation Settle")))
		{
			continue;
		}
		TPCGUtilsPointValues<double> MaxRadii, MinRadii;
		FText ReadError;
		if (!Settings->MaxRadius.TryRead(Points, MaxRadii, ReadError, LOCTEXT("MaxRadiusLabel", "Max Radius")))
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, ReadError), Context);
			continue;
		}
		if (bUsesDistance && !Settings->MinRadius.TryRead(Points, MinRadii, ReadError, LOCTEXT("MinRadiusLabel", "Min Radius")))
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, ReadError), Context);
			continue;
		}

		TArray<FVector> Spans;
		if (Settings->InChunks == EPCGVoxelInChunks::WholePiece && PCGVoxelPointIO::HasPointAttribute(Points, Settings->Grid.SpanAttribute))
		{
			FPCGAttributePropertyInputSelector Selector;
			Selector.SetAttributeName(Settings->Grid.SpanAttribute);
			if (!PCGVoxelPointIO::ReadPointValues<FVector>(Context, Points, Selector, Spans, Title, Index,
				LOCTEXT("SpanLabel", "Span Attribute"), LOCTEXT("SpanType", "a Vector of whole numbers")))
			{
				continue;
			}
		}

		const TConstPCGValueRange<FTransform> Transforms = Points->GetConstTransformValueRange();
		TArray<FPiece>& Pieces = PiecesByInput[Index];
		Pieces.SetNum(Points->GetNumPoints());
		bool bFailed = false;
		for (int32 Point = 0; Point < Pieces.Num() && !bFailed; ++Point)
		{
			FPiece& Piece = Pieces[Point];
			Piece.Input = Index;
			Piece.Point = Point;
			Piece.Original = Transforms[Point];
			Piece.PositionSettle = PositionSettle[Point];
			Piece.RotationSettle = RotationSettle[Point];
			if (!Spans.IsEmpty())
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					if (!PCGVoxel::ToSpan(Spans[Point][Axis], Piece.Span[Axis]))
					{
						PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
							LOCTEXT("SpanValue", "point {0}: '{1}' is {2}; a span must be whole numbers of cells, each at least 1."),
							FText::AsNumber(Point), FText::FromName(Settings->Grid.SpanAttribute), FText::FromString(Spans[Point].ToString()))), Context);
						bFailed = true;
						break;
					}
				}
			}
			Piece.Half = Grid.BoxHalfSize(Piece.Span);

			const double MaxRadius = MaxRadii.Get(Point);
			if (!(MaxRadius > 0.0))
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
					LOCTEXT("PointRadius", "point {0}: Max Radius is {1}; it must be greater than 0."),
					FText::AsNumber(Point), FText::AsNumber(MaxRadius))), Context);
				bFailed = true;
				break;
			}
			const double MinRadius = bUsesDistance ? MinRadii.Get(Point) : 0.0;
			if (MinRadius > MaxRadius)
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
					LOCTEXT("PointMinAboveMax", "point {0}: Min Radius is {1} and Max Radius is {2}; Min Radius must not be above Max Radius."),
					FText::AsNumber(Point), FText::AsNumber(MinRadius), FText::AsNumber(MaxRadius))), Context);
				bFailed = true;
				break;
			}

			double Distance = 0.0;
			if (FindFreeBox(Grid, Claimed, Piece.Original.GetLocation(), Piece.Span, MaxRadius, bSolid, AxisOn, Piece.First, Distance))
			{
				Piece.bPacked = true;
				if (Settings->PositionSettle.Source == EPCGVoxelSettleSource::Distance)
				{
					Piece.PositionSettle = DistanceSettle(Distance, MinRadius, MaxRadius);
				}
				if (Settings->RotationSettle.Source == EPCGVoxelSettleSource::Distance)
				{
					Piece.RotationSettle = DistanceSettle(Distance, MinRadius, MaxRadius);
				}
				Piece.TargetIndex = Grid.FindPoint(Piece.First);
				for (int32 Z = 0; Z < Piece.Span.Z; ++Z)
				{
					for (int32 Y = 0; Y < Piece.Span.Y; ++Y)
					{
						for (int32 X = 0; X < Piece.Span.X; ++X)
						{
							Claimed.Add(Piece.First + FIntVector(X, Y, Z));
						}
					}
				}
				Piece.TargetLocation = Grid.GridToWorld.TransformPositionNoScale(Grid.BoxCenterGrid(Piece.First, Piece.Span));
				const FQuat InGrid = GridRotation.Inverse() * Piece.Original.GetRotation();
				Piece.TargetRotation = (GridRotation * PCGVoxelPackPoints::ClosestBoxRotation(InGrid, Piece.Half)).GetNormalized();
			}
			else
			{
				Piece.TargetLocation = Piece.Original.GetLocation();
				Piece.TargetRotation = Piece.Original.GetRotation();
				Piece.PositionSettle = 0.0;
				Piece.RotationSettle = 0.0;
				Piece.bRemoved = Settings->UnpackedPoints == EPCGVoxelUnpackedPoints::Remove;
			}
			Piece.UsedSettle = Piece.PositionSettle;
			Piece.Pose(Piece.PositionSettle, Piece.RotationSettle, Piece.Location, Piece.Rotation);
		}
		if (bFailed)
		{
			// Release what this input claimed, so a failed input leaves the grid as it found it.
			for (const FPiece& Piece : Pieces)
			{
				if (Piece.bPacked)
				{
					for (int32 Z = 0; Z < Piece.Span.Z; ++Z)
						for (int32 Y = 0; Y < Piece.Span.Y; ++Y)
							for (int32 X = 0; X < Piece.Span.X; ++X)
								Claimed.Remove(Piece.First + FIntVector(X, Y, Z));
				}
			}
			Pieces.Reset();
			continue;
		}
		InputValid[Index] = true;
	}

	// ---- 2. Overlaps: fully settled boxes first, then boxes that cannot move, then part-way boxes, most settled first.
	if (Settings->bPreventOverlaps)
	{
		TArray<FPiece*> Settled, Fixed, Partial;
		double BucketSize = 1.0;
		for (TArray<FPiece>& Pieces : PiecesByInput)
		{
			for (FPiece& Piece : Pieces)
			{
				if (Piece.bRemoved)
				{
					continue;
				}
				BucketSize = FMath::Max(BucketSize, 2.0 * Piece.Half.Size());
				if (!Piece.bPacked)
				{
					Fixed.Add(&Piece);
				}
				else if (Piece.PositionSettle >= 1.0 && Piece.RotationSettle >= 1.0)
				{
					Settled.Add(&Piece);
				}
				else
				{
					Partial.Add(&Piece);
				}
			}
		}
		Partial.StableSort([](const FPiece& A, const FPiece& B) { return A.PositionSettle > B.PositionSettle; });

		// Solid: the Grid's cells (and chunks) are boxes too. Fully settled boxes sit in empty cells and cannot touch them,
		// so they are only needed when some box is left part way or unpacked.
		TArray<FPiece> BodyBoxes;
		if (bSolid && (!Partial.IsEmpty() || !Fixed.IsEmpty()))
		{
			BodyBoxes.Reserve(Grid.NumPoints());
			for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
			{
				if (!Grid.PointUsed[Point])
				{
					continue;
				}
				FPiece& Box = BodyBoxes.AddDefaulted_GetRef();
				Box.Half = Grid.BoxHalfSize(Grid.PointSpan[Point]);
				Box.Location = Grid.GridToWorld.TransformPositionNoScale(Grid.BoxCenterGrid(Grid.PointFirst[Point], Grid.PointSpan[Point]));
				Box.Rotation = GridRotation;
				BucketSize = FMath::Max(BucketSize, 2.0 * Box.Half.Size());
			}
		}

		FPlacedBoxes Placed;
		Placed.BucketSize = BucketSize;
		Placed.Shrink = 1e-3 * Grid.VoxelSize.GetMin();
		for (const FPiece& Box : BodyBoxes)
		{
			Placed.Add(Box);
		}
		for (FPiece* Piece : Settled)
		{
			Placed.Add(*Piece);
		}

		auto Unresolved = [&](FPiece& Piece, const FVector& Location, const FQuat& Rotation, double Settle)
		{
			switch (Settings->UnresolvedOverlap)
			{
			case EPCGVoxelUnresolvedOverlap::Keep:
				Piece.Location = Location;
				Piece.Rotation = Rotation;
				Piece.UsedSettle = Settle;
				Piece.bOverlapping = true;
				Placed.Add(Piece);
				break;
			case EPCGVoxelUnresolvedOverlap::Return:
				if (Piece.bPacked && !Placed.Collides(Piece.Original.GetLocation(), Piece.Original.GetRotation(), Piece.Half))
				{
					Piece.Location = Piece.Original.GetLocation();
					Piece.Rotation = Piece.Original.GetRotation();
					Piece.UsedSettle = 0.0;
					Placed.Add(Piece);
				}
				else
				{
					Piece.bRemoved = true;
				}
				break;
			default:
				Piece.bRemoved = true;
				break;
			}
		};

		for (FPiece* Piece : Fixed)
		{
			if (Placed.Collides(Piece->Location, Piece->Rotation, Piece->Half))
			{
				Unresolved(*Piece, Piece->Location, Piece->Rotation, 0.0);
			}
			else
			{
				Placed.Add(*Piece);
			}
		}

		constexpr int32 Steps = 8;
		for (FPiece* Piece : Partial)
		{
			bool bPlaced = false;
			for (int32 Step = 0; Step <= Steps && !bPlaced; ++Step)
			{
				const double Alpha = static_cast<double>(Step) / Steps;
				const double Position = FMath::Lerp(Piece->PositionSettle, 1.0, Alpha);
				const double Turn = FMath::Lerp(Piece->RotationSettle, 1.0, Alpha);
				FVector Location;
				FQuat Rotation;
				Piece->Pose(Position, Turn, Location, Rotation);
				if (!Placed.Collides(Location, Rotation, Piece->Half))
				{
					Piece->Location = Location;
					Piece->Rotation = Rotation;
					Piece->UsedSettle = Position;
					Placed.Add(*Piece);
					bPlaced = true;
				}
			}
			if (!bPlaced)
			{
				Unresolved(*Piece, Piece->Location, Piece->Rotation, Piece->PositionSettle);
			}
		}
	}

	// ---- 3. Out: the In points, moved.
	const bool bWriteOverlapping = Settings->bPreventOverlaps && Settings->UnresolvedOverlap == EPCGVoxelUnresolvedOverlap::Keep;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (!InputValid[Index])
		{
			continue;
		}
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Inputs[Index].Data);
		const TArray<FPiece>& Pieces = PiecesByInput[Index];
		TArray<int32> Read, Write;
		for (const FPiece& Piece : Pieces)
		{
			if (!Piece.bRemoved)
			{
				Write.Add(Read.Num());
				Read.Add(Piece.Point);
			}
		}

		UPCGBasePointData* Out = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		Out->InitializeFromDataWithParams(FPCGInitializeFromDataParams(Points));
		Out->SetNumPoints(Read.Num(), /*bInitializeValues=*/false);
		Out->AllocateProperties(Points->GetAllocatedProperties() | EPCGPointNativeProperties::Transform
			| EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::MetadataEntry);
		Points->CopyPointsTo(Out, Read, Write);

		TPCGValueRange<FTransform> Transforms = Out->GetTransformValueRange();
		TPCGValueRange<FVector> Mins = Out->GetBoundsMinValueRange();
		TPCGValueRange<FVector> Maxs = Out->GetBoundsMaxValueRange();
		TArray<bool> Packed, Overlapping;
		TArray<int32> Targets;
		TArray<float> Settles;
		for (int32 Out_ = 0; Out_ < Read.Num(); ++Out_)
		{
			const FPiece& Piece = Pieces[Read[Out_]];
			FTransform& Transform = Transforms[Out_];
			Transform.SetLocation(Piece.Location);
			Transform.SetRotation(Piece.Rotation);
			if (Settings->bSetBounds)
			{
				Transform.SetScale3D(FVector::OneVector);
				Mins[Out_] = -Piece.Half;
				Maxs[Out_] = Piece.Half;
			}
			Packed.Add(Piece.bPacked);
			Targets.Add(Piece.TargetIndex);
			Settles.Add(static_cast<float>(Piece.bPacked ? Piece.UsedSettle : 0.0));
			Overlapping.Add(Piece.bOverlapping);
		}

		PCGVoxelPointIO::MakeEntriesUnique(Out);
		PCGVoxelPointIO::WritePointAttribute<bool>(Out, Settings->PackedAttribute, false, Packed);
		PCGVoxelPointIO::WritePointAttribute<int32>(Out, Settings->TargetIndexAttribute, INDEX_NONE, Targets);
		PCGVoxelPointIO::WritePointAttribute<float>(Out, Settings->SettleAttribute, 0.0f, Settles);
		if (bWriteOverlapping)
		{
			PCGVoxelPointIO::WritePointAttribute<bool>(Out, Settings->OverlappingAttribute, false, Overlapping);
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Inputs[Index]);
		Output.Data = Out;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	// ---- 4. Unfilled Cells (only when its pin is shown).
	if (!Settings->bOutputUnfilledCells)
	{
		return true;
	}
	TArray<FPCGVoxelCellOut> Unfilled;
	const bool bKeepChunks = Settings->UnfilledChunks == EPCGVoxelChunkOutput::Keep && Grid.bChunked;
	for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
	{
		if (!Grid.PointUsed[Point])
		{
			continue;
		}
		const FIntVector First = Grid.PointFirst[Point];
		const FIntVector Span = Grid.PointSpan[Point];
		TArray<FIntVector, TInlineAllocator<8>> Free;
		for (int32 Z = 0; Z < Span.Z; ++Z)
		{
			for (int32 Y = 0; Y < Span.Y; ++Y)
			{
				for (int32 X = 0; X < Span.X; ++X)
				{
					const FIntVector Cell = First + FIntVector(X, Y, Z);
					if (!Claimed.Contains(Cell))
					{
						Free.Add(Cell);
					}
				}
			}
		}
		if (bKeepChunks && Free.Num() == Span.X * Span.Y * Span.Z)
		{
			Unfilled.Add({ Point, First, Span });
			continue;
		}
		for (const FIntVector& Cell : Free)
		{
			Unfilled.Add({ Point, Cell, FIntVector(1) });
		}
	}
	FPCGTaggedData& UnfilledOutput = Context->OutputData.TaggedData.Emplace_GetRef(GridInputs[0]);
	UPCGBasePointData* UnfilledData = PCGVoxelPointIO::WriteCells(Context, GridPoints, Grid, Unfilled, Settings->Grid.SpanAttribute, bKeepChunks);
	// Surrounded by the whole grid, packed or not: packing fills slots, it does not change the grid.
	PCGVoxelPointIO::RefreshSurrounded(GridPoints, UnfilledData, Settings->Grid.SurroundedAttribute, Unfilled, [&Grid](const FIntVector& Cell) { return Grid.IsOccupied(Cell); });
	UnfilledOutput.Data = UnfilledData;
	UnfilledOutput.Pin = PCGVoxelPackPoints::UnfilledLabel;
	return true;
}

#undef LOCTEXT_NAMESPACE
