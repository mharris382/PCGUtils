// Copyright Max Harris

#include "Elements/PCGSelectorFromPoints.h"

#include "Data/PCGBasePointData.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectorFromPoints"

#if WITH_EDITOR
FName UPCGSelectorFromPointsSettings::GetDefaultNodeName() const
{
	switch (SelectorDomain)
	{
	case EPCGUtilsSelectorDomain::MeshVertices: return TEXT("SelectVerticesFromPoints");
	case EPCGUtilsSelectorDomain::MeshTriangles: return TEXT("SelectTrianglesFromPoints");
	case EPCGUtilsSelectorDomain::MeshEdges: return TEXT("SelectEdgesFromPoints");
	case EPCGUtilsSelectorDomain::GCBones: return TEXT("GCSelectFromPoints");
	case EPCGUtilsSelectorDomain::Voxels: return TEXT("VoxelSelectFromPoints");
	default: return TEXT("SelectorFromPoints");
	}
}

FText UPCGSelectorFromPointsSettings::GetUndecoratedNodeTitle() const
{
	switch (SelectorDomain)
	{
	case EPCGUtilsSelectorDomain::MeshVertices: return LOCTEXT("TitleVertices", "Select | Vertices From Points");
	case EPCGUtilsSelectorDomain::MeshTriangles: return LOCTEXT("TitleTriangles", "Select | Triangles From Points");
	case EPCGUtilsSelectorDomain::MeshEdges: return LOCTEXT("TitleEdges", "Select | Edges From Points");
	case EPCGUtilsSelectorDomain::GCBones: return LOCTEXT("TitleBones", "GC | Select | From Points");
	case EPCGUtilsSelectorDomain::Voxels: return LOCTEXT("TitleVoxels", "Voxel | Select | From Points");
	default: return LOCTEXT("Title", "Selector | From Points");
	}
}

EPCGSettingsType UPCGSelectorFromPointsSettings::GetType() const
{
	switch (SelectorDomain)
	{
	case EPCGUtilsSelectorDomain::MeshVertices:
	case EPCGUtilsSelectorDomain::MeshTriangles:
	case EPCGUtilsSelectorDomain::MeshEdges:
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshSelection);
	case EPCGUtilsSelectorDomain::GCBones:
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::GeometryCollectionSelection);
	case EPCGUtilsSelectorDomain::Voxels:
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
	default:
		return Super::GetType();
	}
}

FText UPCGSelectorFromPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Turns points back into a selection of the elements they stand for: mesh vertices, edges or triangles, GC bones or "
		"voxel cells. One point selects one element. Automatic finds elements by the ID attribute DynMesh | To Points or GC | "
		"Bones To Points wrote (converting between vertex and triangle IDs when needed) and falls back to position: each "
		"point selects the nearest element, and a voxel cell is selected when a point lies in it. The output is a Selector "
		"for any domain: wire it onto a Voxel, DynMesh or GC selector pin and the matching Selector | To node is inserted, or "
		"set Domain. No points selects nothing. Invert selects everything else.");
}

FString UPCGSelectorFromPointsSettings::GetAdditionalTitleInformation() const
{
	switch (FindBy)
	{
	case EPCGUtilsSelectorFromPointsMatch::ByID: return TEXT("By ID");
	case EPCGUtilsSelectorFromPointsMatch::ByPosition: return TEXT("By Position");
	default: return FString();
	}
}
#endif

TArray<FPCGPinProperties> UPCGSelectorFromPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Points = Pins.Emplace_GetRef(PCGSelectorFromPointsPins::PointsLabel, EPCGDataType::Point, true, true);
	Points.SetRequiredPin();
#if WITH_EDITOR
	Points.Tooltip = LOCTEXT("PointsTooltip", "Points standing for the elements to select, one point per element. Every data on the pin "
		"counts, and each is matched on its own: by an ID attribute when it carries one, by position otherwise.");
#endif
	return Pins;
}

UPCGUtilsPointSelectorData* UPCGSelectorFromPointsSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	if (!FMath::IsFinite(MaxDistance) || MaxDistance < 0.0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("BadMaxDistance", "Selector | From Points: Max Distance is {0}; expected 0 (no limit) or more."),
			FText::AsNumber(MaxDistance)), InContext);
		return nullptr;
	}

	UPCGUtilsFromPointsPointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsFromPointsPointSelectorData>(InContext);
	Selector->Match = FindBy;
	Selector->MaxDistance = MaxDistance;
	Selector->VertexIDAttribute = VertexIDAttribute;
	Selector->TriangleIDAttribute = TriangleIDAttribute;
	Selector->BoneIDAttribute = BoneIDAttribute;
	Selector->MeshIDAttribute = MeshIDAttribute;
	Selector->CollectionIDAttribute = CollectionIDAttribute;

	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGSelectorFromPointsPins::PointsLabel);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Inputs[Index].Data))
		{
			Selector->PointData.Add(Points);
			// Folds the points into the selector's Crc.
			Selector->AddDataDependency(Points);
		}
		else if (Inputs[Index].Data)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("NotPoints", "Selector | From Points: Points input {0} is {1}; the Points pin takes point data only."),
				FText::AsNumber(Index), FText::FromString(Inputs[Index].Data->GetClass()->GetName())), InContext);
			return nullptr;
		}
	}
	return Selector;
}

#undef LOCTEXT_NAMESPACE
