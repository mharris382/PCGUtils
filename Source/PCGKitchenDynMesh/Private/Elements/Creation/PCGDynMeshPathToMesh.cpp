// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshPathToMesh.h"
#include "PCGUtilsSettingsBase.h"

#include "PCGUtilsCustomVersion.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Algo/Transform.h"
#include "Data/PCGBasePointData.h"
#include "CompGeom/PolygonTriangulation.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPolygon2DData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "FrameTypes.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Operations/ExtrudeMesh.h"
#include "Operations/InsetMeshRegion.h"
#include "Polygon2.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"
#include "VectorUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynMeshPathToMesh)

#define LOCTEXT_NAMESPACE "PCGDynMeshPathToMesh"

namespace
{
	FText PathToMeshDataClassText(const UPCGData* Data)
	{
		if (!Data) return LOCTEXT("NoData", "no data");
#if WITH_EDITOR
		return Data->GetClass()->GetDisplayNameText();
#else
		return FText::FromName(Data->GetClass()->GetFName());
#endif
	}

	constexpr int32 PathToMeshPathsAlias = 0;
	constexpr int32 PathToMeshSplinesAlias = 1;

	/** The outline(s) to fill, in world space, plus the frame the input itself would supply. */
	struct FPathToMeshOutline
	{
		TArray<FVector> Outer;
		TArray<TArray<FVector>> Holes;
		/** Spline/polygon transform; identity for paths. Used when no other frame is chosen. */
		FTransform NativeTransform = FTransform::Identity;
		/** Points the centroid is averaged over: path points, spline control points, polygon outer vertices. */
		TArray<FVector> CentroidPoints;
		bool bIsPolygon = false;
		/** False for an open path or spline, which Open Curves decides what to do with. */
		bool bClosed = true;
	};

	FName StripPathToMeshDataPrefix(FName Name)
	{
		FString Text = Name.ToString();
		Text.RemoveFromStart(TEXT("@Data."), ESearchCase::IgnoreCase);
		return FName(Text);
	}

	FPCGAttributePropertyInputSelector MakePathToMeshDataSelector(FName AttributeName)
	{
		FPCGAttributePropertyInputSelector Selector;
		Selector.Update(TEXT("@Data.") + AttributeName.ToString());
		return Selector;
	}

	FText PathToMeshInputText(int32 InputIndex)
	{
		return FText::Format(LOCTEXT("InputPrefix", "Path To Mesh (input {0})"), FText::AsNumber(InputIndex));
	}

	/** True when the input's @Data domain has an attribute of this name. */
	bool HasPathToMeshDataAttribute(const UPCGData* Data, FName Name)
	{
		const UPCGMetadata* Metadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		return Domain && Domain->HasAttribute(Name);
	}

	/**
	 * Reads a path's points and whether it is closed. The closed flag is optional: a path without it counts as
	 * closed. Fails, with the exact reason, only when the flag is there but unreadable or the path is too short.
	 */
	bool GatherPathToMeshPath(const UPCGBasePointData* PointData, FName ClosedAttributeName, int32 InputIndex,
		FPathToMeshOutline& OutOutline, FText& OutReason)
	{
		const FName ClosedName = StripPathToMeshDataPrefix(ClosedAttributeName);
		if (!ClosedName.IsNone() && HasPathToMeshDataAttribute(PointData, ClosedName))
		{
			FText ReadError;
			if (!PCGUtilsInputShorthands::ReadDataDomainValue(PointData, MakePathToMeshDataSelector(ClosedName), OutOutline.bClosed, ReadError))
			{
				OutReason = FText::Format(LOCTEXT("ClosedUnreadable",
					"{0}: @Data.{1} is there but cannot be read as a Boolean, so it was discarded: {2}"),
					PathToMeshInputText(InputIndex), FText::FromName(ClosedName), ReadError);
				return false;
			}
		}

		const TConstPCGValueRange<FTransform> Transforms = PointData->GetConstTransformValueRange();
		OutOutline.Outer.Reserve(Transforms.Num());
		for (const FTransform& Transform : Transforms)
		{
			OutOutline.Outer.Add(Transform.GetLocation());
		}
		if (OutOutline.Outer.Num() < 2)
		{
			OutReason = FText::Format(LOCTEXT("PathTooShort",
				"{0}: the path has {1} points; at least 2 are needed, so it was discarded."),
				PathToMeshInputText(InputIndex), FText::AsNumber(OutOutline.Outer.Num()));
			return false;
		}
		OutOutline.CentroidPoints = OutOutline.Outer;
		return true;
	}

	bool GatherPathToMeshSpline(const UPCGSplineData* SplineData, double ErrorTolerance, int32 InputIndex,
		FPathToMeshOutline& OutOutline, FText& OutReason)
	{
		OutOutline.bClosed = SplineData->IsClosed();

		// Same sampling call as the engine's Spline To Mesh, so the two produce the same outline.
		SplineData->SplineStruct.ConvertSplineToPolyLine(ESplineCoordinateSpace::World, ErrorTolerance, OutOutline.Outer);
		if (OutOutline.Outer.Num() < 2)
		{
			OutReason = FText::Format(LOCTEXT("SplineTooShort",
				"{0}: the spline sampled to {1} points; at least 2 are needed, so it was discarded."),
				PathToMeshInputText(InputIndex), FText::AsNumber(OutOutline.Outer.Num()));
			return false;
		}

		OutOutline.NativeTransform = SplineData->SplineStruct.Transform;
		const int32 NumControlPoints = SplineData->SplineStruct.GetNumberOfPoints();
		for (int32 Index = 0; Index < NumControlPoints; ++Index)
		{
			OutOutline.CentroidPoints.Add(SplineData->SplineStruct.GetLocationAtSplineInputKey(
				static_cast<float>(Index), ESplineCoordinateSpace::World));
		}
		return true;
	}

	void GatherPathToMeshPolygon(const UPCGPolygon2DData* PolygonData, FPathToMeshOutline& OutOutline)
	{
		const FTransform Transform = PolygonData->GetTransform();
		auto ToWorld = [&Transform](const UE::Geometry::FPolygon2d& Polygon, TArray<FVector>& OutVertices)
		{
			OutVertices.Reset();
			Algo::Transform(Polygon.GetVertices(), OutVertices,
				[&Transform](const FVector2D& Vertex) { return Transform.TransformPosition(FVector(Vertex, 0.0)); });
		};

		const UE::Geometry::FGeneralPolygon2d& Polygon = PolygonData->GetPolygon();
		ToWorld(Polygon.GetOuter(), OutOutline.Outer);
		for (const UE::Geometry::FPolygon2d& Hole : Polygon.GetHoles())
		{
			ToWorld(Hole, OutOutline.Holes.Emplace_GetRef());
		}
		OutOutline.NativeTransform = Transform;
		OutOutline.CentroidPoints = OutOutline.Outer;
		OutOutline.bIsPolygon = true;
	}

