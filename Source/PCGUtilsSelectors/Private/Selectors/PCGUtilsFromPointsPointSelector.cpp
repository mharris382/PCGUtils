// Copyright Max Harris

#include "Selectors/PCGUtilsFromPointsPointSelector.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Points/PCGUtilsElementReferences.h"
#include "Points/PCGUtilsPointGrid.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsFromPointsPointSelector"

namespace PCGUtilsFromPointsPrivate
{
	const FText& Node()
	{
		static const FText Text = LOCTEXT("Node", "Selector | From Points");
		return Text;
	}

	using FPointGrid = FPCGUtilsPointGrid;

	enum class EReadResult : uint8 { Absent, Ok, WrongType };

	/** Reads an integer point attribute (Integer32 or Integer64), one value per point. */
	EReadResult ReadIDs(const UPCGBasePointData& Data, FName Attribute, TArray<int32>& OutIDs, FText& OutTypeName)
	{
		if (Attribute.IsNone())
		{
			return EReadResult::Absent;
		}
		const UPCGMetadata* Metadata = Data.ConstMetadata();
		const FPCGMetadataDomain* Elements = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
		const FPCGMetadataAttributeBase* Base = Elements ? Elements->GetConstAttribute(Attribute) : nullptr;
		if (!Base)
		{
			return EReadResult::Absent;
		}
		const TConstPCGValueRange<int64> Entries = Data.GetConstMetadataEntryValueRange();
		OutIDs.SetNumUninitialized(Entries.Num());
		if (Base->GetTypeId() == static_cast<int16>(EPCGMetadataTypes::Integer32))
		{
			const FPCGMetadataAttribute<int32>* Typed = static_cast<const FPCGMetadataAttribute<int32>*>(Base);
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				OutIDs[Index] = Typed->GetValueFromItemKey(Entries[Index]);
			}
			return EReadResult::Ok;
		}
		if (Base->GetTypeId() == static_cast<int16>(EPCGMetadataTypes::Integer64))
		{
			const FPCGMetadataAttribute<int64>* Typed = static_cast<const FPCGMetadataAttribute<int64>*>(Base);
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				const int64 Value = Typed->GetValueFromItemKey(Entries[Index]);
				OutIDs[Index] = (Value >= 0 && Value <= MAX_int32) ? static_cast<int32>(Value) : INDEX_NONE;
			}
			return EReadResult::Ok;
		}
		OutTypeName = StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(Base->GetTypeId());
		return EReadResult::WrongType;
	}

	bool Passes(EPCGUtilsElementPointMatch Rule, double Fraction, int32 NumSelected, int32 Total)
	{
		if (NumSelected <= 0 || Total <= 0)
		{
			return false;
		}
		switch (Rule)
		{
		case EPCGUtilsElementPointMatch::All: return NumSelected == Total;
		case EPCGUtilsElementPointMatch::AtLeastFraction: return static_cast<double>(NumSelected) >= Fraction * static_cast<double>(Total);
		default: return true;
		}
	}

	const TCHAR* KindName(EPCGUtilsElementKind Kind)
	{
		switch (Kind)
		{
		case EPCGUtilsElementKind::MeshVertex: return TEXT("mesh vertices");
		case EPCGUtilsElementKind::MeshEdge: return TEXT("mesh edges");
		case EPCGUtilsElementKind::MeshTriangle: return TEXT("mesh triangles");
		case EPCGUtilsElementKind::GCBone: return TEXT("GC bones");
		case EPCGUtilsElementKind::VoxelCell: return TEXT("voxel cells");
		default: return TEXT("elements of an unknown kind");
		}
	}

	/** Each of SourcePositions selects the element owning the nearest element point. */
	void SelectNearest(const FPCGUtilsElementPoints& Points, TConstArrayView<FVector> SourcePositions, double MaxDistance, TBitArray<>& InOutElementMask)
	{
		if (Points.NumPoints() == 0 || SourcePositions.IsEmpty())
		{
			return;
		}
		TArray<FVector> ElementPositions;
		TArray<int32> PointToElement;
		ElementPositions.Reserve(Points.NumPoints());
		PointToElement.Reserve(Points.NumPoints());
		const TArray<FTransform>& Transforms = Points.GetTransforms();
		for (int32 Element = 0; Element < Points.NumElements(); ++Element)
		{
			const int32 First = Points.GetFirstPoint(Element);
			for (int32 Offset = 0; Offset < Points.GetNumPointsOf(Element); ++Offset)
			{
				ElementPositions.Add(Transforms[First + Offset].GetLocation());
				PointToElement.Add(Element);
			}
		}
		FPointGrid Grid;
		Grid.Build(ElementPositions);
		for (const FVector& Source : SourcePositions)
		{
			double Distance = 0.0;
			const int32 Nearest = Grid.FindNearest(Source, MaxDistance, Distance);
			if (Nearest != INDEX_NONE)
			{
				InOutElementMask[PointToElement[Nearest]] = true;
			}
		}
	}
}

