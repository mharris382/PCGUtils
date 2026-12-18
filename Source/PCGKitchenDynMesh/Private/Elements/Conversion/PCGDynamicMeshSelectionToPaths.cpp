#include "Elements/Conversion/PCGDynamicMeshSelectionToPaths.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "GameFramework/Actor.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshSelectionQueryFunctions.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynamicMeshSelectionToPaths"

namespace
{
	// The standard DynMesh process input (it was "Selection" until 2026-12-11; renamed on load).
	const FName SelectionToPathsInputPin = PCGUtilsDynMeshProcessConstants::InputPin;
	const FName SelectionToPathsOutputPin = TEXT("Paths");

	bool IsNegativeProjectedWinding(const TArray<FVector>& Positions, const FVector& ProjectionAxis)
	{
		if (Positions.Num() < 3)
		{
			return false;
		}

		const FVector3d Normal(FVector(ProjectionAxis).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector));
		const FVector3d Origin(Positions[0]);
		double SignedTwiceArea = 0.0;
		for (int32 Index = 1; Index + 1 < Positions.Num(); ++Index)
		{
			const FVector3d A = FVector3d(Positions[Index]) - Origin;
			const FVector3d B = FVector3d(Positions[Index + 1]) - Origin;
			SignedTwiceArea += FVector3d::DotProduct(FVector3d::CrossProduct(A, B), Normal);
		}

		// PCGEx's Clipper2 paths use !IsPositive(path) for holes. IsPositive includes zero,
		// so a degenerate projected loop is deliberately not classified as a hole here.
		return SignedTwiceArea < 0.0;
	}

	/**
	 * A boundary path describes the selected mesh, not its vertices, so of the source mesh's metadata only the
	 * dataset-wide @Data domain carries over. A selection holds no metadata of its own; its source mesh does.
	 */
	void InheritDataDomain(UPCGPointArrayData* OutputData, const UPCGDynamicMeshData* MeshData)
	{
		const FPCGMetadataDomain* SourceDomain = MeshData && MeshData->ConstMetadata()
			? MeshData->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		FPCGMetadataDomain* OutputDomain = OutputData && OutputData->MutableMetadata()
			? OutputData->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (SourceDomain && OutputDomain)
		{
			OutputDomain->Initialize(FPCGMetadataDomainInitializeParams(SourceDomain));
		}
	}

	void SetClosedLoopDataAttribute(UPCGPointArrayData* PointData, FName IsClosedAttributeName)
	{
		if (!PointData || IsClosedAttributeName.IsNone())
		{
			return;
		}

		if (UPCGMetadata* Metadata = PointData->MutableMetadata())
		{
			// bOverrideParent is required: the source mesh's @Data may already carry this attribute, and this
			// node's answer for the boundary path is the correct one.
			if (FPCGMetadataAttribute<bool>* IsClosedAttribute = Metadata->FindOrCreateAttribute<bool>(
				FPCGAttributeIdentifier(IsClosedAttributeName, PCGMetadataDomainID::Data),
				true,
				/*bAllowsInterpolation=*/false,
				/*bOverrideParent=*/true,
				/*bOverwriteIfTypeMismatch=*/true))
			{
				IsClosedAttribute->SetValue(PCGInvalidEntryKey, true);
				// An entry copied from the source mesh keeps its own stored value, so write the answer onto every existing entry too.
				if (const FPCGMetadataDomain* DataDomain = Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data))
				{
					for (int64 EntryKey = 0; EntryKey < DataDomain->GetItemCountForChild(); ++EntryKey)
					{
						IsClosedAttribute->SetValue(EntryKey, true);
					}
				}
			}
		}
	}
}

void UPCGDynamicMeshSelectionToPathsSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bOutputToWorldSpace, /*bOldDefault=*/true);
}

#if WITH_EDITOR
FText UPCGDynamicMeshSelectionToPathsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Selection To Paths");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynamicMeshSelectionToPathsSettings::GetPreconfiguredInfo() const
{
	return {
		{0, LOCTEXT("Title", "DynMesh | Selection To Paths"),
			LOCTEXT("SelectionEntryTip", "The boundary loops of a DynMesh Selection, or of a mesh and a Selector, as closed paths.")},
		{1, LOCTEXT("BoundTitle", "DynMesh | Bound Selector To Paths"),
			LOCTEXT("BoundEntryTip", "Selection To Paths with Use Bound Selector on: the boundary loops of what a bound Selector selects on the mesh it is bound to.")},
	};
}

FText UPCGDynamicMeshSelectionToPathsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Outputs one closed, ordered point-data path for each boundary loop of the selection's implied triangle region. "
		"Vertex and edge selections expand to incident triangles. Each path keeps the source mesh's @Data attributes. "
		"Optional hole tagging uses projected winding and the PCGEx convention.");
}
#endif

void UPCGDynamicMeshSelectionToPathsSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	bUseBoundSelector = PreconfiguredInfo.PreconfiguredIndex == 1;
}

#if WITH_EDITOR
void UPCGDynamicMeshSelectionToPathsSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		InOutNode->RenameInputPin(TEXT("Selection"), PCGUtilsDynMeshProcessConstants::InputPin);
	}
}
#endif

TArray<FPCGPinProperties> UPCGDynamicMeshSelectionToPathsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	Pins[0] = FPCGUtilsMeshTargetFunctions::MakeMeshInputPinProperties(SelectionToPathsInputPin);
	ApplyBoundSelectorInputPin(Pins, SelectionToPathsInputPin);
	Pins[0].SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynamicMeshSelectionToPathsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = {FPCGPinProperties(SelectionToPathsOutputPin, EPCGDataType::Point, true, true)};
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGElementPtr UPCGDynamicMeshSelectionToPathsSettings::CreateElement() const
{
	return MakeShared<FPCGDynamicMeshSelectionToPathsElement>();
}