	/**
	 * Reads an optional @Data Transform. Returns false when the input does not carry the attribute, which is not an
	 * error. OutWarning is set when it is there but cannot be used.
	 */
	bool ReadPathToMeshFrameAttribute(const UPCGData* Data, FName AttributeName, int32 InputIndex,
		FTransform& OutTransform, FText& OutWarning)
	{
		const FName Name = StripPathToMeshDataPrefix(AttributeName);
		const UPCGMetadata* Metadata = Data->ConstMetadata();
		const FPCGMetadataDomain* DataDomain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttributeBase* Attribute = DataDomain ? DataDomain->GetConstAttribute(Name) : nullptr;
		if (!Attribute)
		{
			return false;
		}

		const EPCGMetadataTypes Type = static_cast<EPCGMetadataTypes>(Attribute->GetTypeId());
		if (Type != EPCGMetadataTypes::Transform)
		{
			OutWarning = FText::Format(LOCTEXT("FrameWrongType",
				"{0}: @Data.{1} is {2}, not a Transform, so it was not used as the mesh frame."),
				PathToMeshInputText(InputIndex), FText::FromName(Name),
				StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(static_cast<int64>(Type)));
			return false;
		}

		const FPCGAttributePropertyInputSelector Selector = MakePathToMeshDataSelector(Name);
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, /*bQuiet=*/true);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
		if (!Accessor || !Keys || Keys->GetNum() < 1 || !Accessor->Get<FTransform>(OutTransform, 0, *Keys))
		{
			OutWarning = FText::Format(LOCTEXT("FrameNoValue",
				"{0}: @Data.{1} holds no value, so it was not used as the mesh frame."),
				PathToMeshInputText(InputIndex), FText::FromName(Name));
			return false;
		}
		return true;
	}

	/** Reverses every triangle and every normal, including the normal overlay the triangulation writes. */
	void ReversePathToMeshFacing(UE::Geometry::FDynamicMesh3& Mesh)
	{
		Mesh.ReverseOrientation(/*bFlipNormals=*/true);
		if (Mesh.HasAttributes())
		{
			if (UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals())
			{
				for (const int32 ElementID : Normals->ElementIndicesItr())
				{
					Normals->SetElement(ElementID, -Normals->GetElement(ElementID));
				}
			}
		}
	}

	/** Sum of area-weighted triangle normals in world space. */
	FVector3d PathToMeshWorldAreaNormal(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& MeshFrame)
	{
		FVector3d Sum = FVector3d::ZeroVector;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			FVector3d A, B, C;
			Mesh.GetTriVertices(TriangleID, A, B, C);
			A = MeshFrame.TransformPosition(A);
			B = MeshFrame.TransformPosition(B);
			C = MeshFrame.TransformPosition(C);
			Sum += UE::Geometry::VectorUtil::Normal(A, B, C) * UE::Geometry::VectorUtil::Area(A, B, C);
		}
		return Sum;
	}

	/** One source outline as the triangulation's plane sees it. Index 0 is the shape; the rest are its hole paths. */
	struct FPathToMeshSource
	{
		/** The outline's points in the plane, in path order (one per path point). */
		TArray<FVector2d> Points;
		/** How far each point is from the plane, along its normal. */
		TArray<double> Heights;
		bool bHole = false;
		int32 InputIndex = INDEX_NONE;
		/** The path's point data; null for a spline or 2D polygon, which has no points to read values from. */
		const UPCGBasePointData* PointData = nullptr;
		/** Per point; empty when not read. */
		TArray<FVector4> Colors;
		/** Per weight map, per point; an inner array is empty when this source does not have that attribute. */
		TArray<TArray<double>> Weights;
	};

	/** The nearest place on a source outline: between points A and B at T, Distance away. */
	struct FPathToMeshMatch
	{
		int32 Source = INDEX_NONE;
		int32 A = 0;
		int32 B = 0;
		double T = 0.0;
		double Distance = TNumericLimits<double>::Max();
	};

	/** Outlines are treated as closed loops. OnlySource limits the search to one source. */
	FPathToMeshMatch MatchPathToMeshSource(const TArray<FPathToMeshSource>& Sources, const FVector2d& Position, int32 OnlySource = INDEX_NONE)
	{
		FPathToMeshMatch Best;
		double BestSquared = TNumericLimits<double>::Max();
		for (int32 SourceIndex = 0; SourceIndex < Sources.Num(); ++SourceIndex)
		{
			if (OnlySource != INDEX_NONE && SourceIndex != OnlySource)
			{
				continue;
			}
			const TArray<FVector2d>& Points = Sources[SourceIndex].Points;
			const int32 Num = Points.Num();
			for (int32 Index = 0; Index < Num; ++Index)
			{
				const int32 Next = (Index + 1) % Num;
				const FVector2d Delta = Points[Next] - Points[Index];
				const double LengthSquared = Delta.SquaredLength();
				const double T = LengthSquared > UE_DOUBLE_SMALL_NUMBER
					? FMath::Clamp((Position - Points[Index]).Dot(Delta) / LengthSquared, 0.0, 1.0) : 0.0;
				const double DistanceSquared = (Points[Index] + Delta * T - Position).SquaredLength();
				if (DistanceSquared < BestSquared)
				{
					BestSquared = DistanceSquared;
					Best.Source = SourceIndex;
					Best.A = Index;
					Best.B = Next;
					Best.T = T;
				}
			}
		}
		Best.Distance = FMath::Sqrt(BestSquared);
		return Best;
	}

	/** One value per point from a point property or attribute. A single @Data value is repeated for every point. */
	template <typename T>
	bool ReadPathToMeshPointValues(const UPCGBasePointData* Data, const FPCGAttributePropertyInputSelector& InSelector, TArray<T>& OutValues)
	{
		const FPCGAttributePropertyInputSelector Selector = InSelector.CopyAndFixLast(Data);
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, /*bQuiet=*/true);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
		const int32 NumPoints = Data->GetNumPoints();
		if (!Accessor || !Keys || Keys->GetNum() < 1 || NumPoints < 1)
		{
			return false;
		}
		const EPCGAttributeAccessorFlags Flags = EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible;
		OutValues.SetNumZeroed(NumPoints);
		if (Keys->GetNum() >= NumPoints)
		{
			return Accessor->GetRange<T>(TArrayView<T>(OutValues), 0, *Keys, Flags);
		}
		T Single{};
		if (!Accessor->Get<T>(Single, 0, *Keys, Flags))
		{
			return false;
		}
		for (T& Value : OutValues)
		{
			Value = Single;
		}
		return true;
	}

	UE::Geometry::EGeometryElementType PathToMeshElementType(EPCGUtilsDynMeshSelectionElementType Domain)
	{
		switch (Domain)
		{
		case EPCGUtilsDynMeshSelectionElementType::Vertex: return UE::Geometry::EGeometryElementType::Vertex;
		case EPCGUtilsDynMeshSelectionElementType::Edge: return UE::Geometry::EGeometryElementType::Edge;
		default: return UE::Geometry::EGeometryElementType::Face;
		}
	}

	/** A selection of the given vertices, edges or triangles of MeshData, converted to the wanted domain. */
	UPCGDynamicMeshSelectionData* MakePathToMeshSelection(FPCGContext* Context, const UPCGDynamicMeshData* MeshData,
		const TArray<int32>& IDs, UE::Geometry::EGeometryElementType NativeType, EPCGUtilsDynMeshSelectionElementType WantedDomain)
	{
		using namespace UE::Geometry;
		const FDynamicMesh3& Mesh = MeshData->GetDynamicMesh()->GetMeshRef();
		FGeometrySelection Selection;
		Selection.InitializeTypes(NativeType, EGeometryTopologyType::Triangle);
		for (const int32 ID : IDs)
		{
			if (NativeType == EGeometryElementType::Edge)
			{
				Mesh.EnumerateTriEdgeIDsFromEdgeID(ID, [&Selection](FMeshTriEdgeID TriEdgeID)
				{
					Selection.Selection.Add(FGeoSelectionID::MeshEdge(TriEdgeID).Encoded());
				});
			}
			else
			{
				Selection.Selection.Add(NativeType == EGeometryElementType::Face
					? FGeoSelectionID::MeshTriangle(ID).Encoded() : FGeoSelectionID::MeshVertex(ID).Encoded());
			}
		}

		const EGeometryElementType WantedType = PathToMeshElementType(WantedDomain);
		if (WantedType != NativeType)
		{
			FGeometrySelection Converted;
			if (PCGUtilsDynMeshSelectionDomains::ConvertSelection(MeshData, Mesh, Selection, WantedType, /*bAllowPartialInclusion=*/true, Converted))
			{
				Selection = MoveTemp(Converted);
			}
		}

		UPCGDynamicMeshSelectionData* SelectionData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
		SelectionData->Initialize(MeshData, MoveTemp(Selection));
		return SelectionData;
	}
}

void UPCGDynMeshPathToMeshSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bConvertWorldToActorLocal, /*bOldDefault=*/true);
}

UPCGDynMeshPathToMeshSettings::UPCGDynMeshPathToMeshSettings()
{
	// Paths are point data, whose default domain is the points: the attributes must name @Data explicitly.
	UpDirection.Constant = FVector::UpVector;
	UpDirection.Attribute.Update(TEXT("@Data.Normal"));
	Thickness.Constant = 0.0;
	Thickness.Attribute.Update(TEXT("@Data.Thickness"));
	InsetAmount.Constant = 10.0;
	InsetAmount.Attribute.Update(TEXT("@Data.InsetAmount"));
	VertexColorSource.SetPointProperty(EPCGPointProperties::Color);
}

void UPCGDynMeshPathToMeshSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Convert World To Actor Local is on by default now. A node saved before that had it off unless it says otherwise,
	// and an off value was the default then and so was never saved: set it before the saved properties are read. Only
	// for real loads of saved data: duplication and undo carry current values. The old switch is hidden now and
	// PostLoad carries it into Convert To Local Space.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::PathToMeshActorLocalByDefault)
	{
		bConvertWorldToActorLocal = false;
	}
	Super::Serialize(Ar);
}

#if WITH_EDITOR
FName UPCGDynMeshPathToMeshSettings::GetDefaultNodeName() const
{
	return bInputSplines ? TEXT("DynMeshSplineToMesh") : TEXT("DynMeshPathToMesh");
}

FText UPCGDynMeshPathToMeshSettings::GetDefaultNodeTitle() const
{
	return bInputSplines
		? LOCTEXT("SplineTitle", "DynMesh | Spline To Mesh")
		: LOCTEXT("PathTitle", "DynMesh | Path To Mesh");
}

FText UPCGDynMeshPathToMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Fills each path (or, with Input Splines on, each spline or 2D polygon) with a triangulated DynMesh, "
		"optionally extruded into a solid. Open inputs follow Open Curves, as in the engine node. The input's @Data "
		"attributes are copied onto the mesh, the mesh is framed at the path centroid or at a @Data transform, and "
		"the faces can be turned toward an up direction. The frame is written to @Data.MeshTransform, as the "
		"engine's Spline To Mesh does.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshPathToMeshSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{PathToMeshPathsAlias, LOCTEXT("PathAlias", "DynMesh | Path To Mesh"),
			LOCTEXT("PathAliasTooltip", "Fills paths (point data in path order) with a DynMesh, keeping their @Data attributes.")},
		{PathToMeshSplinesAlias, LOCTEXT("SplineAlias", "DynMesh | Spline To Mesh"),
			LOCTEXT("SplineAliasTooltip", "Fills splines and 2D polygons with a DynMesh, keeping their @Data attributes.")}
	});
}

void UPCGDynMeshPathToMeshSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	bInputSplines = PreconfiguredInfo.PreconfiguredIndex == PathToMeshSplinesAlias;
}

EPCGChangeType UPCGDynMeshPathToMeshSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPathToMeshSettings, bInputSplines))
	{
		// Switches the In pin between point data and spline/polygon data, and the node title with it.
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPathToMeshSettings, bOutputInsetSelector)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPathToMeshSettings, bOutputHoleSelector)
		|| Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPathToMeshSettings, bOutputPathVertSelector))
	{
		// Each can add or remove the Selections pin.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}

TArray<FPCGSettingsOverridableParam> UPCGDynMeshPathToMeshSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshPathToMeshSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (bInputSplines)
	{
		Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Spline | EPCGDataType::Polygon2D, true, true,
			LOCTEXT("SplinesPinTooltip", "Splines or 2D polygons. One mesh per input. With Has Hole Paths on, an input carrying the Hole Path Tag is a hole cut out of the shapes it overlaps.")).SetRequiredPin();
	}
	else
	{
		Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, true, true,
			LOCTEXT("PathsPinTooltip", "Paths: point data with points in path order. An optional @Data Boolean (Closed Attribute Name) marks a path open. One mesh per path. With Has Hole Paths on, a path carrying the Hole Path Tag is a hole cut out of the shapes it overlaps."))
			.SetRequiredPin();
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshPathToMeshSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true);
	if (HasSelectionOutputs())
	{
		Pins.Emplace(PCGDynMeshPathToMeshConstants::SelectionsPin, FPCGDataTypeInfoDynamicMeshSelection::AsId(), true, true,
			LOCTEXT("SelectionsPinTooltip", "The selections turned on under Selection Outputs, per mesh in output order. Each carries its mesh's tags plus its own tag (Inset, Hole, PathVerts by default)."));
	}
	return Pins;
}