/** Every point of the selector, for position tests asked one element at a time. */
struct UPCGUtilsFromPointsPointSelectorData::FSourceSpatial
{
	TArray<FVector> Positions;
	TArray<FTransform> Transforms;
	TArray<FBox> Bounds;
	/** The largest distance from a point's position to a corner of its bounds, in the world. */
	double MaxRadius = 0.0;
	PCGUtilsFromPointsPrivate::FPointGrid Grid;
};

TSharedPtr<const UPCGUtilsFromPointsPointSelectorData::FSourceSpatial> UPCGUtilsFromPointsPointSelectorData::GetSourceSpatial() const
{
	FScopeLock Lock(&SourceSpatialLock);
	if (!SourceSpatial)
	{
		TSharedPtr<FSourceSpatial> Built = MakeShared<FSourceSpatial>();
		for (const UPCGBasePointData* Data : PointData)
		{
			if (!Data)
			{
				continue;
			}
			const TConstPCGValueRange<FTransform> Transforms = Data->GetConstTransformValueRange();
			const TConstPCGValueRange<FVector> Mins = Data->GetConstBoundsMinValueRange();
			const TConstPCGValueRange<FVector> Maxs = Data->GetConstBoundsMaxValueRange();
			for (int32 Index = 0; Index < Data->GetNumPoints(); ++Index)
			{
				const FTransform& Transform = Transforms[Index];
				const FBox Box(Mins[Index], Maxs[Index]);
				Built->Positions.Add(Transform.GetLocation());
				Built->Transforms.Add(Transform);
				Built->Bounds.Add(Box);
				const FVector Scale = Transform.GetScale3D().GetAbs();
				const FVector Reach = FVector::Max(Box.Min.GetAbs(), Box.Max.GetAbs()) * Scale;
				Built->MaxRadius = FMath::Max(Built->MaxRadius, Reach.Size());
			}
		}
		Built->Grid.Build(Built->Positions);
		SourceSpatial = Built;
	}
	return SourceSpatial;
}

namespace PCGUtilsFromPointsPrivate
{
	/**
	 * Voxel cells, and any element asked about one at a time: an element is selected when one of the selector's points
	 * lies inside one of its boxes, or when one of its points lies inside the bounds of one of the selector's points.
	 */
	void SelectContained(const FPCGUtilsElementPoints& Points, const UPCGUtilsFromPointsPointSelectorData::FSourceSpatial& Source, TBitArray<>& InOutElementMask)
	{
		if (Source.Positions.IsEmpty())
		{
			return;
		}
		const TArray<FTransform>& Transforms = Points.GetTransforms();
		const TArray<FBox>& Boxes = Points.GetLocalBounds();
		for (int32 Element = 0; Element < Points.NumElements(); ++Element)
		{
			if (InOutElementMask[Element])
			{
				continue;
			}
			const int32 First = Points.GetFirstPoint(Element);
			bool bSelected = false;
			for (int32 Offset = 0; Offset < Points.GetNumPointsOf(Element) && !bSelected; ++Offset)
			{
				const FTransform& Transform = Transforms[First + Offset];
				const FBox& Box = Boxes[First + Offset];
				const FVector Scale = Transform.GetScale3D().GetAbs();
				const FVector WorldSize = Box.GetSize() * Scale;
				const bool bHasBox = WorldSize.GetMax() > UE_KINDA_SMALL_NUMBER;
				const FVector Position = Transform.GetLocation();
				const double ElementRadius = bHasBox ? (FVector::Max(Box.Min.GetAbs(), Box.Max.GetAbs()) * Scale).Size() : 0.0;
				// 1% of the element's smallest side: a centre exactly on a bounds face counts as inside.
				const double Tolerance = bHasBox ? 0.01 * FMath::Max(WorldSize.GetMin(), UE_KINDA_SMALL_NUMBER) : UE_KINDA_SMALL_NUMBER;
				const double Reach = Source.MaxRadius + ElementRadius + Tolerance;
				Source.Grid.ForEachNear(FBox(Position - FVector(Reach), Position + FVector(Reach)), [&](int32 Index)
				{
					if (bSelected)
					{
						return;
					}
					// The selector's point lies in the element's box.
					if (bHasBox && Box.IsInsideOrOn(Transform.InverseTransformPosition(Source.Positions[Index])))
					{
						bSelected = true;
						return;
					}
					// The element's point lies in the bounds of the selector's point.
					const FTransform& SourceTransform = Source.Transforms[Index];
					const FVector SourceScale = SourceTransform.GetScale3D().GetAbs();
					const FVector LocalTolerance(Tolerance / FMath::Max(SourceScale.X, UE_SMALL_NUMBER), Tolerance / FMath::Max(SourceScale.Y, UE_SMALL_NUMBER),
						Tolerance / FMath::Max(SourceScale.Z, UE_SMALL_NUMBER));
					const FBox& SourceBox = Source.Bounds[Index];
					if (FBox(SourceBox.Min - LocalTolerance, SourceBox.Max + LocalTolerance).IsInsideOrOn(SourceTransform.InverseTransformPosition(Position)))
					{
						bSelected = true;
					}
				});
			}
			if (bSelected)
			{
				InOutElementMask[Element] = true;
			}
		}
	}

