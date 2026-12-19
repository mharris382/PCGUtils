// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshPlaneSlice.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "Operations/MeshPlaneCut.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshPlaneSlice"

namespace
{
	constexpr double PlaneSliceTolerance = UE_DOUBLE_KINDA_SMALL_NUMBER;

	/** The component index (0 X, 1 Y, 2 Z) and sign of an axis choice. */
	void PlaneSliceAxisIndexAndSign(EPCGUtilsDynMeshProjectAlignAxis Axis, int32& OutIndex, double& OutSign)
	{
		OutIndex = 2;
		OutSign = 1.0;
		switch (Axis)
		{
		case EPCGUtilsDynMeshProjectAlignAxis::X: OutIndex = 0; break;
		case EPCGUtilsDynMeshProjectAlignAxis::Y: OutIndex = 1; break;
		case EPCGUtilsDynMeshProjectAlignAxis::NegativeX: OutIndex = 0; OutSign = -1.0; break;
		case EPCGUtilsDynMeshProjectAlignAxis::NegativeY: OutIndex = 1; OutSign = -1.0; break;
		case EPCGUtilsDynMeshProjectAlignAxis::NegativeZ: OutIndex = 2; OutSign = -1.0; break;
		default: break;
		}
	}

	/** The chosen axis of a point's rotation, as a unit vector in the point's own space. */
	FVector PlaneSlicePointNormal(const FTransform& PointTransform, EPCGUtilsDynMeshProjectAlignAxis Axis)
	{
		int32 Index = 2;
		double Sign = 1.0;
		PlaneSliceAxisIndexAndSign(Axis, Index, Sign);
		const FQuat Rotation = PointTransform.GetRotation();
		const FVector Direction = Index == 0 ? Rotation.GetAxisX() : (Index == 1 ? Rotation.GetAxisY() : Rotation.GetAxisZ());
		return Direction * Sign;
	}

	/**
	 * A plane normal carried out of Frame (Frame maps its coordinates to the mesh's) by inverse transpose, so the plane
	 * stays the same set of points under a nonuniform scale. A zero scale on an axis drops that axis; if nothing is
	 * left the rotated normal is used.
	 */
	FVector PlaneSliceNormalOutOfFrame(const FTransform& Frame, const FVector& NormalInFrame)
	{
		const FVector Scaled = NormalInFrame * FTransform::GetSafeScaleReciprocal(Frame.GetScale3D());
		const FVector Normal = Frame.GetRotation().RotateVector(Scaled).GetSafeNormal();
		return Normal.IsNearlyZero() ? Frame.GetRotation().RotateVector(NormalInFrame).GetSafeNormal() : Normal;
	}

	FText PlaneSliceInputText(const FPCGUtilsDynMeshProcessInvocation& Invocation)
	{
		return FText::Format(LOCTEXT("InputPrefix", "DynMesh | Plane Slice (input {0})"), FText::AsNumber(Invocation.InputIndex));
	}

