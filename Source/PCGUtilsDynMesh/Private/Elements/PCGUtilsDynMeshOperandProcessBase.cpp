// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshOperandProcessBase.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "Factories/PCGUtilsDynMeshOperandProcessBuilderFactory.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "Settings/PCGUtilsDynMeshSettings.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshOperandProcessBase"

FPCGDataTypeIdentifier UPCGUtilsDynMeshOperandProcessBaseSettings::GetOperandProcessDataTypes() const
{
	const FPCGDataTypeIdentifier MeshType(EPCGDataType::DynamicMesh);
	if (!SupportsDeferredBuilderProcessing())
	{
		// A derived node that cannot defer to a Builder (e.g. DynMesh Boolean while separating operand
		// contributions) offers concrete DynMesh on all three geometry pins, with no graph-type ambiguity.
		return MeshType;
	}
	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier AllTypes = MeshType | BuilderType;

	// Traverse connected operand nodes as one type constraint. Do not read their previously narrowed pin
	// properties: those would retain a stale type after the last concrete connection was removed.
	// Other dynamic nodes can ask us for their upstream type, so protect that recursion as well.
	static thread_local TSet<const UPCGUtilsDynMeshOperandProcessBaseSettings*> Resolving;
	if (Resolving.Contains(this))
	{
		return AllTypes;
	}
	Resolving.Add(this);
	TArray<const UPCGUtilsDynMeshOperandProcessBaseSettings*> Pending { this };
	TSet<const UPCGUtilsDynMeshOperandProcessBaseSettings*> Visited;
	bool bMesh = false;
	bool bBuilder = false;
	while (!Pending.IsEmpty())
	{
		const UPCGUtilsDynMeshOperandProcessBaseSettings* Current = Pending.Pop();
		if (Visited.Contains(Current))
		{
			continue;
		}
		Visited.Add(Current);
		const UPCGNode* Node = Cast<UPCGNode>(Current->GetOuter());
		if (!Node)
		{
			continue;
		}
		const UPCGPin* Pins[] = { Node->GetInputPin(Current->GetMainInputPinLabel()),
			Node->GetInputPin(Current->GetOperandInputPinLabel()), Node->GetOutputPin(Current->GetMainOutputPinLabel()) };
		for (const UPCGPin* Pin : Pins)
		{
			if (!Pin) { continue; }
			for (const UPCGEdge* Edge : Pin->Edges)
			{
				const UPCGPin* Other = Edge ? Edge->GetOtherPin(Pin) : nullptr;
				if (!Other || !Other->Node) { continue; }
				const auto* OtherSettings = Cast<UPCGUtilsDynMeshOperandProcessBaseSettings>(Other->Node->GetSettings());
				if (OtherSettings && (Other->Properties.Label == OtherSettings->GetMainInputPinLabel() ||
					Other->Properties.Label == OtherSettings->GetOperandInputPinLabel() ||
					Other->Properties.Label == OtherSettings->GetMainOutputPinLabel()))
				{
					Pending.Add(OtherSettings);
					continue;
				}
				const FPCGDataTypeIdentifier Types = Other->IsOutputPin()
					? Other->GetCurrentTypesID() : Other->Properties.AllowedTypes;
				const bool bAcceptsMesh = Types.Intersects(MeshType);
				const bool bAcceptsBuilder = Types.Intersects(BuilderType);
				bMesh |= bAcceptsMesh && !bAcceptsBuilder;
				bBuilder |= bAcceptsBuilder && !bAcceptsMesh;
			}
		}
	}
	Resolving.Remove(this);
	// In a stale mixed graph, prefer concrete meshes; UpdatePins removes incompatible Builder edges.
	return bMesh ? MeshType : (bBuilder ? BuilderType : AllTypes);
}

