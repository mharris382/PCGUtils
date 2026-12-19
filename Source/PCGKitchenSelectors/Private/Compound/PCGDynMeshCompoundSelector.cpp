// Copyright Max Harris

#include "Compound/PCGDynMeshCompoundSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshCompoundSelector"

namespace PCGDynMeshCompoundSelectorPrivate
{
	const FText& PalettePrefix()
	{
		static const FText Prefix = LOCTEXT("Prefix", "Select");
		return Prefix;
	}

	/** Each operand's operation is created and initialized once; TestElement then stops at the deciding operand. */
	class FDynMeshCompoundSelectorOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FDynMeshCompoundSelectorOperation(const UPCGDynMeshCompoundSelectorData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) || !Factory ||
				!PCGUtilsCompoundSelectors::IsValidInputCount(Factory->Mode, Factory->ChildFactories.Num()))
			{
				return false;
			}

			TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> OrderedChildFactories;
			OrderedChildFactories.Reserve(Factory->ChildFactories.Num());
			for (const UPCGUtilsDynMeshSelectionFactoryData* ChildFactory : Factory->ChildFactories)
			{
				if (!ChildFactory)
				{
					return false;
				}
				OrderedChildFactories.Add(ChildFactory);
			}

			// Highest Priority first: the order AND / OR try their operands in, never what they select.
			PCGUtilsDynMeshSelectionFactories::SortByPriority(OrderedChildFactories);

			ChildOperations.Reserve(OrderedChildFactories.Num());
			for (const UPCGUtilsDynMeshSelectionFactoryData* ChildFactory : OrderedChildFactories)
			{
				TSharedPtr<FPCGUtilsDynMeshSelectionOperation> ChildOperation = ChildFactory->CreateOperation(Context);
				if (!ChildOperation || !ChildOperation->Initialize(InSelectionContext))
				{
					return false;
				}
				ChildOperations.Add(MoveTemp(ChildOperation));
			}
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			// Each child operation applies its own Selection Domain and Invert (CreateOperation), so operands arrive
			// converted and inverted, as the compound rules require.
			return PCGUtilsCompoundSelectors::CombinePerElement(Factory->Mode, ChildOperations.Num(),
				[this, ElementID](int32 Index) { return ChildOperations[Index]->TestElement(ElementID); });
		}

	private:
		TObjectPtr<const UPCGDynMeshCompoundSelectorData> Factory;
		TArray<TSharedPtr<FPCGUtilsDynMeshSelectionOperation>> ChildOperations;
	};
}

bool UPCGDynMeshCompoundSelectorData::SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const
{
	if (!PCGUtilsCompoundSelectors::IsValidInputCount(Mode, ChildFactories.Num()))
	{
		return false;
	}
	for (const UPCGUtilsDynMeshSelectionFactoryData* Child : ChildFactories)
	{
		if (!Child || !Child->SupportsDomain(Domain))
		{
			return false;
		}
	}
	return true;
}

FString UPCGDynMeshCompoundSelectorData::GetCompositionLabel() const
{
	return PCGUtilsCompoundSelectors::GetModeName(Mode);
}

void UPCGDynMeshCompoundSelectorData::GetChildSelectors(TArray<const UPCGUtilsDynMeshSelectionFactoryData*>& OutChildren) const
{
	for (const UPCGUtilsDynMeshSelectionFactoryData* Child : ChildFactories)
	{
		OutChildren.Add(Child);
	}
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshCompoundSelectorData::CreateOperationInternal() const
{
	return MakeShared<PCGDynMeshCompoundSelectorPrivate::FDynMeshCompoundSelectorOperation>(this);
}

void UPCGDynMeshCompoundSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}
	TArray<uint32> ChildCrcs;
	ChildCrcs.Reserve(ChildFactories.Num());
	for (const UPCGUtilsDynMeshSelectionFactoryData* Child : ChildFactories)
	{
		ChildCrcs.Add(Child ? Child->GetOrComputeCrc(true).GetValue() : 0);
	}
	PCGUtilsCompoundSelectors::AddToCrc(Ar, Mode, ChildCrcs);
}

#if WITH_EDITOR
FText UPCGDynMeshCompoundSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGUtilsCompoundSelectors::GetModeTitle(Mode);
}