	/** Applies one plane to Target the way Keep, Edges Only and the options say. */
	void PlaneSliceApplyPlane(UDynamicMesh* Target, const FPCGUtilsDynMeshSlicePlane& Plane,
		const FPCGUtilsDynMeshPlaneSliceOperation& Operation)
	{
		const FTransform Frame(FRotationMatrix::MakeFromZ(Plane.Normal).ToQuat(), Plane.Origin);
		if (Operation.Keep != EPCGUtilsDynMeshPlaneSliceKeep::Both)
		{
			// One side removed: the engine call DynMesh | Planar Cut makes. It removes the side the normal points to.
			FGeometryScriptMeshPlaneCutOptions CutOptions;
			CutOptions.bFillHoles = Operation.Options.bFillHoles;
			CutOptions.HoleFillMaterialID = Operation.Options.HoleFillMaterialID;
			CutOptions.bFillSpans = Operation.Options.bFillSpans;
			CutOptions.UVWorldDimension = Operation.Options.UVWorldDimension;
			CutOptions.bFlipCutSide = Operation.Keep == EPCGUtilsDynMeshPlaneSliceKeep::PositiveSide;
			UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshPlaneCut(Target, Frame, CutOptions);
			return;
		}
		if (Operation.bEdgesOnly)
		{
			Target->EditMesh([&Plane](UE::Geometry::FDynamicMesh3& Mesh)
			{
				UE::Geometry::FMeshPlaneCut Cut(&Mesh, Plane.Origin, Plane.Normal);
				Cut.SplitEdgesOnly(/*bAssignNewGroups=*/false, /*OptionalTriangleSelection=*/nullptr);
			}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
			return;
		}
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshPlaneSlice(Target, Frame, Operation.Options);
	}

	/** Every face gets the number of planes its centre is on the positive side of. */
	void PlaneSliceWriteSlabs(UPCGDynamicMeshData* MeshData, const TArray<FPCGUtilsDynMeshSlicePlane>& Planes, FName LayerName)
	{
		UDynamicMesh* Target = MeshData ? MeshData->GetMutableDynamicMesh() : nullptr;
		if (!Target || LayerName.IsNone()) { return; }
		Target->EditMesh([&Planes, LayerName](UE::Geometry::FDynamicMesh3& Mesh)
		{
			UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = PCGUtilsDynMeshRegionLayers::FindOrAddLayer(Mesh, LayerName);
			if (!Layer) { return; }
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				const FVector Centre = Mesh.GetTriCentroid(TriangleID);
				int32 Slab = 0;
				for (const FPCGUtilsDynMeshSlicePlane& Plane : Planes)
				{
					Slab += (Centre - Plane.Origin).Dot(Plane.Normal) > 0.0 ? 1 : 0;
				}
				Layer->SetValue(TriangleID, Slab);
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	}
}

#if WITH_EDITOR
FText UPCGDynMeshPlaneSliceSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Plane Slice");
}

FText UPCGDynMeshPlaneSliceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Cuts a DynMesh along one or more planes and keeps both sides (Geometry Script's Apply Mesh Plane Slice), like "
		"Blender's Bisect. Plane Source: one plane (typed in Space, or Bounds Relative), evenly spaced planes along an "
		"axis (by count or spacing, fitted to the bounds), or one plane per point on the Slice Points pin (N to N: point "
		"data i slices mesh i; N to 1: one point data slices every mesh). Gap Width opens a gap, Fill Holes caps the cut, "
		"Keep removes one side instead (a plane cut), and Edges Only just inserts edges and leaves the mesh connected. "
		"Planes are applied in order. A DynMesh Selection or connected Selector slices only that triangle region: the "
		"engine's plane cut cannot be limited to chosen triangles, so the region is extracted, sliced and welded back "
		"into the untouched mesh.");
}

FString UPCGDynMeshPlaneSliceSettings::GetAdditionalTitleInformation() const
{
	// The default (one plane) says nothing the title does not.
	return PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane
		? FString()
		: StaticEnum<EPCGUtilsDynMeshPlaneSliceSource>()->GetDisplayNameTextByValue(static_cast<int64>(PlaneSource)).ToString();
}

EPCGChangeType UPCGDynMeshPlaneSliceSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPlaneSliceSettings, PlaneSource) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPlaneSliceSettings, PointMatching))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

bool UPCGDynMeshPlaneSliceSettings::GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const
{
	// The sliced region is a set of triangles.
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

TArray<FPCGPinProperties> UPCGDynMeshPlaneSliceSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	if (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points)
	{
		// A required dependency: after the mutated input, before the optional Selector.
		const int32 SelectorIndex = Pins.IndexOfByPredicate([](const FPCGPinProperties& Pin)
		{
			return Pin.Label == PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		});
		const int32 DependencyIndex = SelectorIndex == INDEX_NONE ? Pins.Num() : SelectorIndex;
		Pins.Insert(FPCGPinProperties(PCGDynMeshPlaneSliceConstants::SlicePointsInputPin, EPCGDataType::Point, true, true,
			LOCTEXT("SlicePointsPin", "One slicing plane per point: the point's position is the plane origin and the Point Normal Axis of its rotation is the plane normal. Point Matching pairs the point data with the mesh inputs.")),
			DependencyIndex);
		Pins[DependencyIndex].SetRequiredPin();
	}
	return Pins;
}

FPCGElementPtr UPCGDynMeshPlaneSliceSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshPlaneSliceElement>();
}

bool UPCGDynMeshPlaneSliceSettings::SupportsDeferredBuilderProcessing() const
{
	return !(PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points && PointMatching == EPCGUtilsDynMeshPlaneSlicePointMatching::NToN);
}