FPCGDataTypeIdentifier UPCGUtilsDynMeshOperandProcessBaseSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (InPin && (InPin->Properties.Label == GetMainInputPinLabel() ||
		InPin->Properties.Label == GetOperandInputPinLabel() || InPin->Properties.Label == GetMainOutputPinLabel()))
	{
		const FPCGDataTypeIdentifier Types = GetOperandProcessDataTypes();
		const FPCGDataTypeIdentifier MeshType(EPCGDataType::DynamicMesh);
		// Nothing decided the type yet: the inputs must stay open to Builders, but the output can show the
		// DynMesh it emits for concrete data.
		if (InPin->IsOutputPin() && GetDefault<UPCGUtilsDynMeshSettings>()->bShowConcreteOutputPinTypes
			&& Types.Intersects(MeshType) && !Types.IsSameType(MeshType))
		{
			return MeshType;
		}
		return Types;
	}
	return Super::GetCurrentPinTypesID(InPin);
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshOperandProcessBaseSettings::InputPinProperties() const
{
	const FPCGDataTypeIdentifier Types = GetOperandProcessDataTypes();
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(GetMainInputPinLabel(), Types, true, true).SetRequiredPin();
	Pins.Emplace(GetOperandInputPinLabel(), Types, true, true,
		LOCTEXT("OperandTooltip", "Optional operand. When no data arrives, the primary input passes through unchanged. Both inputs must be DynMeshes or both must be Builders."));
	return Pins;
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshOperandProcessBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = { FPCGPinProperties(GetMainOutputPinLabel(), GetOperandProcessDataTypes(), true, true) };
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGElementPtr UPCGUtilsDynMeshOperandProcessBaseSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsDynMeshOperandProcessBaseElement>();
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGUtilsDynMeshOperandProcessBaseSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	// HideCategories handles the details panel; remove the inherited selection override pins as well.
	Params.RemoveAll([](const FPCGSettingsOverridableParam& Param)
	{
		return Param.PropertiesNames.Contains(GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshProcessBaseSettings, SelectionFactoryEvaluationDomain)) ||
			Param.PropertiesNames.Contains(GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshProcessBaseSettings, bRequireSelection)) ||
			Param.PropertiesNames.Contains(GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshProcessBaseSettings, bOutputSelectionData));
	});
	return Params;
}
#endif

bool UPCGUtilsDynMeshOperandProcessBaseSettings::PlanByPairingMode(EPCGBooleanOperationMode PairingMode, FPCGContext* Context,
	int32 NumInputs, int32 NumOperands, TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan)
{
	OutPlan.Reset();
	if (NumInputs <= 0) { return true; }
	if (NumOperands <= 0)
	{
		for (int32 A = 0; A < NumInputs; ++A) { OutPlan.AddDefaulted_GetRef().InputIndex = A; }
		return true;
	}
	switch (PairingMode)
	{
	case EPCGBooleanOperationMode::EachAWithEachBSequentially:
		// Each input folds every operand in order: one output per input.
		for (int32 A = 0; A < NumInputs; ++A)
		{
			FPCGUtilsDynMeshOperandApplication& Application = OutPlan.AddDefaulted_GetRef();
			Application.InputIndex = A;
			for (int32 B = 0; B < NumOperands; ++B) { Application.OperandIndices.Add(B); }
		}
		return true;
	case EPCGBooleanOperationMode::EachAWithEveryB:
		// Cartesian product, A-major: N * M outputs.
		for (int32 A = 0; A < NumInputs; ++A)
		{
			for (int32 B = 0; B < NumOperands; ++B)
			{
				FPCGUtilsDynMeshOperandApplication& Application = OutPlan.AddDefaulted_GetRef();
				Application.InputIndex = A;
				Application.OperandIndices.Add(B);
			}
		}
		return true;
	case EPCGBooleanOperationMode::EachAWithEachB:
	default:
		if (NumInputs != 1 && NumOperands != 1 && NumInputs != NumOperands)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CountMismatch",
				"Pairwise DynMesh operations require matching input counts (Each A With Each B pairs InA[i] with InB[i]): InA has {0} and InB has {1}. The counts must be equal, or one pin must hold exactly one."),
				FText::AsNumber(NumInputs), FText::AsNumber(NumOperands)), Context);
			return false;
		}
		// The shorter side broadcasts: max(N, M) outputs.
		for (int32 Index = 0; Index < FMath::Max(NumInputs, NumOperands); ++Index)
		{
			FPCGUtilsDynMeshOperandApplication& Application = OutPlan.AddDefaulted_GetRef();
			Application.InputIndex = Index % NumInputs;
			Application.OperandIndices.Add(Index % NumOperands);
		}
		return true;
	}
}