FPCGElementPtr UPCGDynMeshPathToMeshSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshPathToMeshElement>();
}

bool FPCGDynMeshPathToMeshElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	const UPCGDynMeshPathToMeshSettings* Settings = Context ? Context->GetInputSettings<UPCGDynMeshPathToMeshSettings>() : nullptr;
	return !Settings || Settings->bConvertWorldToLocal;
}

bool FPCGDynMeshPathToMeshElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshPathToMeshElement::ExecuteInternal);
	check(Context);

	const UPCGDynMeshPathToMeshSettings* Settings = Context->GetInputSettings<UPCGDynMeshPathToMeshSettings>();
	check(Settings);

	if (StripPathToMeshDataPrefix(Settings->MeshTransformAttributeName).IsNone())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoMeshTransformName",
			"Path To Mesh: Mesh Transform Attribute Name is empty, so the outputs carry no frame and cannot be placed in the world."), Context);
	}
	if (!Settings->bConvertWorldToLocal && Settings->bUseTransformAttribute && StripPathToMeshDataPrefix(Settings->TransformAttributeName).IsNone())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoFrameAttributeName",
			"Path To Mesh: Use Transform Attribute is on but Transform Attribute Name is empty; no input will be framed by an attribute."), Context);
	}
	if (Settings->bHasHolePaths && Settings->HolePathTag.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoHoleTag",
			"Path To Mesh: Has Hole Paths is on but Hole Path Tag is empty, so no input is a hole."), Context);
	}
	const bool bHolesEnabled = Settings->bHasHolePaths && !Settings->HolePathTag.IsEmpty();

	const bool bUseDefaultExtrusion =
		(Settings->ExtrusionVector - FVector::ZAxisVector).IsNearlyZero(UE_SMALL_NUMBER) && Settings->bExtrudeInLocalSpace;
	const FName ClosedName = StripPathToMeshDataPrefix(Settings->ClosedAttributeName);
	const FName MeshTransformName = StripPathToMeshDataPrefix(Settings->MeshTransformAttributeName);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	// ── Gather every input's outline; tagged ones are holes ───────────────────
	struct FGathered
	{
		int32 InputIndex = INDEX_NONE;
		FPathToMeshOutline Outline;
		bool bCutSomething = false;
	};
	TArray<FGathered> Shapes;
	TArray<FGathered> HolePaths;
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];

		FPathToMeshOutline Outline;
		FText Reason;
		bool bGathered = false;
		if (!Settings->bInputSplines)
		{
			const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Input.Data);
			if (!PointData)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NotAPath",
					"{0}: expected a path (point data) but got {1}; it was skipped. Turn on Input Splines for splines."),
					PathToMeshInputText(InputIndex), PathToMeshDataClassText(Input.Data)), Context);
				continue;
			}
			bGathered = GatherPathToMeshPath(PointData, Settings->ClosedAttributeName, InputIndex, Outline, Reason);
		}
		else if (const UPCGSplineData* SplineData = Cast<const UPCGSplineData>(Input.Data))
		{
			bGathered = GatherPathToMeshSpline(SplineData, Settings->ErrorTolerance, InputIndex, Outline, Reason);
		}
		else if (const UPCGPolygon2DData* PolygonData = Cast<const UPCGPolygon2DData>(Input.Data))
		{
			GatherPathToMeshPolygon(PolygonData, Outline);
			bGathered = true;
		}
		else
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NotASpline",
				"{0}: expected a spline or 2D polygon but got {1}; it was skipped. Turn off Input Splines for paths."),
				PathToMeshInputText(InputIndex), PathToMeshDataClassText(Input.Data)), Context);
			continue;
		}
		if (!bGathered)
		{
			PCGLog::LogWarningOnGraph(Reason, Context);
			continue;
		}
		if (Settings->bIgnoreOpenPaths && !Outline.bClosed)
		{
			continue;
		}

		const bool bIsHole = bHolesEnabled && Input.Tags.Contains(Settings->HolePathTag);
		if (bIsHole && Outline.Outer.Num() < 3)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("HoleTooShort",
				"{0}: the hole path has {1} points; at least 3 are needed to enclose an area, so it cut nothing."),
				PathToMeshInputText(InputIndex), FText::AsNumber(Outline.Outer.Num())), Context);
			continue;
		}
		FGathered& Gathered = (bIsHole ? HolePaths : Shapes).Emplace_GetRef();
		Gathered.InputIndex = InputIndex;
		Gathered.Outline = MoveTemp(Outline);
	}

	const FTransform ActorTransform = Settings->bConvertWorldToLocal
		? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, nullptr, true)
		: FTransform::Identity;

	const bool bWantVertexData = Settings->bForwardPointAttributesToVertices && !Settings->bInputSplines
		&& (Settings->bWriteVertexColor || !Settings->VertexWeightAttributes.IsEmpty());

	for (const FGathered& Shape : Shapes)
	{
		const int32 InputIndex = Shape.InputIndex;
		const FPCGTaggedData& Input = Inputs[InputIndex];
		const FPathToMeshOutline& Outline = Shape.Outline;

		// ── Per-input settings ────────────────────────────────────────────────
		double ThicknessValue = 0.0;
		FText ReadError;
		if (!Settings->Thickness.TryReadDataValue(Input.Data, ThicknessValue, ReadError, LOCTEXT("ThicknessLabel", "Thickness"), InputIndex))
		{
			PCGLog::LogErrorOnGraph(ReadError, Context);
			continue;
		}

		double InsetValue = 0.0;
		if (Settings->bInsetSurface
			&& !Settings->InsetAmount.TryReadDataValue(Input.Data, InsetValue, ReadError, LOCTEXT("InsetLabel", "Inset Amount"), InputIndex))
		{
			PCGLog::LogErrorOnGraph(ReadError, Context);
			continue;
		}

		FVector Up = FVector::UpVector;
		if (Settings->bFaceUpDirection)
		{
			if (!Settings->UpDirection.TryReadDataValue(Input.Data, Up, ReadError, LOCTEXT("UpLabel", "Up Direction"), InputIndex))
			{
				PCGLog::LogErrorOnGraph(ReadError, Context);
				continue;
			}
			if (Up.IsNearlyZero())
			{
				PCGLog::LogErrorOnGraph(PCGUtilsInputShorthands::FormatError(LOCTEXT("UpLabel", "Up Direction"), InputIndex,
					FText::Format(LOCTEXT("UpZero", "the direction is {0}, a zero vector, so there is no side to face"),
						FText::FromString(Up.ToString()))), Context);
				continue;
			}
		}

		// ── Frame ─────────────────────────────────────────────────────────────
		FTransform Frame = Outline.NativeTransform;
		bool bFramed = false;
		if (Settings->bConvertWorldToLocal)
		{
			Frame = ActorTransform;
			bFramed = true;
		}
		if (!bFramed && Settings->bUseTransformAttribute && !StripPathToMeshDataPrefix(Settings->TransformAttributeName).IsNone())
		{
			FText FrameWarning;
			bFramed = ReadPathToMeshFrameAttribute(Input.Data, Settings->TransformAttributeName, InputIndex, Frame, FrameWarning);
			if (!FrameWarning.IsEmpty())
			{
				PCGLog::LogWarningOnGraph(FrameWarning, Context);
			}
		}
		if (!bFramed && Settings->bUseCentroid && !Outline.CentroidPoints.IsEmpty())
		{
			FVector Centroid = FVector::ZeroVector;
			for (const FVector& Point : Outline.CentroidPoints)
			{
				Centroid += Point;
			}
			Frame = FTransform(Centroid / Outline.CentroidPoints.Num());
			bFramed = true;
		}
		if (!bFramed)
		{
			Frame = Outline.NativeTransform;
		}

		// An open curve is only stroked when it can be (flattened, with an offset); otherwise it is filled as closed.
		const bool bCanStrokeOpen = Settings->OpenCurves == EOffsetOpenCurvesMethod::Offset
			&& Settings->FlattenMethod != EFlattenCurveMethod::DoNotFlatten && Settings->CurveOffset != 0.0;
		const bool bTreatAsClosed = Outline.bClosed || !bCanStrokeOpen;
		if (bTreatAsClosed && Outline.Outer.Num() < 3)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("TooShortToFill",
				"{0}: the outline has {1} points; at least 3 are needed to enclose an area, so it was discarded. To make a band along it, set Open Curves to Offset with a Flatten Method and a Curve Offset."),
				PathToMeshInputText(InputIndex), FText::AsNumber(Outline.Outer.Num())), Context);
			continue;
		}

		// ── The shape's plane, and the hole paths that overlap it there ───────
		FVector3d PlaneNormal = FVector3d::UnitZ();
		FVector3d PlanePoint = Outline.Outer[0];
		if (Outline.Outer.Num() >= 3)
		{
			PolygonTriangulation::ComputePolygonPlane<double>(Outline.Outer, PlaneNormal, PlanePoint);
		}

		TArray<const FGathered*> Cutters;
		if (bTreatAsClosed && !HolePaths.IsEmpty())
		{
			const UE::Geometry::FFrame3d OverlapFrame(PlanePoint, PlaneNormal);
			auto Project = [&OverlapFrame](const TArray<FVector>& Points)
			{
				UE::Geometry::FPolygon2d Polygon;
				for (const FVector& Point : Points)
				{
					Polygon.AppendVertex(OverlapFrame.ToPlaneUV(Point));
				}
				return Polygon;
			};
			const UE::Geometry::FPolygon2d Outer2D = Project(Outline.Outer);
			for (FGathered& HolePath : HolePaths)
			{
				if (Outer2D.Overlaps(Project(HolePath.Outline.Outer)))
				{
					Cutters.Add(&HolePath);
					HolePath.bCutSomething = true;
				}
			}
		}

		// Holes are only cut out of a flat outline. Do Not Flatten with holes: cut on the best-fit plane, then put
		// the heights back.
		const bool bCut = Outline.bIsPolygon || !Cutters.IsEmpty();
		EFlattenCurveMethod FlattenMethod = Outline.bIsPolygon ? EFlattenCurveMethod::ToBestFitPlane : Settings->FlattenMethod;
		bool bRestoreHeights = false;
		if (!Cutters.IsEmpty() && FlattenMethod == EFlattenCurveMethod::DoNotFlatten)
		{
			FlattenMethod = EFlattenCurveMethod::ToBestFitPlane;
			bRestoreHeights = true;
		}
		// Curve Offset is hidden with Do Not Flatten, so a stale value must not offset the forced cut.
		const double CurveOffset = bRestoreHeights ? 0.0 : Settings->CurveOffset;

		if (bCut)
		{
			// The plane the triangulation flattens a combined set of curves onto (as FTriangulateCurvesOp does).
			if (FlattenMethod == EFlattenCurveMethod::AlongX) { PlaneNormal = FVector3d::UnitX(); }
			else if (FlattenMethod == EFlattenCurveMethod::AlongY) { PlaneNormal = FVector3d::UnitY(); }
			else if (FlattenMethod == EFlattenCurveMethod::AlongZ) { PlaneNormal = FVector3d::UnitZ(); }
			else
			{
				FVector3d Accumulated = PlaneNormal;
				auto Accumulate = [&Accumulated](const TArray<FVector>& Curve)
				{
					FVector3d Normal, Point;
					PolygonTriangulation::ComputePolygonPlane<double>(Curve, Normal, Point);
					Accumulated += Normal.Dot(Accumulated) < 0.0 ? -Normal : Normal;
				};
				for (const TArray<FVector>& Hole : Outline.Holes) { Accumulate(Hole); }
				for (const FGathered* Cutter : Cutters) { Accumulate(Cutter->Outline.Outer); }
				PlaneNormal = UE::Geometry::Normalized(Accumulated);
			}
		}
		const UE::Geometry::FFrame3d PlaneFrame(PlanePoint, PlaneNormal);
		auto HeightOf = [&PlanePoint, &PlaneNormal](const FVector3d& World) { return (World - PlanePoint).Dot(PlaneNormal); };

		// The source outlines in that plane: the shape first, then its hole paths.
		TArray<FPathToMeshSource> Sources;
		auto AddSource = [&](const FPathToMeshOutline& SourceOutline, int32 SourceInputIndex, bool bHole)
		{
			FPathToMeshSource& Source = Sources.Emplace_GetRef();
			Source.bHole = bHole;
			Source.InputIndex = SourceInputIndex;
			Source.PointData = Settings->bInputSplines ? nullptr : Cast<const UPCGBasePointData>(Inputs[SourceInputIndex].Data);
			Source.Points.Reserve(SourceOutline.Outer.Num());
			Source.Heights.Reserve(SourceOutline.Outer.Num());
			for (const FVector& Point : SourceOutline.Outer)
			{
				Source.Points.Add(PlaneFrame.ToPlaneUV(Point));
				Source.Heights.Add(HeightOf(Point));
			}
		};
		AddSource(Outline, InputIndex, /*bHole=*/false);
		for (const FGathered* Cutter : Cutters)
		{
			AddSource(Cutter->Outline, Cutter->InputIndex, /*bHole=*/true);
		}

		// ── Triangulate ───────────────────────────────────────────────────────
		UE::Geometry::FTriangulateCurvesOp TriangulateOp;
		// Thickness is applied below, after the facing is settled, so the solid grows toward the faces.
		TriangulateOp.Thickness = 0.0;
		// With facing on, the flip is applied after orientation instead.
		TriangulateOp.bFlipResult = Settings->bFlipResult && !Settings->bFaceUpDirection;
		TriangulateOp.FlattenMethod = FlattenMethod;
		TriangulateOp.CurveOffset = CurveOffset;
		TriangulateOp.OffsetOpenMethod = Settings->OpenCurves;
		TriangulateOp.OpenEndShape = Settings->EndShapes;
		TriangulateOp.OffsetJoinMethod = Settings->JoinMethod;
		TriangulateOp.MiterLimit = Settings->MiterLimit;
		TriangulateOp.OffsetClosedMethod = CurveOffset == 0.0
			? EOffsetClosedCurvesMethod::DoNotOffset
			: Settings->OffsetClosedCurves;

		TriangulateOp.AddWorldCurve(Outline.Outer, /*bClosed=*/bTreatAsClosed, Frame);
		for (const TArray<FVector>& Hole : Outline.Holes)
		{
			TriangulateOp.AddWorldCurve(Hole, /*bClosed=*/true, Frame);
		}
		for (const FGathered* Cutter : Cutters)
		{
			TriangulateOp.AddWorldCurve(Cutter->Outline.Outer, /*bClosed=*/true, Frame);
		}
		if (bCut)
		{
			// The first curve is the shape; every curve after it is cut out of it.
			TriangulateOp.CombineMethod = ECombineCurvesMethod::Difference;
		}

		TriangulateOp.CalculateResult(nullptr);
		const FTransform MeshFrame = TriangulateOp.GetResultTransform();
		TUniquePtr<UE::Geometry::FDynamicMesh3> Mesh = TriangulateOp.ExtractResult();
		if (!Mesh || Mesh->TriangleCount() == 0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(Cutters.IsEmpty()
				? LOCTEXT("TriangulationFailed", "{0}: triangulation produced no triangles (the outline may be degenerate or self-intersecting).")
				: LOCTEXT("TriangulationFailedHoles", "{0}: nothing is left of the shape after its {1} hole path(s) were cut out, so it has no mesh."),
				PathToMeshInputText(InputIndex), FText::AsNumber(Cutters.Num())), Context);
			continue;
		}

		const double MaxDim = FBox(Outline.Outer).GetSize().GetMax();
		const double UVScale = MaxDim > UE_SMALL_NUMBER ? 1.0 / MaxDim : 1.0;
		// How far from a source outline a vertex may be and still count as lying on it.
		const double OnOutlineTolerance = FMath::Max(0.01, 1e-4 * MaxDim);

		auto WorldOf = [&Mesh, &MeshFrame](int32 VertexID) { return FVector3d(MeshFrame.TransformPosition(Mesh->GetVertex(VertexID))); };

		// Where each vertex sits in the plane. Kept per vertex and carried through the extrusion, so a vertex of the
		// far side still knows which part of the outline it came from.
		TArray<FVector2d> PlanePositions;
		PlanePositions.SetNumZeroed(Mesh->MaxVertexID());
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			PlanePositions[VertexID] = PlaneFrame.ToPlaneUV(WorldOf(VertexID));
		}

		if (bRestoreHeights)
		{
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FPathToMeshMatch Match = MatchPathToMeshSource(Sources, PlanePositions[VertexID]);
				const FPathToMeshSource& Source = Sources[Match.Source];
				const double Height = FMath::Lerp(Source.Heights[Match.A], Source.Heights[Match.B], Match.T);
				const FVector3d World = WorldOf(VertexID);
				Mesh->SetVertex(VertexID, MeshFrame.InverseTransformPosition(World + PlaneNormal * (Height - HeightOf(World))));
			}
			UE::Geometry::FMeshNormals::QuickComputeVertexNormals(*Mesh);
			UE::Geometry::FMeshNormals::QuickRecomputeOverlayNormals(*Mesh);
		}

		// ── Facing ────────────────────────────────────────────────────────────
		if (Settings->bFaceUpDirection)
		{
			if (PathToMeshWorldAreaNormal(*Mesh, MeshFrame).Dot(Up) < 0.0)
			{
				ReversePathToMeshFacing(*Mesh);
			}
			if (Settings->bFlipResult)
			{
				ReversePathToMeshFacing(*Mesh);
			}
		}

		// ── Extrude ───────────────────────────────────────────────────────────
		// True for a vertex of the side the extrusion made (the side the faces point toward).
		TArray<bool> bFarSide;
		bFarSide.SetNumZeroed(Mesh->MaxVertexID());
		// The faces that point the facing direction: all of them on a sheet, the far side on a solid.
		TArray<int32> SurfaceTriangles;
		bool bExtruded = false;
		if (ThicknessValue > 0.0)
		{
			UE::Geometry::FExtrudeMesh Extrude(Mesh.Get());
			if (bUseDefaultExtrusion)
			{
				// Matches the triangulation's own thickness pass, UV scale included.
				Extrude.DefaultExtrudeDistance = ThicknessValue;
				Extrude.UVScaleFactor = UVScale;
			}
			else
			{
				const FVector ExtrusionVector = Settings->ExtrusionVector;
				const bool bLocal = Settings->bExtrudeInLocalSpace;
				Extrude.ExtrudedPositionFunc = [ExtrusionVector, bLocal, ThicknessValue](const FVector3d& P, const FVector3f& N, int) -> FVector3d
				{
					if (bLocal)
					{
						const FQuat RelativeRotation = FQuat::FindBetweenNormals(FVector::ZAxisVector, FVector(N));
						return P + RelativeRotation.RotateVector(ExtrusionVector) * ThicknessValue;
					}
					return P + ExtrusionVector * ThicknessValue;
				};
			}
			Extrude.Apply();

			PlanePositions.SetNumZeroed(Mesh->MaxVertexID());
			bFarSide.SetNumZeroed(Mesh->MaxVertexID());
			for (const UE::Geometry::FExtrudeMesh::FExtrusionInfo& Info : Extrude.Extrusions)
			{
				for (const TPair<int, int>& Pair : Info.InitialToOffsetMapV)
				{
					PlanePositions[Pair.Value] = PlanePositions[Pair.Key];
					bFarSide[Pair.Value] = true;
				}
				SurfaceTriangles.Append(Info.OffsetTriangles);
			}
			bExtruded = !SurfaceTriangles.IsEmpty();
		}
		if (!bExtruded)
		{
			SurfaceTriangles.Reset();
			for (const int32 TriangleID : Mesh->TriangleIndicesItr())
			{
				SurfaceTriangles.Add(TriangleID);
			}
		}

		// ── Inset ─────────────────────────────────────────────────────────────
		TArray<int32> InsetFaces;
		bool bInset = false;
		if (Settings->bInsetSurface && InsetValue > 0.0)
		{
			const int32 MaxBefore = Mesh->MaxVertexID();
			TArray<FVector3d> PositionsBefore;
			PositionsBefore.SetNumZeroed(MaxBefore);
			TMap<FVector3d, int32> SurfaceVertexAt;
			// Each surface triangle's three edge vectors. An inset slides edges sideways; one that comes out pointing the
			// other way means the faces were pushed through each other.
			TArray<FVector3d> EdgesBefore;
			EdgesBefore.Reserve(SurfaceTriangles.Num() * 3);
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				PositionsBefore[VertexID] = Mesh->GetVertex(VertexID);
			}
			for (const int32 TriangleID : SurfaceTriangles)
			{
				const UE::Geometry::FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					EdgesBefore.Add(PositionsBefore[Triangle[(Corner + 1) % 3]] - PositionsBefore[Triangle[Corner]]);
					SurfaceVertexAt.Add(PositionsBefore[Triangle[Corner]], Triangle[Corner]);
				}
			}

			UE::Geometry::FInsetMeshRegion Inset(Mesh.Get());
			Inset.Triangles = SurfaceTriangles;
			Inset.InsetDistance = InsetValue;
			Inset.bReproject = false;
			Inset.bSolveRegionInteriors = false;
			Inset.UVScaleFactor = static_cast<float>(UVScale);
			if (!Inset.Apply())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InsetFailed",
					"{0}: the surface could not be inset by {1}, so this input has no mesh."),
					PathToMeshInputText(InputIndex), FText::AsNumber(InsetValue)), Context);
				continue;
			}
			bInset = true;
			for (const UE::Geometry::FInsetMeshRegion::FInsetInfo& Region : Inset.InsetRegions)
			{
				InsetFaces.Append(Region.InitialTriangles);
			}

			int32 NumFolded = 0;
			for (int32 Index = 0; Index < SurfaceTriangles.Num(); ++Index)
			{
				const int32 TriangleID = SurfaceTriangles[Index];
				if (!Mesh->IsTriangle(TriangleID))
				{
					continue;
				}
				const UE::Geometry::FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
				bool bFolded = Mesh->GetTriArea(TriangleID) < UE_DOUBLE_KINDA_SMALL_NUMBER;
				for (int32 Corner = 0; Corner < 3 && !bFolded; ++Corner)
				{
					const FVector3d Edge = Mesh->GetVertex(Triangle[(Corner + 1) % 3]) - Mesh->GetVertex(Triangle[Corner]);
					bFolded = Edge.Dot(EdgesBefore[Index * 3 + Corner]) <= 0.0;
				}
				NumFolded += bFolded ? 1 : 0;
			}
			if (NumFolded > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InsetFolded",
					"{0}: Inset Amount {1} is too wide for this shape: {2} of its {3} inset faces collapsed or turned over. Use an amount below half the narrowest part of the shape."),
					PathToMeshInputText(InputIndex), FText::AsNumber(InsetValue), FText::AsNumber(NumFolded), FText::AsNumber(SurfaceTriangles.Num())), Context);
			}

			// The inset moved the surface's vertices inward and made new ones. A vertex still at a place the surface
			// had a vertex before keeps that vertex's plane position; any other is read from where it is now.
			PlanePositions.SetNumZeroed(Mesh->MaxVertexID());
			bFarSide.SetNumZeroed(Mesh->MaxVertexID());
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FVector3d Position = Mesh->GetVertex(VertexID);
				const bool bNew = VertexID >= MaxBefore;
				if (!bNew && Position == PositionsBefore[VertexID])
				{
					continue;
				}
				if (bNew)
				{
					bFarSide[VertexID] = bExtruded;
				}
				const int32* Before = SurfaceVertexAt.Find(Position);
				PlanePositions[VertexID] = Before ? PlanePositions[*Before] : PlaneFrame.ToPlaneUV(WorldOf(VertexID));
			}
		}

		// ── Which part of the source outlines each vertex belongs to ──────────
		const bool bShapeHasPoints = Sources[0].PointData != nullptr;
		const bool bNeedMatches = (bWantVertexData && bShapeHasPoints)
			|| (Settings->bOutputHoleSelector && !Cutters.IsEmpty()) || Settings->bOutputPathVertSelector;
		TArray<FPathToMeshMatch> Matches;
		if (bNeedMatches)
		{
			Matches.SetNum(Mesh->MaxVertexID());
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				Matches[VertexID] = MatchPathToMeshSource(Sources, PlanePositions[VertexID]);
			}
		}

		// ── Vertex data ───────────────────────────────────────────────────────
		if (bWantVertexData && bShapeHasPoints)
		{
			// A vertex nearest a hole path that lacks the value takes it from the shape's own path instead.
			auto MatchWithValues = [&](int32 VertexID, TFunctionRef<bool(const FPathToMeshSource&)> HasValues)
			{
				const FPathToMeshMatch& Match = Matches[VertexID];
				return HasValues(Sources[Match.Source]) ? Match : MatchPathToMeshSource(Sources, PlanePositions[VertexID], /*OnlySource=*/0);
			};

			if (Settings->bWriteVertexColor)
			{
				for (FPathToMeshSource& Source : Sources)
				{
					if (Source.PointData && !ReadPathToMeshPointValues<FVector4>(Source.PointData, Settings->VertexColorSource, Source.Colors))
					{
						Source.Colors.Reset();
						PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoColorSource",
							"{0}: Vertex Color Source '{1}' is not on this input or does not convert to a Vector4, so {2}."),
							PathToMeshInputText(Source.InputIndex), FText::FromString(Settings->VertexColorSource.GetDisplayText().ToString()),
							Source.bHole ? LOCTEXT("NoColorHole", "vertices along this hole take the shape's colors")
								: LOCTEXT("NoColorShape", "no vertex colors were written for it")), Context);
					}
				}
				if (!Sources[0].Colors.IsEmpty())
				{
					Mesh->EnableAttributes();
					Mesh->Attributes()->EnablePrimaryColors();
					UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh->Attributes()->PrimaryColors();
					Colors->ClearElements();
					TArray<int32> ElementOf;
					ElementOf.Init(INDEX_NONE, Mesh->MaxVertexID());
					for (const int32 VertexID : Mesh->VertexIndicesItr())
					{
						const FPathToMeshMatch Match = MatchWithValues(VertexID, [](const FPathToMeshSource& Source) { return !Source.Colors.IsEmpty(); });
						const FPathToMeshSource& Source = Sources[Match.Source];
						const FVector4 Color = FMath::Lerp(Source.Colors[Match.A], Source.Colors[Match.B], Match.T);
						ElementOf[VertexID] = Colors->AppendElement(FVector4f(Color));
					}
					for (const int32 TriangleID : Mesh->TriangleIndicesItr())
					{
						const UE::Geometry::FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
						Colors->SetTriangle(TriangleID, UE::Geometry::FIndex3i(ElementOf[Triangle.A], ElementOf[Triangle.B], ElementOf[Triangle.C]));
					}
				}
			}

			TArray<FName> WeightNames;
			for (const FName WeightName : Settings->VertexWeightAttributes)
			{
				if (WeightName.IsNone() || WeightNames.Contains(WeightName))
				{
					continue;
				}
				FPCGAttributePropertyInputSelector Selector;
				Selector.SetAttributeName(WeightName);
				bool bShapeHasIt = false;
				for (FPathToMeshSource& Source : Sources)
				{
					TArray<double>& Values = Source.Weights.Emplace_GetRef();
					if (!Source.PointData || !ReadPathToMeshPointValues<double>(Source.PointData, Selector, Values))
					{
						Values.Reset();
						if (!Source.bHole)
						{
							PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoWeightSource",
								"{0}: Vertex Weight Attributes names '{1}', which is not a numeric point attribute on this input, so no weight map of that name was written for it."),
								PathToMeshInputText(Source.InputIndex), FText::FromName(WeightName)), Context);
						}
					}
					else if (!Source.bHole)
					{
						bShapeHasIt = true;
					}
				}
				if (bShapeHasIt)
				{
					WeightNames.Add(WeightName);
				}
				else
				{
					for (FPathToMeshSource& Source : Sources) { Source.Weights.Pop(); }
				}
			}
			if (!WeightNames.IsEmpty())
			{
				Mesh->EnableAttributes();
				Mesh->Attributes()->SetNumWeightLayers(WeightNames.Num());
				for (int32 LayerIndex = 0; LayerIndex < WeightNames.Num(); ++LayerIndex)
				{
					UE::Geometry::FDynamicMeshWeightAttribute* Layer = Mesh->Attributes()->GetWeightLayer(LayerIndex);
					Layer->SetName(WeightNames[LayerIndex]);
					for (const int32 VertexID : Mesh->VertexIndicesItr())
					{
						const FPathToMeshMatch Match = MatchWithValues(VertexID,
							[LayerIndex](const FPathToMeshSource& Source) { return !Source.Weights[LayerIndex].IsEmpty(); });
						const TArray<double>& Values = Sources[Match.Source].Weights[LayerIndex];
						const float Value = static_cast<float>(FMath::Lerp(Values[Match.A], Values[Match.B], Match.T));
						Layer->SetValue(VertexID, &Value);
					}
				}
			}
		}

		// ── Selections, as element IDs of the finished mesh ───────────────────
		TArray<int32> HoleEdges;
		if (Settings->bOutputHoleSelector && !Cutters.IsEmpty())
		{
			for (const int32 EdgeID : Mesh->EdgeIndicesItr())
			{
				const UE::Geometry::FIndex2i Vertices = Mesh->GetEdgeV(EdgeID);
				const FPathToMeshMatch& A = Matches[Vertices.A];
				const FPathToMeshMatch& B = Matches[Vertices.B];
				// Both ends on the same hole path and on the same side of a solid (not an edge of the wall between).
				if (A.Source != B.Source || !Sources[A.Source].bHole || bFarSide[Vertices.A] != bFarSide[Vertices.B]
					|| A.Distance > OnOutlineTolerance || B.Distance > OnOutlineTolerance)
				{
					continue;
				}
				// And running along it: an edge that cuts a corner of the hole has its middle off the path.
				const FVector2d Middle = (PlanePositions[Vertices.A] + PlanePositions[Vertices.B]) * 0.5;
				if (MatchPathToMeshSource(Sources, Middle, A.Source).Distance <= OnOutlineTolerance)
				{
					HoleEdges.Add(EdgeID);
				}
			}
		}

		TArray<int32> PathVertices;
		if (Settings->bOutputPathVertSelector)
		{
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FPathToMeshMatch& Match = Matches[VertexID];
				if (Match.Source != 0 || bFarSide[VertexID] || Match.Distance > OnOutlineTolerance)
				{
					continue;
				}
				const FPathToMeshSource& Source = Sources[0];
				const FVector2d& Position = PlanePositions[VertexID];
				if (UE::Geometry::Distance(Position, Source.Points[Match.A]) <= OnOutlineTolerance
					|| UE::Geometry::Distance(Position, Source.Points[Match.B]) <= OnOutlineTolerance)
				{
					PathVertices.Add(VertexID);
				}
			}
		}

		// ── Output ────────────────────────────────────────────────────────────
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(MoveTemp(*Mesh));

		FPCGMetadataDomain* OutputDomain = OutputData->MutableMetadata()
			? OutputData->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (OutputDomain)
		{
			if (Settings->bCopyDataAttributes)
			{
				const FName Excluded = !Settings->bInputSplines && !Settings->bCopyClosedAttribute ? ClosedName : NAME_None;
				PCGUtilsDataDomain::CopyDataAttributes(Input.Data, *OutputDomain, {Excluded});
			}
			if (!MeshTransformName.IsNone())
			{
				PCGUtilsDataDomain::WriteValue<FTransform>(*OutputDomain, MeshTransformName, MeshFrame);
			}
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;

		auto EmitSelection = [&](const TArray<int32>& IDs, UE::Geometry::EGeometryElementType NativeType,
			EPCGUtilsDynMeshSelectionElementType WantedDomain, const FString& Tag)
		{
			UPCGDynamicMeshSelectionData* SelectionData = MakePathToMeshSelection(Context, OutputData, IDs, NativeType, WantedDomain);
			// Copies the input's tags, as the mesh does, then adds the one that says which selection this is.
			FPCGTaggedData& Selection = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Selection.Data = SelectionData;
			Selection.Pin = PCGDynMeshPathToMeshConstants::SelectionsPin;
			if (!Tag.IsEmpty())
			{
				Selection.Tags.Add(Tag);
			}
		};
		if (Settings->bOutputInsetSelector && bInset)
		{
			EmitSelection(InsetFaces, UE::Geometry::EGeometryElementType::Face, Settings->InsetSelectorDomain, Settings->InsetSelectorTag);
		}
		if (Settings->bOutputHoleSelector && !Cutters.IsEmpty())
		{
			EmitSelection(HoleEdges, UE::Geometry::EGeometryElementType::Edge, Settings->HoleSelectorDomain, Settings->HoleSelectorTag);
		}
		if (Settings->bOutputPathVertSelector)
		{
			EmitSelection(PathVertices, UE::Geometry::EGeometryElementType::Vertex, EPCGUtilsDynMeshSelectionElementType::Vertex, Settings->PathVertSelectorTag);
		}
	}

	for (const FGathered& HolePath : HolePaths)
	{
		if (!HolePath.bCutSomething)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("HoleCutNothing",
				"{0}: this hole path overlaps no shape (seen along each shape's plane normal), so it cut nothing."),
				PathToMeshInputText(HolePath.InputIndex)), Context);
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