bool UPCGDynMeshPlaneSliceSettings::GatherDeferredBuilderDependencies(FPCGContext* InContext, TArray<const UPCGData*>& OutDependencies) const
{
	if (InContext && PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points)
	{
		for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGDynMeshPlaneSliceConstants::SlicePointsInputPin))
		{
			if (Input.Data) { OutDependencies.Add(Input.Data); }
		}
	}
	return true;
}

bool UPCGDynMeshPlaneSliceSettings::ValidatePointMatching(EPCGUtilsDynMeshPlaneSlicePointMatching Matching,
	int32 NumPointData, int32 NumMeshInputs, FText& OutError)
{
	if (Matching == EPCGUtilsDynMeshPlaneSlicePointMatching::NToOne)
	{
		if (NumPointData != 1)
		{
			OutError = FText::Format(LOCTEXT("NToOneCount",
				"DynMesh | Plane Slice: Point Matching is N to 1, which takes exactly one point data on Slice Points; received {0}."),
				FText::AsNumber(NumPointData));
			return false;
		}
		return true;
	}
	if (NumPointData != NumMeshInputs)
	{
		OutError = FText::Format(LOCTEXT("NToNCount",
			"DynMesh | Plane Slice: Point Matching is N to N, which takes one point data per mesh input; Slice Points has {0} point data and In has {1} mesh inputs."),
			FText::AsNumber(NumPointData), FText::AsNumber(NumMeshInputs));
		return false;
	}
	return true;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshPlaneSliceSettings::CreateProcessOperation(FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshPlaneSliceOperation> Operation = MakeShared<FPCGUtilsDynMeshPlaneSliceOperation>();
	Operation->PlaneSource = PlaneSource;
	Operation->PlanePlacement = PlanePlacement;
	Operation->SlicePlane = SlicePlane;
	Operation->Space = Space;
	Operation->PlaneAxis = PlaneAxis;
	Operation->PlaneAnchor = PlaneAnchor;
	Operation->PlaneAnchorValue = PlaneAnchorValue;
	Operation->PlaneOffset = PlaneOffset;
	Operation->Distribution = Distribution;
	Operation->SliceCount = SliceCount;
	Operation->bFitBounds = bFitBounds;
	Operation->Spacing = Spacing;
	Operation->StartOffset = StartOffset;
	Operation->EndOffset = EndOffset;
	Operation->PointMatching = PointMatching;
	Operation->Keep = Keep;
	Operation->bEdgesOnly = bEdgesOnly;
	Operation->Options = Options;
	Operation->bWriteSlabPolyGroups = bWriteSlabPolyGroups;
	Operation->SlabPolyGroupLayerName = SlabPolyGroupLayerName;
	Operation->MaxSlices = MaxSlices;
	Operation->bConvertWorldToLocal = bConvertWorldToLocal;

	if (bWriteSlabPolyGroups && SlabPolyGroupLayerName.IsNone())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("SlabLayerNone",
			"DynMesh | Plane Slice: Write Slab PolyGroups is on but Slab PolyGroup Layer Name is None; no slab numbers are written."), InContext);
	}

	if (PlaneSource != EPCGUtilsDynMeshPlaneSliceSource::Points || !InContext)
	{
		return Operation;
	}

	// The pairing is resolved here, once, before any input runs: each (possibly parallel) input then only reads its list.
	const TArray<FPCGTaggedData> PointInputs = InContext->InputData.GetInputsByPin(PCGDynMeshPlaneSliceConstants::SlicePointsInputPin);
	int32 NumMeshInputs = 0;
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(GetMainInputPinLabel()))
	{
		// Counted as the process base numbers its inputs: everything on the main pin that is not a Builder.
		NumMeshInputs += !Input.Data || !Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>() ? 1 : 0;
	}

	FText MatchingError;
	// With no mesh input (Builders only) nothing is paired by order, so N to N has nothing to check.
	const bool bCheckMatching = PointMatching == EPCGUtilsDynMeshPlaneSlicePointMatching::NToOne || NumMeshInputs > 0;
	if (bCheckMatching && !ValidatePointMatching(PointMatching, PointInputs.Num(), NumMeshInputs, MatchingError))
	{
		PCGLog::LogErrorOnGraph(MatchingError, InContext);
		Operation->bIsValid = false;
		return Operation;
	}

	Operation->PointPlaneSets.SetNum(PointInputs.Num());
	for (int32 DataIndex = 0; DataIndex < PointInputs.Num(); ++DataIndex)
	{
		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(PointInputs[DataIndex].Data);
		if (!PointData)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotPointData",
				"DynMesh | Plane Slice: Slice Points data {0} is {1}; it must be point data."),
				FText::AsNumber(DataIndex),
				PointInputs[DataIndex].Data ? FText::FromString(PointInputs[DataIndex].Data->GetClass()->GetName()) : LOCTEXT("NullData", "null")), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		if (PointData->GetNumPoints() > MaxSlices)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PointSliceLimit",
				"DynMesh | Plane Slice: Slice Points data {0} has {1} points, more than Max Slices ({2})."),
				FText::AsNumber(DataIndex), FText::AsNumber(PointData->GetNumPoints()), FText::AsNumber(MaxSlices)), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		TArray<FPCGUtilsDynMeshSlicePlane>& Planes = Operation->PointPlaneSets[DataIndex];
		Planes.Reserve(PointData->GetNumPoints());
		for (const FTransform& Transform : PointData->GetConstTransformValueRange())
		{
			if (Transform.ContainsNaN())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PointTransformNaN",
					"DynMesh | Plane Slice: Slice Points data {0}, point {1} has a non-finite transform."),
					FText::AsNumber(DataIndex), FText::AsNumber(Planes.Num())), InContext);
				Operation->bIsValid = false;
				return Operation;
			}
			FPCGUtilsDynMeshSlicePlane& Plane = Planes.AddDefaulted_GetRef();
			Plane.Origin = Transform.GetLocation();
			Plane.Normal = PlaneSlicePointNormal(Transform, PointNormalAxis);
		}
	}
	return Operation;
}

