// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Selections/PCGDynMeshPolygroupSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshTopologyProcessBase"

bool FPCGUtilsDynMeshTopologyOperation::Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	UDynamicMesh* Target = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!Target) { return false; }
	const FGeometrySelection* Selection = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
	FGeometrySelection Result;
	Result.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	bool bSuccess = true;
	Target->EditMesh([&](FDynamicMesh3& Mesh)
	{
		TArray<int32> ResultTriangles;
		// Geometry Script commonly interprets an empty selection as "all". Here it always means no work.
		if (!Selection || !Selection->Selection.IsEmpty())
		{
			bSuccess = Apply(Mesh, Selection, ResultTriangles);
			if (!bSuccess) { return; }
		}
		for (int32 TriangleID : ResultTriangles)
		{
			if (Mesh.IsTriangle(TriangleID)) { Result.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
		}
		if (ResultOptions.bAssignPolygroup)
		{
			if (!Mesh.HasTriangleGroups()) { Mesh.EnableTriangleGroups(0); }
			const int32 GroupID = Result.Selection.IsEmpty() ? INDEX_NONE : Mesh.AllocateTriangleGroup();
			if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
			FDynamicMeshPolygroupAttribute* Layer = nullptr;
			for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				auto* Candidate = Mesh.Attributes()->GetPolygroupLayer(Index);
				if (Candidate->GetName() == ResultOptions.PolygroupName) { Layer = Candidate; break; }
			}
			if (!Layer)
			{
				const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
				Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
				Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
				Layer->SetName(ResultOptions.PolygroupName);
			}
			// A reused name replaces the region, even when this execution produced nothing.
			for (int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
			for (uint64 EncodedID : Result.Selection)
			{
				const int32 TriangleID = FGeoSelectionID(EncodedID).GeometryID;
				Mesh.SetTriangleGroup(TriangleID, GroupID);
				Layer->SetValue(TriangleID, 1);
			}
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	if (!bSuccess)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("TopologyFailed", "DynMesh topology operation failed; this input was skipped."), Invocation.Context);
		return false;
	}
	auto* ResultData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Invocation.Context);
	ResultData->Initialize(Invocation.MeshData, MoveTemp(Result));
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Replace;
	OutOutcome.NewSelectionData = ResultData;
	return true;
}

UPCGUtilsDynMeshTopologyProcessBaseSettings::UPCGUtilsDynMeshTopologyProcessBaseSettings()
{
	bRequireSelection = true;
}

FName UPCGUtilsDynMeshTopologyProcessBaseSettings::GetResultPolygroupName() const
{
	if (!ResultPolygroupName.IsNone()) { return ResultPolygroupName; }
	// Property overrides duplicate settings into the transient package. Always derive identity from the authoring node.
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Result.") + Source->GetPathName()));
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGUtilsDynMeshTopologyProcessBaseSettings::CreateProcessOperation(FPCGContext* Context) const
{
	TSharedPtr<FPCGUtilsDynMeshTopologyOperation> Operation = CreateTopologyOperation(Context);
	if (Operation)
	{
		Operation->ResultOptions.bAssignPolygroup = bAssignResultPolygroup || bOutputResultSelector;
		Operation->ResultOptions.PolygroupName = GetResultPolygroupName();
	}
	return Operation;
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	Super::AddProcessOperationToCrc(Ar);
	if (bAssignResultPolygroup || bOutputResultSelector)
	{
		FName Name = GetResultPolygroupName();
		Ar << Name;
	}
}

#if WITH_EDITOR
void UPCGUtilsDynMeshTopologyProcessBaseSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
	TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		// The pin carries a Selector; saying so twice on a pin whose type already reads Selector was noise.
		InOutNode->RenameOutputPin(TEXT("Result Selector"),
			PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	}
}
#endif

TArray<FPCGPinProperties> UPCGUtilsDynMeshTopologyProcessBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	if (bOutputResultSelector)
	{
		// A child of the Selector type: plugs into every Selector pin as before, but is coloured as a bound
		// selection (it comes with the meshes it describes) rather than a pure rule.
		Pins.Emplace(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin,
			FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), false, false);
	}
	return Pins;
}

FPCGDataTypeIdentifier UPCGUtilsDynMeshTopologyProcessBaseSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (InPin && InPin->IsOutputPin() && InPin->Properties.Label == PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin)
	{
		// Keep the Selector type even when @Data settings disable Builders and the process base falls back
		// to the engine's dynamic-pin inference from the primary mesh input.
		return InPin->Properties.AllowedTypes;
	}
	return Super::GetCurrentPinTypesID(InPin);
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::EmitAdditionalOutputs(FPCGContext* Context) const
{
	if (!bOutputResultSelector || Context->OutputData.GetInputsByPin(GetMainOutputPinLabel()).IsEmpty()) { return; }
	auto* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshResultSelectionFactoryData>(Context);
	Selector->GroupLayerName = GetResultPolygroupName();
	Selector->GroupIDs = { 1 };
	Selector->bAllowMissingNamedLayer = true;
	// Display only: lets inspecting the Result pin show the region on what this node emitted. Never selects.
	for (const FPCGTaggedData& MainOutput : Context->OutputData.GetInputsByPin(GetMainOutputPinLabel()))
	{
		if (MainOutput.Data) { Selector->BoundTargets.Add(MainOutput.Data); }
	}
	// One descriptor serves every result mesh and every seed. It owns no mesh and contains no allocated group ID.
	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = Selector;
	Output.Pin = PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin;
}

FPCGElementPtr UPCGUtilsDynMeshTopologyProcessBaseSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsDynMeshProcessBaseElement>();
}

#undef LOCTEXT_NAMESPACE
