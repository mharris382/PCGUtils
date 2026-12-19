// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshSimplify.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Topology/PCGDynMeshDecimate.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGUtilsSettingsBase.h"
#include "UDynamicMesh.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshSimplify"

namespace PCGDynMeshSimplifyPrivate
{
	enum class EPreset : int32 { Simplify, Decimate };

	/** The Decimate mode that runs Mode, or unset for the Geometry Script simplifiers. */
	TOptional<EPCGUtilsDynMeshDecimateMode> GetDecimateMode(EPCGDynMeshSimplifyMode Mode)
	{
		switch (Mode)
		{
		case EPCGDynMeshSimplifyMode::Ratio: return EPCGUtilsDynMeshDecimateMode::Collapse;
		case EPCGDynMeshSimplifyMode::UnSubdivide: return EPCGUtilsDynMeshDecimateMode::UnSubdivide;
		case EPCGDynMeshSimplifyMode::PlanarAngle: return EPCGUtilsDynMeshDecimateMode::Planar;
		default: return {};
		}
	}

	FText SimplifyTitle() { return LOCTEXT("Title", "DynMesh | Simplify"); }
	FText DecimateTitle() { return LOCTEXT("DecimateTitle", "DynMesh | Decimate"); }
}

UPCGDynMeshSimplifySettings::UPCGDynMeshSimplifySettings()
	: Ratio(0.5, TEXT("DecimateRatio"))
	, bUseWeightMap(false, TEXT("UseWeightMap"))
	, WeightMapName(FName(TEXT("DecimateWeight")), TEXT("WeightMapName"))
	, WeightFactor(1.0, TEXT("WeightFactor"))
	, Iterations(1, TEXT("UnSubdivideIterations"))
	, AngleLimit(5.0, TEXT("PlanarAngleLimit"))
	, bAllBoundaries(false, TEXT("AllBoundaries"))
	, bDelimitMaterial(true, TEXT("DelimitMaterial"))
	, bDelimitPolygroup(false, TEXT("DelimitPolygroup"))
	, bDelimitUVSeams(true, TEXT("DelimitUVSeams"))
	, bDelimitNormalSeams(false, TEXT("DelimitNormalSeams"))
{
}

#if WITH_EDITOR
FText UPCGDynMeshSimplifySettings::GetDefaultNodeTitle() const
{
	using namespace PCGDynMeshSimplifyPrivate;
	return Mode == EPCGDynMeshSimplifyMode::Ratio ? DecimateTitle() : SimplifyTitle();
}

FString UPCGDynMeshSimplifySettings::GetAdditionalTitleInformation() const
{
	const FString Name = PCGUtilsDynMeshSimplify::ModeText(Mode).ToString();
	auto WithValue = [&Name](const FString& Value) { return FString::Printf(TEXT("%s %s"), *Name, *Value); };
	switch (Mode)
	{
	case EPCGDynMeshSimplifyMode::TriangleCount: return WithValue(FString::FromInt(TargetTriangleCount));
	case EPCGDynMeshSimplifyMode::VertexCount: return WithValue(FString::FromInt(TargetVertexCount));
	case EPCGDynMeshSimplifyMode::Tolerance: return WithValue(FString::SanitizeFloat(GeometricTolerance, 0));
	case EPCGDynMeshSimplifyMode::EdgeLength:
	case EPCGDynMeshSimplifyMode::ClusterEdgeLength: return WithValue(FString::SanitizeFloat(TargetEdgeLength, 0));
	case EPCGDynMeshSimplifyMode::Ratio: return WithValue(Ratio.IsConstant() ? FString::SanitizeFloat(Ratio.Constant, 0) : TEXT("@Data"));
	case EPCGDynMeshSimplifyMode::UnSubdivide: return WithValue(Iterations.IsConstant() ? FString::Printf(TEXT("x%d"), Iterations.Constant) : TEXT("@Data"));
	case EPCGDynMeshSimplifyMode::PlanarAngle:
		return TEXT("Planar ") + (AngleLimit.IsConstant() ? FString::SanitizeFloat(AngleLimit.Constant, 0) + TEXT(" deg") : FString(TEXT("@Data")));
	default: return Name;
	}
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshSimplifySettings::GetPreconfiguredInfo() const
{
	using namespace PCGDynMeshSimplifyPrivate;
	// Each entry's hints hold the words of the Geometry Script functions the node runs.
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{static_cast<int32>(EPreset::Simplify), SimplifyTitle(),
			LOCTEXT("SimplifyTip", "Reduces triangles. Mode picks how: flat regions, a target count, a ratio, a tolerance, an edge length, PolyGroup borders or Un-Subdivide."),
			LOCTEXT("SimplifyHints", "Apply Simplify To Planar Coplanar Flat PolyGroup Topology Triangle Count Vertex Count Tolerance Edge Length Cluster target")},
		{static_cast<int32>(EPreset::Decimate), DecimateTitle(),
			LOCTEXT("DecimateTip", "DynMesh | Simplify set to Ratio: keeps a fraction of the triangles. Every other mode is on the same node."),
			LOCTEXT("DecimateHints", "Apply Simplify To Triangle Count percent fraction")},
	});
}

FText UPCGDynMeshSimplifySettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Reduces a mesh's triangles. Planar merges flat regions without changing the shape; Planar (Angle Limit) also "
		"merges nearly flat ones and can keep material, PolyGroup, UV and normal borders. Ratio, Triangle Count, Vertex "
		"Count, Tolerance and Edge Length collapse edges to a target. Polygroup Topology keeps only PolyGroup borders, "
		"Cluster Edge Length is fast and rough, and Un-Subdivide reverses grid subdivision. A DynMesh Selection or "
		"Selector limits which triangles change.");
}