bool FPCGUtilsDynMeshPlaneSliceOperation::ResolvePlanes(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	const UE::Geometry::FDynamicMesh3& BoundsMesh, TArray<FPCGUtilsDynMeshSlicePlane>& OutPlanes) const
{
	OutPlanes.Reset();
	const FPCGContext* Context = Invocation.Context;

	if (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points)
	{
		const int32 SetIndex = PointMatching == EPCGUtilsDynMeshPlaneSlicePointMatching::NToOne ? 0 : Invocation.InputIndex;
		if (!PointPlaneSets.IsValidIndex(SetIndex))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoPointSet",
				"{0}: no Slice Points data at index {1}; Slice Points holds {2} point data. The input was left unchanged."),
				PlaneSliceInputText(Invocation), FText::AsNumber(SetIndex), FText::AsNumber(PointPlaneSets.Num())), Context);
			return false;
		}
		// Points are in world space; the mesh is in its target actor's space.
		const FTransform Actor = Invocation.Context
			? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, bConvertWorldToLocal)
			: FTransform::Identity;
		const TArray<FPCGUtilsDynMeshSlicePlane>& PointPlanes = PointPlaneSets[SetIndex];
		OutPlanes.Reserve(PointPlanes.Num());
		for (int32 PointIndex = 0; PointIndex < PointPlanes.Num(); ++PointIndex)
		{
			FPCGUtilsDynMeshSlicePlane Plane;
			Plane.Origin = Actor.InverseTransformPosition(PointPlanes[PointIndex].Origin);
			// A normal goes into the actor's space by the transpose of the actor's matrix.
			Plane.Normal = (Actor.GetScale3D() * Actor.GetRotation().UnrotateVector(PointPlanes[PointIndex].Normal)).GetSafeNormal();
			if (Plane.Normal.IsNearlyZero())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PointNormalDegenerate",
					"{0}: Slice Points data {1}, point {2} gives no plane normal in the mesh's space (the target actor's transform has a zero scale across it). The input was left unchanged."),
					PlaneSliceInputText(Invocation), FText::AsNumber(SetIndex), FText::AsNumber(PointIndex)), Context);
				OutPlanes.Reset();
				return false;
			}
			OutPlanes.Add(Plane);
		}
	}
	else
	{
		const FTransform SpaceFrame = Invocation.ResolveSpaceFrame(Space, &BoundsMesh);
		int32 Axis = 2;
		double Sign = 1.0;
		PlaneSliceAxisIndexAndSign(PlaneAxis, Axis, Sign);
		FVector NormalInSpace = FVector::ZeroVector;
		NormalInSpace[Axis] = Sign;

		if (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::Explicit)
		{
			if (SlicePlane.ContainsNaN())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SlicePlaneNaN",
					"{0}: Slice Plane is not finite ({1}). The input was left unchanged."),
					PlaneSliceInputText(Invocation), FText::FromString(SlicePlane.ToString())), Context);
				return false;
			}
			FPCGUtilsDynMeshSlicePlane& Plane = OutPlanes.AddDefaulted_GetRef();
			Plane.Origin = SpaceFrame.TransformPosition(SlicePlane.GetLocation());
			Plane.Normal = PlaneSliceNormalOutOfFrame(SpaceFrame, SlicePlane.GetRotation().GetAxisZ());
		}
		else
		{
			const FBox Box = PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(BoundsMesh, SpaceFrame);
			const FVector NormalInMesh = PCGUtilsDynMeshSpaceHelpers::AxisNormalOutOfFrame(SpaceFrame, NormalInSpace);
			// Coordinates along the axis, in Space.
			TArray<double> Coordinates;

			if (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane)
			{
				if (!FMath::IsFinite(PlaneOffset))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PlaneOffsetNaN",
						"{0}: Plane Offset is {1}; it must be a finite number. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::FromString(LexToString(PlaneOffset))), Context);
					return false;
				}
				if (PlaneAnchor == EPCGUtilsJustifyFrom::Custom && !FMath::IsFinite(PlaneAnchorValue))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PlaneAnchorValueNaN",
						"{0}: Plane Anchor Value is {1} with Plane Anchor Custom; it must be a finite number. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::FromString(LexToString(PlaneAnchorValue))), Context);
					return false;
				}
				// An empty box puts the plane through the Space origin; the anchor rule is DynMesh | Mirror's.
				const double Coordinate = PCGUtilsDynMeshSpaceHelpers::BoundsAnchorCoordinate(Box, Axis, PlaneAnchor, PlaneAnchorValue);
				Coordinates.Add(Coordinate + Sign * PlaneOffset);
			}
			else
			{
				if (!FMath::IsFinite(StartOffset))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("StartOffsetNaN",
						"{0}: Start Offset is {1}; it must be a finite number. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::FromString(LexToString(StartOffset))), Context);
					return false;
				}
				if (!FMath::IsFinite(EndOffset))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EndOffsetNaN",
						"{0}: End Offset is {1}; it must be a finite number. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::FromString(LexToString(EndOffset))), Context);
					return false;
				}
				const bool bCount = Distribution == EPCGUtilsDynMeshPlaneSliceDistribution::Count;
				if (bCount && SliceCount < 0)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SliceCountNegative",
						"{0}: Slice Count is {1}; it must be 0 or more. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::AsNumber(SliceCount)), Context);
					return false;
				}
				const bool bUsesSpacing = !bCount || !bFitBounds;
				if (bUsesSpacing && (!FMath::IsFinite(Spacing) || Spacing <= PlaneSliceTolerance))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SpacingNotPositive",
						"{0}: Spacing is {1}; it must be greater than zero. The input was left unchanged."),
						PlaneSliceInputText(Invocation), FText::FromString(LexToString(Spacing))), Context);
					return false;
				}

				// U runs along the signed axis: from the face the axis points away from to the one it points to.
				const double Start = Box.IsValid ? (Sign > 0.0 ? Box.Min[Axis] : -Box.Max[Axis]) + StartOffset : 0.0;
				const double End = Box.IsValid ? (Sign > 0.0 ? Box.Max[Axis] : -Box.Min[Axis]) - EndOffset : 0.0;
				const double Extent = End - Start;
				if (Box.IsValid && Extent > PlaneSliceTolerance)
				{
					// The plane count as a double first: a tiny Spacing must fail the limit, not overflow.
					double NumPlanes = 0.0;
					double Step = 0.0;
					if (bFitBounds)
					{
						const double Slabs = bCount ? static_cast<double>(SliceCount) + 1.0 : FMath::Max(1.0, FMath::RoundToDouble(Extent / Spacing));
						NumPlanes = Slabs - 1.0;
						Step = Extent / Slabs;
					}
					else
					{
						NumPlanes = bCount ? static_cast<double>(SliceCount) : FMath::Max(0.0, FMath::FloorToDouble((Extent - PlaneSliceTolerance) / Spacing));
						Step = Spacing;
					}
					if (NumPlanes > static_cast<double>(MaxSlices))
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EvenSliceLimit",
							"{0}: Evenly Spaced resolved {1} planes, more than Max Slices ({2}). The input was left unchanged."),
							PlaneSliceInputText(Invocation), FText::AsNumber(NumPlanes), FText::AsNumber(MaxSlices)), Context);
						return false;
					}
					const int32 Num = static_cast<int32>(NumPlanes);
					Coordinates.Reserve(Num);
					for (int32 Index = 1; Index <= Num; ++Index)
					{
						Coordinates.Add(Sign * (Start + Step * Index));
					}
				}
			}

			const FVector Centre = Box.IsValid ? Box.GetCenter() : FVector::ZeroVector;
			OutPlanes.Reserve(Coordinates.Num());
			for (const double Coordinate : Coordinates)
			{
				FVector OriginInSpace = Centre;
				OriginInSpace[Axis] = Coordinate;
				FPCGUtilsDynMeshSlicePlane& Plane = OutPlanes.AddDefaulted_GetRef();
				Plane.Origin = SpaceFrame.TransformPosition(OriginInSpace);
				Plane.Normal = NormalInMesh;
			}
		}
	}

	if (OutPlanes.Num() > MaxSlices)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SliceLimit",
			"{0}: {1} planes resolved, more than Max Slices ({2}). The input was left unchanged."),
			PlaneSliceInputText(Invocation), FText::AsNumber(OutPlanes.Num()), FText::AsNumber(MaxSlices)), Context);
		OutPlanes.Reset();
		return false;
	}
	return true;
}