FText UPCGDynMeshCompoundSelectorSettings::GetNodeTooltipText() const
{
	return PCGUtilsCompoundSelectors::MakeTooltip(LOCTEXT("Family", "DynMesh Selector"),
		LOCTEXT("Note", "Combines per vertex, edge or triangle in the consumer's element type (or the fixed Selection "
			"Domain, then converts). Higher-priority inputs are tested first; AND and OR stop testing an element as "
			"soon as its result is known. A bound input makes the output bound to the same mesh."));
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshCompoundSelectorSettings::GetPreconfiguredInfo() const
{
	using namespace PCGUtilsCompoundSelectors;
	const FText& Prefix = PCGDynMeshCompoundSelectorPrivate::PalettePrefix();
	// Indices 0..5 are saved in graphs from before the move: AND (Selector, Selection), OR, NOT. Do not renumber.
	TArray<FPCGPreConfiguredSettingsInfo> Presets = MakeRepresentationPresets(
		MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::And), 0, 1);
	Presets.Append(MakeRepresentationPresets(MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::Or), 2, 3));
	Presets.Append(MakeRepresentationPresets(MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::Not), 4, 5));
	return PCGUtilsPaletteSearch::WithClassKeywords(this, Presets);
}

void UPCGDynMeshCompoundSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	if (ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 0, 1, Representation))
	{
		Mode = EPCGUtilsCompoundSelectorMode::And;
	}
	else if (ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 2, 3, Representation))
	{
		Mode = EPCGUtilsCompoundSelectorMode::Or;
	}
	else if (ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 4, 5, Representation))
	{
		Mode = EPCGUtilsCompoundSelectorMode::Not;
	}
	else
	{
		ensureMsgf(false, TEXT("Unknown DynMesh compound selector preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

const FPCGDataTypeBaseId& UPCGDynMeshCompoundSelectorSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGDynMeshCompoundSelectorSettings::SourceInputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshCompoundSelectorSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	const FName Pin = PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin;
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> Children;
	// Not required here: an empty pin is reported below with the compound's own message.
	PCGUtilsDynMeshFactories::GetInputFactories(InContext, Pin, Children, PCGUtilsDynMeshFactories::GetSelectionFactoryTypes(),
		/*bRequired=*/false);
	if (!PCGUtilsCompoundSelectors::ValidateInputs(InContext, Mode, Children.Num(), Pin,
		PCGUtilsCompoundSelectors::MakePaletteLabel(PCGDynMeshCompoundSelectorPrivate::PalettePrefix(), Mode)))
	{
		return nullptr;
	}

	UPCGDynMeshCompoundSelectorData* Factory = InFactory
		? Cast<UPCGDynMeshCompoundSelectorData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshCompoundSelectorData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->Mode = Mode;
	Factory->ChildFactories = MoveTemp(Children);
	UPCGUtilsDynMeshSelectionFactoryData* Composed = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Super::CreateFactory(InContext, Factory));
	if (!Composed || InFactory || Representation != EPCGUtilsDynMeshSelectionRepresentation::Selector)
	{
		return Composed;
	}
	// A bound input makes the output bound to the same mesh; the compound inside selects exactly as before.
	return PCGUtilsDynMeshBoundSelectors::BindComposition(InContext, Composed,
		PCGUtilsDynMeshBoundSelectors::GatherInputs(InContext, Pin), Pin, PCGUtilsCompoundSelectors::GetModeName(Mode));
}

FPCGDataTypeIdentifier UPCGDynMeshCompoundSelectorSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (!InPin || !InPin->IsOutputPin())
	{
		return Super::GetCurrentPinTypesID(InPin);
	}
	if (InPin->Properties.Label == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin &&
		Representation == EPCGUtilsDynMeshSelectionRepresentation::Selector &&
		PCGUtilsDynMeshBoundSelectors::AnyIncidentEdgeIsBound(this, { PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin }))
	{
		return FPCGDataTypeIdentifier(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
	}
	// Declared types otherwise: the engine's dynamic-pin fallback would copy the first input's type onto every output.
	return InPin->Properties.AllowedTypes;
}

#undef LOCTEXT_NAMESPACE
