// Copyright Max Harris

#include "Elements/Selections/PCGBuildDynMeshSelection.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshProcessOperation.h"
#include "Elements/Selections/PCGDynamicMeshSelectionFilterBase.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGBuildDynMeshSelection"

#if WITH_EDITOR
FText UPCGBuildDynMeshSelectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Realize Selection");
}

FText UPCGBuildDynMeshSelectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Evaluates reusable selectors against each DynMesh and outputs materialized DynMesh Selection data. "
		"Given a Builder, outputs a Builder whose realised mesh carries that selection, so the next node in the chain works "
		"on it exactly as it would after this node on the realised mesh.");
}
#endif

TArray<FPCGPinProperties> UPCGBuildDynMeshSelectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	// The Mesh pin (mutated data, first) also takes a Builder; the Selectors pin (required) stays second.
	for (FPCGPinProperties& Pin : Pins)
	{
		if (Pin.Label == PCGDynamicMeshSelectionConstants::MeshInputPin)
		{
			Pin.AllowedTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
		}
	}
	Pins.Emplace_GetRef(
		PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGBuildDynMeshSelectionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	for (FPCGPinProperties& Pin : Pins)
	{
		if (Pin.Label == PCGDynamicMeshSelectionConstants::SelectionOutputPin)
		{
			Pin.AllowedTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
		}
	}
	return Pins;
}

FPCGDataTypeIdentifier UPCGBuildDynMeshSelectionSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (!InPin || !InPin->IsOutputPin() || InPin->Properties.Label != PCGDynamicMeshSelectionConstants::SelectionOutputPin)
	{
		return Super::GetCurrentPinTypesID(InPin);
	}

	const FPCGDataTypeIdentifier SelectionType(UPCGDynamicMeshSelectionData::StaticClass());
	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier ConnectedTypes = GetTypeUnionIDOfIncidentEdges(PCGDynamicMeshSelectionConstants::MeshInputPin);
	// Unconnected, or meshes only: the pin reads DynMesh Selection, exactly as before Builders were accepted, so
	// existing graphs see the same type on this pin.
	if (!ConnectedTypes.IsValid() || !ConnectedTypes.Intersects(BuilderType))
	{
		return SelectionType;
	}
	FPCGDataTypeIdentifier Result = BuilderType;
	const FPCGDataTypeIdentifier ConcreteTypes = FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh) | SelectionType;
	if (ConnectedTypes.Intersects(ConcreteTypes))
	{
		// Builders and meshes both wired in: each gives its own kind out.
		Result |= SelectionType;
	}
	return Result;
}

FPCGElementPtr UPCGBuildDynMeshSelectionSettings::CreateElement() const
{
	return MakeShared<FPCGBuildDynMeshSelectionElement>();
}

bool PCGBuildDynMeshSelection::ToGeometryElementType(EPCGUtilsDynMeshSelectionElementType ElementType,
	UE::Geometry::EGeometryElementType& OutElementType)
{
	using namespace UE::Geometry;
	switch (ElementType)
	{
	case EPCGUtilsDynMeshSelectionElementType::Triangle: OutElementType = EGeometryElementType::Face; return true;
	case EPCGUtilsDynMeshSelectionElementType::Vertex: OutElementType = EGeometryElementType::Vertex; return true;
	case EPCGUtilsDynMeshSelectionElementType::Edge: OutElementType = EGeometryElementType::Edge; return true;
	default: return false;
	}
}