bool FPCGUtilsDynMeshPlaneSliceOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	if (!bIsValid)
	{
		// Already logged while the node ran: the input passes through unchanged.
		return true;
	}
	if (Keep == EPCGUtilsDynMeshPlaneSliceKeep::Both && !bEdgesOnly && (!FMath::IsFinite(Options.GapWidth) || Options.GapWidth < 0.f))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GapWidthNegative",
			"{0}: Gap Width is {1}; it must be 0 or more. The input was left unchanged."),
			PlaneSliceInputText(Invocation), FText::FromString(LexToString(Options.GapWidth))), Invocation.Context);
		return true;
	}

	const bool bWriteSlabs = bWriteSlabPolyGroups && !SlabPolyGroupLayerName.IsNone();
	if (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points)
	{
		// An empty point data slices nothing: the mesh passes through as it came in, selection included.
		const int32 SetIndex = PointMatching == EPCGUtilsDynMeshPlaneSlicePointMatching::NToOne ? 0 : Invocation.InputIndex;
		if (PointPlaneSets.IsValidIndex(SetIndex) && PointPlaneSets[SetIndex].IsEmpty())
		{
			if (bWriteSlabs) { PlaneSliceWriteSlabs(Invocation.MeshData, {}, SlabPolyGroupLayerName); }
			return true;
		}
	}

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(
		Invocation, EPCGUtilsMeshTargetPreparation::Region);
	if (!Handle.IsValid())
	{
		return false;
	}

	// In mesh coordinates, in the order applied: single plane; evenly spaced from the start; points in point order.
	TArray<FPCGUtilsDynMeshSlicePlane> Planes;
	if (!Handle.IsEmptySelectionNoOp())
	{
		UDynamicMesh* Target = Handle.GetTargetMesh();
		const UE::Geometry::FDynamicMesh3* TargetMesh = Target ? Target->GetMeshPtr() : nullptr;
		if (TargetMesh && ResolvePlanes(Invocation, *TargetMesh, Planes))
		{
			for (const FPCGUtilsDynMeshSlicePlane& Plane : Planes)
			{
				PlaneSliceApplyPlane(Target, Plane, *this);
			}
		}
		else
		{
			Planes.Reset();
		}
	}

	if (!FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle))
	{
		return false;
	}
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;

	if (bWriteSlabs)
	{
		// On the finished mesh, after a sliced region has been put back.
		PlaneSliceWriteSlabs(Invocation.MeshData, Planes, SlabPolyGroupLayerName);
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
