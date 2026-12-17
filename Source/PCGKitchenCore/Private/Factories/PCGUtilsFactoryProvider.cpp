// Copyright Max Harris
// Shared factory infrastructure; intentionally independent of every domain module.
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#include "Factories/PCGUtilsFactoryProvider.h"

#include "Factories/PCGUtilsFactoryData.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsFactoryProvider"

#if WITH_EDITOR
FText UPCGUtilsFactoryProviderSettings::GetDefaultNodeTitle() const
{
	const FText Title = GetUndecoratedNodeTitle();

	// The palette builds its entries (and their search text) from the class default object: keep it plain.
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return Title;
	}

	const bool bInverted = IsNodeTitleInverted();
	const FString Glyph = GetNodeTitleDomainGlyph();
	if (!bInverted && Glyph.IsEmpty())
	{
		return Title;
	}

	FString Decorated = Title.ToString();
	if (bInverted)
	{
		Decorated = FString(PCGUtilsNodeTitleMarks::InvertedFlag) + TEXT(" ") + Decorated;
	}
	if (!Glyph.IsEmpty())
	{
		Decorated += TEXT(" ") + Glyph;
	}
	return FText::FromString(Decorated);
}

EPCGChangeType UPCGUtilsFactoryProviderSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);
	if (IsNodeTitleDecorationProperty(InPropertyName))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}
#endif

TArray<FPCGPinProperties> UPCGUtilsFactoryProviderSettings::InputPinProperties() const
{
	return {};
}

TArray<FPCGPinProperties> UPCGUtilsFactoryProviderSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(GetMainOutputPin(), GetFactoryTypeId(), false, false).SetRequiredPin();
	return Pins;
}

FPCGElementPtr UPCGUtilsFactoryProviderSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsFactoryProviderElement>();
}

bool FPCGUtilsFactoryProviderElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsFactoryProviderSettings* Settings = Context->GetInputSettings<UPCGUtilsFactoryProviderSettings>();
	check(Settings);

	TArray<UPCGUtilsFactoryData*> Factories;
	Settings->CreateFactoriesBase(Context, Factories);
	if (Factories.IsEmpty())
	{
		return true;
	}

	for (UPCGUtilsFactoryData* Factory : Factories)
	{
		if (!Factory->Prepare(Context))
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("FactoryPreparationFailed", "Preparation failed."), Context);
			return true;
		}
	}

	const FName SourcePin = Settings->GetOutputSourcePin();
	const TArray<FPCGTaggedData> Sources = SourcePin.IsNone() ? TArray<FPCGTaggedData>() : Context->InputData.GetInputsByPin(SourcePin);
	const TArray<FPCGPinProperties> InputPins = Settings->InputPinProperties();
	for (int32 Index = 0; Index < Factories.Num(); ++Index)
	{
		UPCGUtilsFactoryData* Factory = Factories[Index];
		for (const FPCGPinProperties& InputPin : InputPins)
		{
			for (const FPCGTaggedData& TaggedData : Context->InputData.GetInputsByPin(InputPin.Label))
			{
				Factory->AddDataDependency(TaggedData.Data);
			}
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
		// One output per source data: each keeps its own source's tags.
		if (Sources.Num() == Factories.Num())
		{
			Output = Sources[Index];
		}
		Output.Data = Factory;
		Output.Pin = Settings->GetMainOutputPin();
	}
	return true;
}

bool FPCGUtilsFactoryProviderElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	const UPCGUtilsFactoryProviderSettings* Settings =
		Context ? Context->GetInputSettings<UPCGUtilsFactoryProviderSettings>() : nullptr;
	return Settings && Settings->RequiresMainThread(Context);
}

void FPCGUtilsFactoryProviderElement::DisabledPassThroughData(FPCGContext* Context) const
{
	Context->OutputData.TaggedData.Reset();
}

#undef LOCTEXT_NAMESPACE
