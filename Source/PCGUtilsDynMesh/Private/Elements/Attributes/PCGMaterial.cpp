#include "Elements/Attributes/PCGMaterial.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGMaterial"

#if WITH_EDITOR
FText UPCGMaterialSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Set Material");
}

FText UPCGMaterialSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Assigns one material to a Dynamic Mesh, or only to a selection of it. With a selection, the selected triangles move to the slot that already holds the material, or to a new slot if none does; everything else is left as it was.");
}

void UPCGMaterialSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		InOutNode->RenameOutputPin(PCGPinConstants::DefaultInputLabel, GetMainOutputPinLabel());
	}
}
#endif

FPCGElementPtr UPCGMaterialSettings::CreateElement() const
{
	return MakeShared<FPCGMaterialElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGMaterialSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	// Soft references are resolved here, while this node executes. A deferred operation runs from a
	// materializer's context and must not perform a synchronous load at that point.
	TSharedPtr<FPCGUtilsDynMeshMaterialOperation> Operation = MakeShared<FPCGUtilsDynMeshMaterialOperation>();
	Operation->AssignedMaterial = Material.LoadSynchronous();
	Operation->DefaultMaterial = DefaultMaterial.LoadSynchronous();
	Operation->MaterialSlot = FMath::Max(0, MaterialSlot);
	Operation->bAssignToAllTriangles = bAssignToAllTriangles;
	return Operation;
}

bool FPCGUtilsDynMeshMaterialOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	UPCGDynamicMeshData* MeshData = Invocation.MeshData;
	if (!MeshData)
	{
		return false;
	}
	if (!AssignedMaterial)
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("MissingMaterial", "Material has no valid material to assign."), Invocation.Context);
		return false;
	}

	UDynamicMesh* DynamicMesh = MeshData->GetMutableDynamicMesh();
	UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
	if (!Mesh)
	{
		return false;
	}

	// Only material IDs and the material array change; vertices and triangles are untouched.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	if (!Mesh->HasAttributes())
	{
		Mesh->EnableAttributes();
	}
	if (!Mesh->Attributes()->HasMaterialID())
	{
		Mesh->Attributes()->EnableMaterialID();
	}
	UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = Mesh->Attributes()->GetMaterialID();

	if (!Invocation.SelectionData)
	{
		if (bAssignToAllTriangles)
		{
			for (const int32 TriangleID : Mesh->TriangleIndicesItr())
			{
				MaterialIDs->SetValue(TriangleID, MaterialSlot);
			}
			if (MaterialSlot == 0)
			{
				MeshData->SetMaterials({AssignedMaterial});
				return true;
			}
		}

		// A slot other than 0, or triangles left where they are: the other slots keep what they hold.
		TArray<UMaterialInterface*> SlotMaterials;
		for (UMaterialInterface* ExistingMaterial : MeshData->GetMaterials())
		{
			SlotMaterials.Add(ExistingMaterial);
		}
		if (SlotMaterials.Num() <= MaterialSlot)
		{
			SlotMaterials.SetNumZeroed(MaterialSlot + 1);
		}
		SlotMaterials[MaterialSlot] = AssignedMaterial;
		MeshData->SetMaterials(SlotMaterials);
		return true;
	}

	TArray<UMaterialInterface*> Materials;
	for (UMaterialInterface* ExistingMaterial : MeshData->GetMaterials())
	{
		Materials.Add(ExistingMaterial);
	}

	// The list must cover every slot a triangle already uses. A mesh that arrives with no list, or with a list
	// shorter than its triangles' slots, is given slots for them rather than refused: the default material where
	// there was no list at all, empty slots where an existing list fell short.
	int32 HighestSlotInUse = 0;
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		HighestSlotInUse = FMath::Max(HighestSlotInUse, MaterialIDs->GetValue(TriangleID));
	}
	const bool bHadNoMaterials = Materials.IsEmpty();
	while (Materials.Num() <= HighestSlotInUse)
	{
		Materials.Add(bHadNoMaterials ? DefaultMaterial.Get() : nullptr);
	}

	// Reuse the slot that already holds this material; add one only if none does.
	int32 SelectionMaterialID = bHadNoMaterials ? INDEX_NONE : Materials.IndexOfByKey(AssignedMaterial.Get());
	if (SelectionMaterialID == INDEX_NONE)
	{
		SelectionMaterialID = Materials.Add(AssignedMaterial);
	}

	FGeometryScriptMeshSelection Selection;
	Selection.SetSelection(Invocation.SelectionData->GetSelection());
	TArray<int32> TriangleIDs;
	Selection.ConvertToMeshIndexArray(*Mesh, TriangleIDs, EGeometryScriptIndexType::Triangle);
	int32 InvalidTriangleCount = 0;
	for (const int32 TriangleID : TriangleIDs)
	{
		if (Mesh->IsTriangle(TriangleID))
		{
			MaterialIDs->SetValue(TriangleID, SelectionMaterialID);
		}
		else
		{
			++InvalidTriangleCount;
		}
	}
	if (InvalidTriangleCount > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("InvalidTriangles", "Material ignored {0} invalid or stale selected triangles."),
			FText::AsNumber(InvalidTriangleCount)), Invocation.Context);
	}
	MeshData->SetMaterials(Materials);
	return true;
}

#undef LOCTEXT_NAMESPACE
