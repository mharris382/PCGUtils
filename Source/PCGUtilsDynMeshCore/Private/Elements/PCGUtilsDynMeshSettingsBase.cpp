// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshSettingsBase.h"

#include "PCGPin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsDynMeshSettingsBase)

TArray<FPCGPinProperties> UPCGUtilsDynMeshSettingsBase::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::DynamicMesh).SetRequiredPin();
	return Properties;
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshSettingsBase::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh);
	return Properties;
}
