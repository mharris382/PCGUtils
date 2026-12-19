// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshFromBuilder.h"

#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshFromBuilder"

#if WITH_EDITOR
FText UPCGDynMeshFromBuilderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Builder | To DynMesh");
}

FText UPCGDynMeshFromBuilderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Turns Builders into DynMesh data as authored: no seed points and no fitting, so every leaf keeps its authored "
		"size. One DynMesh per Builder, with the Builder's origin at the actor. To place Builders on points instead, use "
		"DynMesh | Copy Builders.");
}
#endif

void UPCGDynMeshFromBuilderSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Before the saved properties are read: a value equal to the old default was not saved, any other overwrites this.
	// Only for real loads of saved data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::FromBuilderOnePerBuilder)
	{
		bOnePerBuilder = false;
	}
	Super::Serialize(Ar);
}

TArray<FPCGPinProperties> UPCGDynMeshFromBuilderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin,
		FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshFromBuilderSettings::OutputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true)};
}

FPCGElementPtr UPCGDynMeshFromBuilderSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshFromBuilderElement>();
}

bool FPCGDynMeshFromBuilderElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshFromBuilderElement::ExecuteInternal);
	check(Context);

	const UPCGDynMeshFromBuilderSettings* Settings = Context->GetInputSettings<UPCGDynMeshFromBuilderSettings>();
	check(Settings);

	// The one seedless realisation Copy Builders (No Seeds), To Points and the Builder preview share.
	PCGUtilsDynMeshBuilderRealization::RealizeWithoutSeeds(
		Context, Settings->Space,
		Settings->bOnePerBuilder ? EPCGUtilsDynMeshBuilderOutputMode::PerBuilder : EPCGUtilsDynMeshBuilderOutputMode::Single,
		LOCTEXT("NodeName", "Builder | To DynMesh"));
	return true;
}

#undef LOCTEXT_NAMESPACE