bool PCGBuildDynMeshSelection::EvaluateSelectors(
	TConstArrayView<const UPCGUtilsDynMeshSelectionFactoryData*> Factories,
	UE::Geometry::EGeometryElementType ElementType,
	const UPCGDynamicMeshData* MeshData,
	const UE::Geometry::FDynamicMesh3& Mesh,
	const FPCGDynamicMeshSelectionCandidates& Candidates,
	FPCGContext* Context,
	UE::Geometry::FGeometrySelection& OutSelection)
{
	using namespace UE::Geometry;

	FPCGUtilsDynMeshSelectionDomain Domain;
	Domain.TopologyType = EGeometryTopologyType::Triangle;
	Domain.ElementType = ElementType;

	FPCGUtilsDynMeshSelectionEvaluationContext EvaluationContext(MeshData, Mesh, Domain);
	TArray<TSharedPtr<FPCGUtilsDynMeshSelectionOperation>> Operations;
	Operations.Reserve(Factories.Num());
	for (const UPCGUtilsDynMeshSelectionFactoryData* Factory : Factories)
	{
		if (!Factory)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("MissingSelector", "Realize Selection lost one of its Selectors before it could be evaluated."), Context);
			return false;
		}
		if (!Factory->SupportsDomain(Domain))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("UnsupportedDomain", "Selector '{0}' does not support the Build node's element domain."),
				FText::FromString(Factory->GetClass()->GetName())), Context);
			return false;
		}

		TSharedPtr<FPCGUtilsDynMeshSelectionOperation> Operation = Factory->CreateOperation(Context);
		if (!Operation || !Operation->Initialize(EvaluationContext))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("OperationInitializationFailed", "Selector '{0}' could not initialize its operation."),
				FText::FromString(Factory->GetClass()->GetName())), Context);
			return false;
		}
		Operations.Add(MoveTemp(Operation));
	}

	OutSelection.InitializeTypes(Domain.ElementType, Domain.TopologyType);
	auto PassesAll = [&Operations](int32 ElementID)
	{
		for (const TSharedPtr<FPCGUtilsDynMeshSelectionOperation>& Operation : Operations)
		{
			if (!Operation->TestElement(ElementID))
			{
				return false;
			}
		}
		return true;
	};

	if (Domain.ElementType == EGeometryElementType::Face)
	{
		Candidates.ProcessTriangles([&OutSelection, &PassesAll](int32 TriangleID)
		{
			if (PassesAll(TriangleID))
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
			}
		});
	}
	else if (Domain.ElementType == EGeometryElementType::Vertex)
	{
		Candidates.ProcessVertices([&OutSelection, &PassesAll](int32 VertexID)
		{
			if (PassesAll(VertexID))
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded());
			}
		});
	}
	else
	{
		Candidates.ProcessEdges([&Mesh, &OutSelection, &PassesAll](int32 EdgeID)
		{
			if (PassesAll(EdgeID))
			{
				PCGDynamicMeshSelectionFilterHelpers::AddEdgeToSelection(Mesh, EdgeID, OutSelection);
			}
		});
	}

	return true;
}

bool FPCGBuildDynMeshSelectionElement::CreateSelection(
	const UPCGDynamicMeshData* MeshData,
	const UE::Geometry::FDynamicMesh3& Mesh,
	const FPCGDynamicMeshSelectionCandidates& Candidates,
	FPCGContext* Context,
	UE::Geometry::FGeometrySelection& OutSelection) const
{
	const UPCGBuildDynMeshSelectionSettings* Settings =
		Context->GetInputSettings<UPCGBuildDynMeshSelectionSettings>();
	check(Settings);

	UE::Geometry::EGeometryElementType ElementType;
	if (!PCGBuildDynMeshSelection::ToGeometryElementType(Settings->ElementType, ElementType))
	{
		return false;
	}

	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> Factories;
	if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, Factories,
		PCGUtilsDynMeshFactories::GetSelectionFactoryTypes()))
	{
		return false;
	}
	PCGUtilsDynMeshSelectionFactories::SortByPriority(Factories);

	TArray<const UPCGUtilsDynMeshSelectionFactoryData*> FactoryPointers;
	FactoryPointers.Reserve(Factories.Num());
	for (const UPCGUtilsDynMeshSelectionFactoryData* Factory : Factories) { FactoryPointers.Add(Factory); }
	return PCGBuildDynMeshSelection::EvaluateSelectors(FactoryPointers, ElementType, MeshData, Mesh, Candidates, Context, OutSelection);
}

