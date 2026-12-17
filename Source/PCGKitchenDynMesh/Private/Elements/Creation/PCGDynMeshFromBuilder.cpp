// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshFromBuilder.h"

#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "PCGContext.h"
#include "PCGPin.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshFromBuilder"

#if WITH_EDITOR
FText UPCGDynMeshFromBuilderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | From Builder");
}

FText UPCGDynMeshFromBuilderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Turns Builders into DynMesh data as authored: no seed points and no fitting, so every leaf keeps its authored "
		"size. The Builder's origin sits at the actor (Actor Local) or at the world origin (World). To place Builders "
		"on points instead, use DynMesh | Copy Builders.");
}
#endif

FString UPCGDynMeshFromBuilderSettings::GetAdditionalTitleInformation() const
{
	FString Info;
	if (Space == EPCGUtilsDynMeshBuilderSpace::World)
	{
		Info = TEXT("World");
	}
	if (bOnePerBuilder)
	{
		Info += Info.IsEmpty() ? TEXT("Per Builder") : TEXT(", Per Builder");
	}
	return Info;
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
		LOCTEXT("NodeName", "From Builder"));
	return true;
}

#undef LOCTEXT_NAMESPACE
