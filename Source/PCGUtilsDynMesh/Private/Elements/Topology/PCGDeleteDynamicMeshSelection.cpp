#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "Materials/MaterialInterface.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDeleteDynamicMeshSelection"


#if WITH_EDITOR
FText UPCGDeleteDynamicMeshSelectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Delete Selection");
}

FText UPCGDeleteDynamicMeshSelectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Deep-copies the selected source Dynamic Mesh and deletes the selection, either as the exact selected triangles or as every vertex the selection touches (see Delete Mode).");
}
#endif

#if WITH_EDITOR
void UPCGDeleteDynamicMeshSelectionSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		// Until 2026-12-11 this node's pins were Selection and Mesh, not the standard In and Out.
		InOutNode->RenameInputPin(TEXT("Selection"), PCGUtilsDynMeshProcessConstants::InputPin);
		InOutNode->RenameOutputPin(TEXT("Mesh"), PCGUtilsDynMeshProcessConstants::OutputPin);
	}
}
#endif

TArray<FPCGPinProperties> UPCGDeleteDynamicMeshSelectionSettings::OutputPinProperties() const
{
	// Deleting never produces a usable selection, so this pin only ever carries a mesh - or, in deferred mode,
	// the Builder that will produce one.
	FPCGDataTypeIdentifier OutputTypes(EPCGDataType::DynamicMesh);
	if (SupportsDeferredBuilderProcessing())
	{
		OutputTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	}
	TArray<FPCGPinProperties> Pins = {FPCGPinProperties(GetMainOutputPinLabel(), MoveTemp(OutputTypes), true, true)};
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGElementPtr UPCGDeleteDynamicMeshSelectionSettings::CreateElement() const
{
	return MakeShared<FPCGDeleteDynamicMeshSelectionElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDeleteDynamicMeshSelectionSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshDeleteSelectionOperation> Operation =
		MakeShared<FPCGUtilsDynMeshDeleteSelectionOperation>();
	Operation->DeleteMode = DeleteMode;
	return Operation;
}

bool FPCGUtilsDynMeshDeleteSelectionOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	UDynamicMesh* TargetMesh = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!TargetMesh || !TargetMesh->GetMeshPtr())
	{
		return false;
	}
	if (!Invocation.SelectionData)
	{
		// RequiresSelection() means the shared resolver already errored; nothing useful left to do.
		return false;
	}

	// Whatever the selection referred to is exactly what is being removed.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;

	FGeometryScriptMeshSelection Selection;
	Selection.SetSelection(Invocation.SelectionData->GetSelection());

	int32 NumRequested = 0;
	int32 NumDeleted = 0;

	if (DeleteMode == EPCGDeleteDynamicMeshSelectionMode::Triangles)
	{
		NumRequested = Selection.GetNumUniqueSelected(*TargetMesh->GetMeshPtr());
		UGeometryScriptLibrary_MeshBasicEditFunctions::DeleteSelectedTrianglesFromMesh(
			TargetMesh, Selection, NumDeleted, /*bDeferChangeNotifications=*/true);
	}
	else
	{
		TArray<int32> VertexIndices;
		Selection.ConvertToMeshIndexArray(*TargetMesh->GetMeshPtr(), VertexIndices, EGeometryScriptIndexType::Vertex);
		NumRequested = VertexIndices.Num();

		FGeometryScriptIndexList VertexList;
		VertexList.Reset(EGeometryScriptIndexType::Vertex, VertexIndices.Num());
		*VertexList.List = MoveTemp(VertexIndices);

		UGeometryScriptLibrary_MeshBasicEditFunctions::DeleteVerticesFromMesh(
			TargetMesh, VertexList, NumDeleted, /*bDeferChangeNotifications=*/true);
	}

	if (NumDeleted < NumRequested)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("InvalidSelectionIDs", "Delete Mesh Selection ignored {0} invalid or stale selection element(s)."),
			FText::AsNumber(NumRequested - NumDeleted)), Invocation.Context);
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