namespace
{
	/**
	 * Realize Selection inside a Builder chain. Runs on the realised result of the Builder it decorates, through the
	 * generic process decorator, and replaces the active selection with what the node would emit on that mesh. The
	 * geometry is not touched.
	 *
	 * The Selectors are held weakly: the decorator keeps them alive as data dependencies, and the operation must hold
	 * no hard UObject pointer (FPCGUtilsDynMeshProcessOperation).
	 */
	class FPCGRealizeSelectionBuilderOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		FPCGRealizeSelectionBuilderOperation(TArray<TWeakObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>&& InFactories,
			UE::Geometry::EGeometryElementType InElementType)
			: Factories(MoveTemp(InFactories)), ElementType(InElementType)
		{
		}

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			const UDynamicMesh* MeshObject = Invocation.MeshData ? Invocation.MeshData->GetDynamicMesh() : nullptr;
			const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
			if (!Mesh)
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("BuilderInvalidMesh",
					"Realize Selection in a Builder chain received no mesh from the Builder it decorates; the seed was skipped."), Invocation.Context);
				return false;
			}

			TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Resolved;
			Resolved.Reserve(Factories.Num());
			for (const TWeakObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>& Factory : Factories)
			{
				Resolved.Add(Factory.Get());
			}

			// Exactly the realised node's path (FPCGDynamicMeshSelectionBaseElement::ExecuteInternal): the active
			// selection of the Builder, if any, is the candidate set, and the result is clamped to it.
			const UE::Geometry::FGeometrySelection* Incoming = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
			const FPCGDynamicMeshSelectionCandidates Candidates(*Mesh, Incoming);
			UE::Geometry::FGeometrySelection Selection;
			if (!PCGBuildDynMeshSelection::EvaluateSelectors(Resolved, ElementType, Invocation.MeshData, *Mesh, Candidates, Invocation.Context, Selection))
			{
				return false;
			}
			if (Incoming)
			{
				UE::Geometry::FGeometrySelection ConvertedCandidates;
				if (!Candidates.BuildSelection(Selection.ElementType, ConvertedCandidates))
				{
					PCGLog::LogErrorOnGraph(LOCTEXT("BuilderUnsupportedOutputSelectionType",
						"Selection node produced an element type that cannot be materialized from its incoming selection."), Invocation.Context);
					return false;
				}
				Selection.Selection = ConvertedCandidates.Selection.Intersect(Selection.Selection);
			}

			UPCGDynamicMeshSelectionData* SelectionData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Invocation.Context);
			SelectionData->Initialize(Invocation.MeshData, MoveTemp(Selection));
			OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Replace;
			OutOutcome.NewSelectionData = SelectionData;
			return true;
		}

	private:
		TArray<TWeakObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> Factories;
		UE::Geometry::EGeometryElementType ElementType;
	};
}

void FPCGBuildDynMeshSelectionElement::ExecuteBuilderInput(FPCGContext* Context, const FPCGTaggedData& Input) const
{
	const UPCGBuildDynMeshSelectionSettings* Settings = Context->GetInputSettings<UPCGBuildDynMeshSelectionSettings>();
	check(Settings);
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<const UPCGUtilsDynMeshBuilderFactoryData>(Input.Data);
	if (!Builder)
	{
		return;
	}

	UE::Geometry::EGeometryElementType ElementType;
	if (!PCGBuildDynMeshSelection::ToGeometryElementType(Settings->ElementType, ElementType))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnknownElementType",
			"Realize Selection: Element Type has the unknown value {0}; expected Triangle, Vertex or Edge."),
			FText::AsNumber(static_cast<int32>(Settings->ElementType))), Context);
		return;
	}

	// Resolved now, while this node executes; a Builder chain must never read this node's pins later.
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> Factories;
	if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, Factories,
		PCGUtilsDynMeshFactories::GetSelectionFactoryTypes()))
	{
		return;
	}
	PCGUtilsDynMeshSelectionFactories::SortByPriority(Factories);

	TArray<TWeakObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> WeakFactories;
	for (const UPCGUtilsDynMeshSelectionFactoryData* Factory : Factories)
	{
		WeakFactories.Add(Factory);
	}

	// The generic process decorator, not a new Builder type: it builds the child, hands this operation the child's
	// mesh and active selection, and passes the replaced selection on (Output Selection Data hand-off).
	UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator =
		PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>(Context);
	Decorator->ChildBuilder = Builder;
	Decorator->Operation = MakeShared<FPCGRealizeSelectionBuilderOperation>(MoveTemp(WeakFactories), ElementType);
	Decorator->SelectionHandoff = EPCGUtilsDynMeshBuilderSelectionHandoff::OutputSelectionData;

	FArchiveCrc32 ConfigAr;
	FString OperationName = TEXT("RealizeSelection");
	uint8 ElementTypeValue = static_cast<uint8>(Settings->ElementType);
	ConfigAr << OperationName << ElementTypeValue;
#if WITH_EDITOR
	Decorator->ProcessLabel = Settings->GetDefaultNodeName();
#endif

	// Cache identity: the child and every Selector. Their evaluation order (after the priority sort) is folded into
	// the config CRC too, because DataDependencies is unordered.
	Decorator->AddDataDependency(Builder);
	for (const UPCGUtilsDynMeshSelectionFactoryData* Factory : Factories)
	{
		Decorator->AddDataDependency(Factory);
		uint32 FactoryCrc = Factory->GetOrComputeCrc(true).GetValue();
		ConfigAr << FactoryCrc;
	}
	Decorator->OperationConfigCrc = ConfigAr.GetCrc();

	if (!Decorator->Prepare(Context))
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("BuilderPrepareFailed", "Realize Selection could not prepare its Builder."), Context);
		return;
	}

	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
	Output.Data = Decorator;
	Output.Pin = PCGDynamicMeshSelectionConstants::SelectionOutputPin;
}

#undef LOCTEXT_NAMESPACE