bool UPCGUtilsDynMeshOperandProcessBaseSettings::PlanOperandApplications(FPCGContext* Context, const TArray<FPCGTaggedData>& Inputs,
	const TArray<FPCGTaggedData>& Operands, TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan) const
{
	return PlanByPairingMode(Mode, Context, Inputs.Num(), Operands.Num(), OutPlan);
}

bool FPCGUtilsDynMeshOperandProcessBaseElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const auto* Settings = Context->GetInputSettings<UPCGUtilsDynMeshOperandProcessBaseSettings>();
	check(Settings);
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(Settings->GetMainInputPinLabel());
	const TArray<FPCGTaggedData> Operands = Context->InputData.GetInputsByPin(Settings->GetOperandInputPinLabel());
	if (Inputs.IsEmpty()) { return true; }

	const bool bBuilders = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Inputs[0].Data) != nullptr;
	if (bBuilders && !Settings->SupportsDeferredBuilderProcessing())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("BuilderUnsupported",
			"This DynMesh operand process does not support Builder inputs in its current configuration. Connect concrete DynMeshes, or change the setting that disabled deferred processing."), Context);
		return true;
	}
	auto Validate = [Context, bBuilders](const TArray<FPCGTaggedData>& Data)
	{
		for (const FPCGTaggedData& Input : Data)
		{
			if ((bBuilders && !Cast<UPCGUtilsDynMeshBuilderFactoryData>(Input.Data)) ||
				(!bBuilders && !Cast<UPCGDynamicMeshData>(Input.Data)))
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("MixedInputs",
					"DynMesh operand processes require only DynMeshes on both inputs or only Builders on both inputs. Selections and mixed types are not supported."), Context);
				return false;
			}
			if (!bBuilders && !FPCGUtilsDynMeshProcessFunctions::ResolveInput(
				Input.Data, nullptr, FPCGUtilsDynMeshProcessSelectionPolicy(), Context).IsValid())
			{
				return false;
			}
		}
		return true;
	};
	if (!Validate(Inputs) || !Validate(Operands)) { return true; }

	if (Operands.IsEmpty())
	{
		for (const FPCGTaggedData& Input : Inputs)
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = Settings->GetMainOutputPinLabel();
		}
		Settings->EmitAdditionalOutputs(Context);
		Settings->EmitSelectorOutputs(Context);
		return true;
	}

	TArray<FPCGUtilsDynMeshOperandApplication> Plan;
	if (!Settings->PlanOperandApplications(Context, Inputs, Operands, Plan)) { return true; }

	const TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation = Settings->CreateProcessOperation(Context);
	if (!Operation)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("MissingOperation", "DynMesh operand process did not provide an operation."), Context);
		return true;
	}
	FArchiveCrc32 ConfigAr;
	if (bBuilders) { Settings->AddProcessOperationToCrc(ConfigAr); }

	const int32 OutputCount = Plan.Num();
	for (int32 OutputIndex = 0; OutputIndex < OutputCount; ++OutputIndex)
	{
		const FPCGUtilsDynMeshOperandApplication& Application = Plan[OutputIndex];
		if (!Inputs.IsValidIndex(Application.InputIndex)) { continue; }
		const int32 AIndex = Application.InputIndex;
		FPCGTaggedData Output = Inputs[AIndex];
		Output.Pin = Settings->GetMainOutputPinLabel();
		if (Application.OperandIndices.IsEmpty())
		{
			// No operand applies to this input: it passes through unchanged, by reference, with its own tags.
			Context->OutputData.TaggedData.Add(MoveTemp(Output));
			continue;
		}
		UPCGDynamicMeshData* WorkingMesh = bBuilders ? nullptr :
			CastChecked<UPCGDynamicMeshData>(Output.Data->DuplicateData(Context));
		bool bSucceeded = true;
		// Auxiliary mesh outputs from the final operand application, routed once the primary result is known.
		// A sequential fold reports them only for its last operand; that is the documented behaviour.
		FPCGUtilsDynMeshProcessOutcome PendingOutcome;
		const int32 NumSteps = Application.OperandIndices.Num();
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			const int32 BIndex = Application.OperandIndices[Step];
			if (!Operands.IsValidIndex(BIndex)) { continue; }
			if (bBuilders)
			{
				auto* Builder = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>(Context);
				Builder->PrimaryBuilder = CastChecked<UPCGUtilsDynMeshBuilderFactoryData>(Output.Data);
				Builder->OperandBuilder = CastChecked<UPCGUtilsDynMeshBuilderFactoryData>(Operands[BIndex].Data);
				Builder->Operation = Operation;
				Builder->OperationConfigCrc = ConfigAr.GetCrc();
				Builder->bContinuesFold = Step > 0;
				Builder->AddDataDependency(Builder->PrimaryBuilder);
				Builder->AddDataDependency(Builder->OperandBuilder);
				Output.Data = Builder;
			}
			else
			{
				FPCGUtilsDynMeshProcessInvocation Invocation;
				Invocation.Context = Context;
				Invocation.MeshData = WorkingMesh;
				Invocation.SourceMeshData = CastChecked<UPCGDynamicMeshData>(Inputs[AIndex].Data);
				Invocation.OperandMeshData = CastChecked<UPCGDynamicMeshData>(Operands[BIndex].Data);
				Invocation.PreviousOperandOutcome = &PendingOutcome;
				Invocation.bLastOperand = Step + 1 == NumSteps;
				Invocation.bContinuesFold = Step > 0;
				Invocation.InputIndex = OutputIndex;
				Invocation.InputCount = OutputCount;
				FPCGUtilsDynMeshProcessOutcome Outcome;
				if (!Operation->Execute(Invocation, Outcome))
				{
					bSucceeded = false;
					break;
				}
				Output.Data = WorkingMesh;
				PendingOutcome = MoveTemp(Outcome);
			}
			if (Settings->TagInheritanceMode == EPCGBooleanOperationTagInheritanceMode::B)
			{
				Output.Tags = Operands[BIndex].Tags;
			}
			else if (Settings->TagInheritanceMode == EPCGBooleanOperationTagInheritanceMode::Both)
			{
				Output.Tags.Append(Operands[BIndex].Tags);
			}
		}
		if (bSucceeded)
		{
			for (const FPCGUtilsDynMeshAuxiliaryMeshOutput& Aux : PendingOutcome.AuxiliaryMeshOutputs)
			{
				if (Aux.Pin.IsNone() || !Aux.MeshData) { continue; }
				FPCGTaggedData& AuxOutput = Context->OutputData.TaggedData.Emplace_GetRef();
				AuxOutput.Data = Aux.MeshData;
				AuxOutput.Tags = Output.Tags;
				AuxOutput.Pin = Aux.Pin;
			}
			for (const FPCGUtilsDynMeshAuxiliaryDataOutput& Aux : PendingOutcome.AuxiliaryDataOutputs)
			{
				if (Aux.Pin.IsNone() || !Aux.Data) { continue; }
				FPCGTaggedData& AuxOutput = Context->OutputData.TaggedData.Emplace_GetRef();
				AuxOutput.Data = Aux.Data;
				AuxOutput.Tags = Output.Tags;
				AuxOutput.Tags.Append(Aux.Tags);
				AuxOutput.Pin = Aux.Pin;
			}
			Context->OutputData.TaggedData.Add(MoveTemp(Output));
		}
	}
	Settings->EmitAdditionalOutputs(Context);
	Settings->EmitSelectorOutputs(Context);
	return true;
}

#undef LOCTEXT_NAMESPACE