EPCGChangeType UPCGDynMeshSimplifySettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	// Mode, and switching a setting between Constant and @Data, decide whether the main pin accepts Builders.
	return Super::GetChangeTypeForProperty(PropertyChangedEvent) | EPCGChangeType::Structural;
}
#endif

void UPCGDynMeshSimplifySettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (PreconfiguredInfo.PreconfiguredIndex == static_cast<int32>(PCGDynMeshSimplifyPrivate::EPreset::Decimate))
	{
		Mode = EPCGDynMeshSimplifyMode::Ratio;
	}
}

bool UPCGDynMeshSimplifySettings::GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const
{
	if (!PCGDynMeshSimplifyPrivate::GetDecimateMode(Mode))
	{
		return Super::GetRequiredSelectionDomain(OutElementType);
	}
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

bool UPCGDynMeshSimplifySettings::SupportsDeferredBuilderProcessing() const
{
	switch (Mode)
	{
	case EPCGDynMeshSimplifyMode::Ratio:
		return Ratio.IsConstant() && bUseWeightMap.IsConstant() && WeightMapName.IsConstant() && WeightFactor.IsConstant();
	case EPCGDynMeshSimplifyMode::UnSubdivide:
		return Iterations.IsConstant();
	case EPCGDynMeshSimplifyMode::PlanarAngle:
		return AngleLimit.IsConstant() && bAllBoundaries.IsConstant() && bDelimitMaterial.IsConstant()
			&& bDelimitPolygroup.IsConstant() && bDelimitUVSeams.IsConstant() && bDelimitNormalSeams.IsConstant();
	default:
		return true;
	}
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation>
UPCGDynMeshSimplifySettings::CreateProcessOperation(FPCGContext*) const
{
	TSharedPtr<FPCGUtilsDynMeshSimplifyOperation> Operation = MakeShared<FPCGUtilsDynMeshSimplifyOperation>();
	Operation->Mode = Mode;
	Operation->PlanarOptions = PlanarOptions;
	Operation->PolygroupOptions = PolygroupOptions;
	Operation->GroupLayer = GroupLayer;
	Operation->TargetTriangleCount = TargetTriangleCount;
	Operation->TargetVertexCount = TargetVertexCount;
	Operation->GeometricTolerance = GeometricTolerance;
	Operation->TargetEdgeLength = TargetEdgeLength;
	Operation->SimplifyOptions = SimplifyOptions;
	Operation->ClusterOptions = ClusterOptions;
	if (const TOptional<EPCGUtilsDynMeshDecimateMode> DecimateMode = PCGDynMeshSimplifyPrivate::GetDecimateMode(Mode))
	{
		TSharedPtr<FPCGUtilsDynMeshDecimateOperation> Decimate = MakeShared<FPCGUtilsDynMeshDecimateOperation>();
		Decimate->Mode = *DecimateMode;
		Decimate->Ratio = Ratio;
		Decimate->bUseWeightMap = bUseWeightMap;
		Decimate->WeightMapName = WeightMapName;
		Decimate->WeightFactor = WeightFactor;
		Decimate->CollapseOptions = SimplifyOptions;
		Decimate->Iterations = Iterations;
		Decimate->AngleLimit = AngleLimit;
		Decimate->bAllBoundaries = bAllBoundaries;
		Decimate->bDelimitMaterial = bDelimitMaterial;
		Decimate->bDelimitPolygroup = bDelimitPolygroup;
		Decimate->bDelimitUVSeams = bDelimitUVSeams;
		Decimate->bDelimitNormalSeams = bDelimitNormalSeams;
		Operation->Decimate = Decimate;
	}
	return Operation;
}

FPCGElementPtr UPCGDynMeshSimplifySettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshSimplifyElement>();
}

FPCGDynMeshSimplifyParameters FPCGUtilsDynMeshSimplifyOperation::ToParameters() const
{
	FPCGDynMeshSimplifyParameters Parameters;
	Parameters.Mode = Mode;
	Parameters.PlanarOptions = PlanarOptions;
	Parameters.PolygroupOptions = PolygroupOptions;
	Parameters.GroupLayer = GroupLayer;
	Parameters.TargetTriangleCount = TargetTriangleCount;
	Parameters.TargetVertexCount = TargetVertexCount;
	Parameters.GeometricTolerance = GeometricTolerance;
	Parameters.TargetEdgeLength = TargetEdgeLength;
	Parameters.SimplifyOptions = SimplifyOptions;
	Parameters.ClusterOptions = ClusterOptions;
	return Parameters;
}

bool FPCGUtilsDynMeshSimplifyOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	if (Decimate)
	{
		return Decimate->Execute(Invocation, OutOutcome);
	}
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	TOptional<TSet<int32>> SelectedTriangles;
	UDynamicMesh* Target = FPCGUtilsMeshTargetFunctions::ResolveInPlaceTarget(Invocation, SelectedTriangles);
	if (!Target)
	{
		return false;
	}
	if ((!SelectedTriangles || !SelectedTriangles->IsEmpty()) &&
		!PCGUtilsDynMeshSimplify::ApplySimplify(Target, ToParameters(), /*bSuppressAutoCompact=*/false, SelectedTriangles.GetPtrOrNull()))
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("SelectionNotSimplified",
			"DynMesh | Simplify: the selected faces were left unchanged. {0} mode could not rebuild them without opening a hole along the selection's border."),
			PCGUtilsDynMeshSimplify::ModeText(Mode)), Invocation.Context);
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