bool FPCGDynamicMeshSelectionToPathsElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGDynamicMeshSelectionToPathsSettings* Settings =
		Context->GetInputSettings<UPCGDynamicMeshSelectionToPathsSettings>();
	check(Settings);

	const FVector ProjectionAxis = Settings->ProjectionAxis.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
	if (Settings->bTagHoles && Settings->ProjectionAxis.IsNearlyZero())
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("InvalidProjectionAxis", "Dynamic Mesh Selection To Paths received a zero projection axis; using +Z."),
			Context);
	}

	const TArray<FPCGUtilsDynMeshReadInput> ReadInputs = FPCGUtilsDynMeshProcessFunctions::GatherReadInputs(
		Context, Settings, SelectionToPathsInputPin, LOCTEXT("NodeTitleForErrors", "Dynamic Mesh Selection To Paths"));

	for (const FPCGUtilsDynMeshReadInput& ReadInput : ReadInputs)
	{
		const FPCGTaggedData& Input = ReadInput.Tagged;
		const FPCGUtilsDynMeshResolvedInput ResolvedInput =
			FPCGUtilsDynMeshProcessFunctions::ResolveReadInput(ReadInput, Settings, Context);
		if (!ResolvedInput.IsValid())
		{
			continue;
		}
		const UPCGDynamicMeshSelectionData* SelectionData = ResolvedInput.SelectionData;
		const UPCGDynamicMeshData* MeshData = ResolvedInput.MeshData;
		const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		if (!DynamicMesh || !DynamicMesh->GetMeshPtr())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidSource", "Dynamic Mesh Selection To Paths skipped a selection with no valid source mesh."),
				Context);
			continue;
		}

		FGeometryScriptMeshSelection ScriptSelection;
		ScriptSelection.SetSelection(SelectionData->GetSelection());

		TArray<FGeometryScriptIndexList> IndexLoops;
		TArray<FGeometryScriptPolyPath> PathLoops;
		int32 NumLoops = 0;
		bool bFoundErrors = false;
		UGeometryScriptLibrary_MeshSelectionQueryFunctions::GetMeshSelectionBoundaryLoops(
			const_cast<UDynamicMesh*>(DynamicMesh), ScriptSelection, IndexLoops, PathLoops,
			NumLoops, bFoundErrors);

		if (bFoundErrors)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("BoundaryErrors", "Dynamic Mesh Selection To Paths found topological errors; its boundary-loop output may be incomplete."),
				Context);
		}

		FTransform MeshToOutput = FTransform::Identity;
		if (Settings->bConvertWorldToLocal)
		{
			if (const AActor* TargetActor = Context->GetTargetActor(MeshData))
			{
				MeshToOutput = TargetActor->GetActorTransform();
			}
			else
			{
				PCGLog::LogWarningOnGraph(
					LOCTEXT("MissingTargetActor", "Dynamic Mesh Selection To Paths could not resolve a target actor; paths remain mesh-local."),
					Context);
			}
		}

		if (Settings->bOutputVertexIndex && Settings->VertexIndexAttribute.IsNone())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("EmptyVertexIndexAttribute", "Dynamic Mesh Selection To Paths cannot output an unnamed Vertex Index attribute."),
				Context);
		}

		for (int32 LoopIndex = 0; LoopIndex < PathLoops.Num(); ++LoopIndex)
		{
			const FGeometryScriptPolyPath& PathLoop = PathLoops[LoopIndex];
			if (!PathLoop.Path.IsValid() || PathLoop.Path->Num() < 3)
			{
				PCGLog::LogWarningOnGraph(
					LOCTEXT("InvalidLoop", "Dynamic Mesh Selection To Paths skipped a boundary loop with fewer than three vertices."),
					Context);
				continue;
			}

			TArray<FVector> OutputPositions;
			OutputPositions.Reserve(PathLoop.Path->Num());
			for (const FVector& MeshPosition : *PathLoop.Path)
			{
				OutputPositions.Add(MeshToOutput.TransformPosition(MeshPosition));
			}

			UPCGPointArrayData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
			InheritDataDomain(OutputData, MeshData);
			OutputData->SetNumPoints(OutputPositions.Num(), false);
			auto Transforms = OutputData->GetTransformValueRange();
			auto PointColors = OutputData->GetColorValueRange();
			auto Densities = OutputData->GetDensityValueRange();
			auto BoundsMin = OutputData->GetBoundsMinValueRange();
			auto BoundsMax = OutputData->GetBoundsMaxValueRange();
			for (int32 PointIndex = 0; PointIndex < OutputPositions.Num(); ++PointIndex)
			{
				Transforms[PointIndex] = FTransform(OutputPositions[PointIndex]);
				PointColors[PointIndex] = FVector4::One();
				Densities[PointIndex] = 1.0f;
				BoundsMin[PointIndex] = FVector::ZeroVector;
				BoundsMax[PointIndex] = FVector::ZeroVector;
			}
			SetClosedLoopDataAttribute(OutputData, Settings->IsClosedAttribute);

			if (Settings->bOutputVertexIndex && !Settings->VertexIndexAttribute.IsNone())
			{
				// The loops come back twice, as vertex IDs and as positions, in the same order.
				const TArray<int32>* VertexIDs = IndexLoops.IsValidIndex(LoopIndex) && IndexLoops[LoopIndex].List.IsValid()
					? IndexLoops[LoopIndex].List.Get() : nullptr;
				if (!VertexIDs || VertexIDs->Num() != OutputPositions.Num())
				{
					PCGLog::LogWarningOnGraph(FText::Format(
						LOCTEXT("VertexIndexCountMismatch", "Dynamic Mesh Selection To Paths: boundary loop {0} has {1} points but {2} vertex IDs; its points were given no '{3}' attribute."),
						FText::AsNumber(LoopIndex), FText::AsNumber(OutputPositions.Num()), FText::AsNumber(VertexIDs ? VertexIDs->Num() : 0),
						FText::FromName(Settings->VertexIndexAttribute)), Context);
				}
				else if (UPCGMetadata* Metadata = OutputData->MutableMetadata())
				{
					FPCGMetadataDomain* ElementsDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
					FPCGMetadataAttribute<int32>* VertexIndexAttribute = ElementsDomain
						? ElementsDomain->FindOrCreateAttribute<int32>(Settings->VertexIndexAttribute, INDEX_NONE, false, true)
						: nullptr;
					if (VertexIndexAttribute)
					{
						auto MetadataEntries = OutputData->GetMetadataEntryValueRange();
						for (int32 PointIndex = 0; PointIndex < OutputPositions.Num(); ++PointIndex)
						{
							MetadataEntries[PointIndex] = PCGInvalidEntryKey;
							ElementsDomain->InitializeOnSet(MetadataEntries[PointIndex]);
							VertexIndexAttribute->SetValue(MetadataEntries[PointIndex], (*VertexIDs)[PointIndex]);
						}
					}
				}
			}

			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Data = OutputData;
			Output.Pin = SelectionToPathsOutputPin;
			if (Settings->bTagHoles && !Settings->HoleTag.IsEmpty()
				&& IsNegativeProjectedWinding(OutputPositions, ProjectionAxis))
			{
				Output.Tags.Add(Settings->HoleTag);
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
