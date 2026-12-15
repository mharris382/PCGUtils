// Copyright Max Harris

#include "Elements/PCGSelectorByPlane.h"

#include "Data/PCGBasePointData.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"


#define LOCTEXT_NAMESPACE "PCGSelectorByPlane"

UPCGSelectorByPlaneSettings::UPCGSelectorByPlaneSettings()
{
	// Edges, as the segment between their two vertices: the exact test, and what the angle is read from.
	SelectorDomain = EPCGUtilsSelectorDomain::MeshEdges;
	MeshEdgePoints = EPCGUtilsDynMeshEdgePoints::Vertices;
	MeshTrianglePoints = EPCGUtilsDynMeshTrianglePoints::Vertices;
}

#if WITH_EDITOR
FText UPCGSelectorByPlaneSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Selector | By Plane");
}

FText UPCGSelectorByPlaneSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects what meets a plane. Thickness above 0 adds a second, parallel plane and tests the slab between the two; "
		"Slide moves the slab across the plane. The plane is Origin and Normal, or every point on the Planes pin (through "
		"the point, facing along its Z axis; an element that meets any of them is selected). Compare Angle keeps only mesh "
		"edges or triangles that meet the plane within Min Angle to Max Angle. Domain starts on Mesh (edges); Mesh (tris), "
		"GC Bones and Voxels are tested by what stands for them, and Mesh (verts) by position. Invert selects everything else.");
}
#endif

UPCGUtilsPointSelectorData* UPCGSelectorByPlaneSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	auto Fail = [InContext](const FText& Message)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ErrorPrefix", "Selector | By Plane: {0}"), Message), InContext);
		return nullptr;
	};

	if (Thickness < 0.0)
	{
		return Fail(FText::Format(LOCTEXT("NegativeThickness", "Thickness is {0}; it must be 0 or more."), FText::AsNumber(Thickness)));
	}
	if (Thickness > 0.0 && (Slide < -1.0 || Slide > 1.0))
	{
		return Fail(FText::Format(LOCTEXT("SlideRange", "Slide is {0}; it must be from -1 to 1."), FText::AsNumber(Slide)));
	}
	if (Tolerance < 0.0)
	{
		return Fail(FText::Format(LOCTEXT("NegativeTolerance", "Tolerance is {0}; it must be 0 or more."), FText::AsNumber(Tolerance)));
	}
	if (bCompareAngle)
	{
		if (MinAngle < 0.0 || MinAngle > 90.0)
		{
			return Fail(FText::Format(LOCTEXT("MinAngleRange", "Min Angle is {0}; it must be from 0 to 90."), FText::AsNumber(MinAngle)));
		}
		if (MaxAngle < 0.0 || MaxAngle > 90.0)
		{
			return Fail(FText::Format(LOCTEXT("MaxAngleRange", "Max Angle is {0}; it must be from 0 to 90."), FText::AsNumber(MaxAngle)));
		}
		if (MinAngle > MaxAngle)
		{
			return Fail(FText::Format(LOCTEXT("AngleOrder", "Min Angle is {0} and Max Angle is {1}; Min Angle must not be above Max Angle."),
				FText::AsNumber(MinAngle), FText::AsNumber(MaxAngle)));
		}
		// The angle needs a direction, which only an edge's or a triangle's vertices give.
		switch (SelectorDomain)
		{
		case EPCGUtilsSelectorDomain::MeshVertices:
			return Fail(LOCTEXT("AngleVerts", "Compare Angle is on and Domain is Mesh (verts); a vertex has no angle to a plane. Use Mesh (edges) and let the consumer convert, or turn Compare Angle off."));
		case EPCGUtilsSelectorDomain::GCBones:
			return Fail(LOCTEXT("AngleBones", "Compare Angle is on and Domain is GC Bones; a bone has no angle to a plane. Turn Compare Angle off."));
		case EPCGUtilsSelectorDomain::Voxels:
			return Fail(LOCTEXT("AngleVoxels", "Compare Angle is on and Domain is Voxels; a voxel cell has no angle to a plane. Turn Compare Angle off."));
		case EPCGUtilsSelectorDomain::MeshEdges:
			if (MeshEdgePoints != EPCGUtilsDynMeshEdgePoints::Vertices)
			{
				return Fail(LOCTEXT("AngleEdgePoints", "Compare Angle is on and Edge Points is not Vertices; the angle is read from an edge's two vertices. Set Edge Points to Vertices."));
			}
			break;
		case EPCGUtilsSelectorDomain::MeshTriangles:
			if (MeshTrianglePoints != EPCGUtilsDynMeshTrianglePoints::Vertices)
			{
				return Fail(LOCTEXT("AngleTrianglePoints", "Compare Angle is on and Triangle Points is not Vertices; the angle is read from a triangle's three vertices. Set Triangle Points to Vertices."));
			}
			break;
		default:
			break;
		}
	}

	UPCGUtilsPlanePointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsPlanePointSelectorData>(InContext);
	Selector->Origin = Origin;
	Selector->Normal = Normal;
	Selector->Thickness = Thickness;
	Selector->Slide = Slide;
	Selector->Containment = Containment;
	Selector->bExcludeTouching = bExcludeTouching;
	Selector->Tolerance = Tolerance;
	Selector->bCompareAngle = bCompareAngle;
	Selector->MinAngle = MinAngle;
	Selector->MaxAngle = MaxAngle;

	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGSelectorByPlanePins::PlanesLabel);
	int32 NumPlanes = 0;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Inputs[Index].Data))
		{
			Selector->PlanePoints.Add(Points);
			// Folds the plane points into the selector's Crc.
			Selector->AddDataDependency(Points);
			NumPlanes += Points->GetNumPoints();
		}
		else if (Inputs[Index].Data)
		{
			return Fail(FText::Format(LOCTEXT("NotPoints", "Planes input {0} is {1}; the Planes pin takes point data only."),
				FText::AsNumber(Index), FText::FromString(Inputs[Index].Data->GetClass()->GetName())));
		}
	}
	if (!Inputs.IsEmpty() && NumPlanes == 0)
	{
		return Fail(FText::Format(LOCTEXT("NoPlanes", "the Planes pin has {0} data but 0 points, so there is no plane to test. Disconnect it to use Origin and Normal."),
			FText::AsNumber(Inputs.Num())));
	}
	if (Inputs.IsEmpty() && Normal.IsNearlyZero())
	{
		return Fail(LOCTEXT("ZeroNormal", "Normal is (0, 0, 0); it must have a direction."));
	}
	return Selector;
}

TArray<FPCGPinProperties> UPCGSelectorByPlaneSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Planes = Pins.Emplace_GetRef(PCGSelectorByPlanePins::PlanesLabel, EPCGDataType::Point, true, true);
#if WITH_EDITOR
	Planes.Tooltip = LOCTEXT("PlanesTooltip",
		"Optional. Points that each give a plane, in world space: through the point, facing along its Z axis. Replaces Origin and Normal. An element that meets any of them is selected.");
#endif
	return Pins;
}

#undef LOCTEXT_NAMESPACE