	/** Per point, with no elements: each of the selector's points selects the nearest point asked about. */
	class FOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		TArray<FVector> SourcePositions;
		double MaxDistance = 0.0;

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			OutMask.Init(false, Points.NumPoints());
			TArray<FVector> Positions;
			Positions.Reserve(Points.NumPoints());
			for (const FTransform& Transform : Points.GetTransforms())
			{
				Positions.Add(Transform.GetLocation());
			}
			FPointGrid Grid;
			Grid.Build(Positions);
			for (const FVector& Source : SourcePositions)
			{
				double Distance = 0.0;
				const int32 Nearest = Grid.FindNearest(Source, MaxDistance, Distance);
				if (Nearest != INDEX_NONE)
				{
					OutMask[Nearest] = true;
				}
			}
			return true;
		}
	};
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsFromPointsPointSelectorData::CreateOperation(FPCGContext* Context) const
{
	TSharedRef<PCGUtilsFromPointsPrivate::FOperation> Operation = MakeShared<PCGUtilsFromPointsPrivate::FOperation>();
	Operation->SourcePositions = GetSourceSpatial()->Positions;
	Operation->MaxDistance = MaxDistance;
	return Operation;
}

bool UPCGUtilsFromPointsPointSelectorData::SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const
{
	using namespace PCGUtilsFromPointsPrivate;
	using namespace UE::Geometry;

	const int32 NumElements = Points.NumElements();
	OutElementMask.Init(false, NumElements);
	if (NumElements == 0)
	{
		return true;
	}
	const EPCGUtilsElementKind Kind = Points.Kind;
	const bool bMesh = Kind == EPCGUtilsElementKind::MeshVertex || Kind == EPCGUtilsElementKind::MeshEdge || Kind == EPCGUtilsElementKind::MeshTriangle;
	const bool bBone = Kind == EPCGUtilsElementKind::GCBone;
	const FDynamicMesh3* Mesh = bMesh ? Points.SourceMesh : nullptr;

	// Voxel cells (and anything of an unknown kind) have no ids to match: position only.
	if (!bMesh && !bBone)
	{
		if (Match == EPCGUtilsSelectorFromPointsMatch::ByID)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoIDsForKind",
				"{0}: Find By is By ID, but it was asked about {1}, which have no ID attribute. Set Find By to Automatic or By Position."),
				Node(), FText::FromString(KindName(Kind))), Context);
			return false;
		}
		if (Kind == EPCGUtilsElementKind::VoxelCell)
		{
			SelectContained(Points, *GetSourceSpatial(), OutElementMask);
		}
		else
		{
			SelectNearest(Points, GetSourceSpatial()->Positions, MaxDistance, OutElementMask);
		}
		return true;
	}

	// ---- Which data the elements belong to ----
	const FName DataIDAttribute = bMesh ? MeshIDAttribute : CollectionIDAttribute;
	int64 TargetID = 0;
	bool bCanRoute = false;
	if (!DataIDAttribute.IsNone() && Points.SourceData)
	{
		if (bMesh)
		{
			TargetID = PCGUtilsDynMeshIdentity::GetMeshID(*Points.SourceData, MeshIDAttribute);
			bCanRoute = true;
		}
		else if (const UPCGGeometryCollectionData* Collection = Cast<UPCGGeometryCollectionData>(Points.SourceData))
		{
			TargetID = Collection->GetDataId();
			bCanRoute = TargetID != 0;
		}
	}
	FPCGUtilsElementReferenceRouter Router;
	Router.InitializeIds(MakeArrayView(&TargetID, 1), bCanRoute ? DataIDAttribute : FName(),
		bMesh ? LOCTEXT("MeshProducer", "DynMesh | To Points") : LOCTEXT("BoneProducer", "GC | Bones To Points"));

	// Element id -> place in Points.
	TMap<int32, int32> ElementOfID;
	auto ElementByID = [&](int32 ID) -> int32
	{
		if (ElementOfID.IsEmpty())
		{
			ElementOfID.Reserve(NumElements);
			for (int32 Element = 0; Element < NumElements; ++Element)
			{
				ElementOfID.Add(Points.GetElementId(Element), Element);
			}
		}
		const int32* Found = ElementOfID.Find(ID);
		return Found ? *Found : INDEX_NONE;
	};

	int32 NumRouted = 0;
	int32 NumForTarget = 0;
	int32 NumInvalid = 0;
	TArray<FVector> PositionSources;

	for (int32 DataIndex = 0; DataIndex < PointData.Num(); ++DataIndex)
	{
		const UPCGBasePointData* Data = PointData[DataIndex];
		if (!Data || Data->GetNumPoints() == 0)
		{
			continue;
		}
		FPCGUtilsElementReferenceRouter::FPointDataIdentity Identity;
		FText IdentityError;
		if (!Router.ResolveIdentity(*Data, DataIndex, Node(), Identity, IdentityError))
		{
			PCGLog::LogErrorOnGraph(IdentityError, Context);
			return false;
		}
		const int32 NumPoints = Data->GetNumPoints();
		const TConstPCGValueRange<int64> Entries = Data->GetConstMetadataEntryValueRange();
		// The points of this data that belong to the data asked about.
		TBitArray<> Mine(true, NumPoints);
		if (Identity.HasIdentity())
		{
			NumRouted += NumPoints;
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				Mine[Index] = Identity.GetId(Entries[Index]) == TargetID;
				NumForTarget += Mine[Index] ? 1 : 0;
			}
		}

		// ---- The ID attribute to use, best first ----
		struct FCandidate { FName Attribute; EPCGUtilsElementKind Kind; };
		TArray<FCandidate, TInlineAllocator<2>> Candidates;
		if (Match != EPCGUtilsSelectorFromPointsMatch::ByPosition)
		{
			switch (Kind)
			{
			case EPCGUtilsElementKind::MeshVertex:
				Candidates = { { VertexIDAttribute, EPCGUtilsElementKind::MeshVertex }, { TriangleIDAttribute, EPCGUtilsElementKind::MeshTriangle } };
				break;
			case EPCGUtilsElementKind::MeshTriangle:
				Candidates = { { TriangleIDAttribute, EPCGUtilsElementKind::MeshTriangle }, { VertexIDAttribute, EPCGUtilsElementKind::MeshVertex } };
				break;
			case EPCGUtilsElementKind::MeshEdge:
				Candidates = { { VertexIDAttribute, EPCGUtilsElementKind::MeshVertex }, { TriangleIDAttribute, EPCGUtilsElementKind::MeshTriangle } };
				break;
			default:
				Candidates = { { BoneIDAttribute, EPCGUtilsElementKind::GCBone } };
				break;
			}
		}
		TArray<int32> IDs;
		EPCGUtilsElementKind IDKind = EPCGUtilsElementKind::Unknown;
		for (const FCandidate& Candidate : Candidates)
		{
			// Converting between mesh element types needs the mesh.
			if (Candidate.Kind != Kind && !Mesh)
			{
				continue;
			}
			FText TypeName;
			const EReadResult Result = ReadIDs(*Data, Candidate.Attribute, IDs, TypeName);
			if (Result == EReadResult::WrongType)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("IDType",
					"{0}: point attribute '{1}' on Points input {2} is {3}; an ID attribute must be Integer32 or Integer64."),
					Node(), FText::FromName(Candidate.Attribute), FText::AsNumber(DataIndex), TypeName), Context);
				return false;
			}
			if (Result == EReadResult::Ok)
			{
				IDKind = Candidate.Kind;
				break;
			}
		}

		if (IDKind == EPCGUtilsElementKind::Unknown)
		{
			if (Match == EPCGUtilsSelectorFromPointsMatch::ByID)
			{
				TArray<FString> Names;
				for (const FCandidate& Candidate : Candidates)
				{
					Names.Add(FString::Printf(TEXT("'%s'"), *Candidate.Attribute.ToString()));
				}
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoIDAttribute",
					"{0}: Find By is By ID, but Points input {1} has none of the ID attributes that can select {2}: {3}. Write one "
					"(DynMesh | To Points, GC | Bones To Points), fix the attribute names on this node, or set Find By to Automatic."),
					Node(), FText::AsNumber(DataIndex), FText::FromString(KindName(Kind)), FText::FromString(FString::Join(Names, TEXT(", ")))), Context);
				return false;
			}
			// By position: gathered and answered together below.
			const TConstPCGValueRange<FTransform> Transforms = Data->GetConstTransformValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				if (Mine[Index])
				{
					PositionSources.Add(Transforms[Index].GetLocation());
				}
			}
			continue;
		}

		// ---- The ids are of the element type asked for ----
		if (IDKind == Kind)
		{
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				if (!Mine[Index])
				{
					continue;
				}
				const int32 Element = ElementByID(IDs[Index]);
				if (Element == INDEX_NONE)
				{
					++NumInvalid;
					continue;
				}
				OutElementMask[Element] = true;
			}
			continue;
		}

		// ---- The ids are of another mesh element type: convert ----
		const bool bFromVertices = IDKind == EPCGUtilsElementKind::MeshVertex;
		TBitArray<> Selected(false, bFromVertices ? Mesh->MaxVertexID() : Mesh->MaxTriangleID());
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			if (!Mine[Index])
			{
				continue;
			}
			const int32 ID = IDs[Index];
			if (bFromVertices ? Mesh->IsVertex(ID) : Mesh->IsTriangle(ID))
			{
				Selected[ID] = true;
			}
			else
			{
				++NumInvalid;
			}
		}
		for (int32 Element = 0; Element < NumElements; ++Element)
		{
			if (OutElementMask[Element])
			{
				continue;
			}
			const int32 ID = Points.GetElementId(Element);
			int32 NumSelected = 0;
			int32 Total = 0;
			if (Kind == EPCGUtilsElementKind::MeshVertex)
			{
				if (!Mesh->IsVertex(ID))
				{
					continue;
				}
				for (const int32 TriangleID : Mesh->VtxTrianglesItr(ID))
				{
					++Total;
					NumSelected += Selected[TriangleID] ? 1 : 0;
				}
			}
			else if (Kind == EPCGUtilsElementKind::MeshTriangle)
			{
				if (!Mesh->IsTriangle(ID))
				{
					continue;
				}
				const FIndex3i Triangle = Mesh->GetTriangle(ID);
				Total = 3;
				NumSelected = (Selected[Triangle.A] ? 1 : 0) + (Selected[Triangle.B] ? 1 : 0) + (Selected[Triangle.C] ? 1 : 0);
			}
			else
			{
				if (!Mesh->IsEdge(ID))
				{
					continue;
				}
				const FIndex2i Pair = bFromVertices ? Mesh->GetEdgeV(ID) : Mesh->GetEdgeT(ID);
				for (const int32 Other : { Pair.A, Pair.B })
				{
					if (Other != FDynamicMesh3::InvalidID)
					{
						++Total;
						NumSelected += Selected[Other] ? 1 : 0;
					}
				}
			}
			if (Passes(Points.Match, Points.MatchFraction, NumSelected, Total))
			{
				OutElementMask[Element] = true;
			}
		}
	}

	if (!PositionSources.IsEmpty())
	{
		SelectNearest(Points, PositionSources, MaxDistance, OutElementMask);
	}

	if (NumRouted > 0 && NumForTarget == 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoPointsForData",
			"{0}: none of its {1} point(s) that carry '{2}' name the data it was asked about ({3}), so they select nothing on it. "
			"The points were made from another mesh or GC, or from an earlier state of this one. Set the attribute name to None on "
			"this node to use every point on every data."),
			Node(), FText::AsNumber(NumRouted), FText::FromName(DataIDAttribute), FText::AsNumber(TargetID)), Context);
	}
	if (NumInvalid > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidIDs",
			"{0}: ignored {1} point(s) whose ID is not one of the {2} it was asked about (stale IDs, or IDs of another data)."),
			Node(), FText::AsNumber(NumInvalid), FText::FromString(KindName(Kind))), Context);
	}
	return true;
}

void UPCGUtilsFromPointsPointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	uint8 LocalMatch = static_cast<uint8>(Match);
	double LocalMaxDistance = MaxDistance;
	FName Names[] = { VertexIDAttribute, TriangleIDAttribute, BoneIDAttribute, MeshIDAttribute, CollectionIDAttribute };
	Ar << LocalMatch;
	Ar << LocalMaxDistance;
	for (FName& Name : Names)
	{
		Ar << Name;
	}
}

#undef LOCTEXT_NAMESPACE
