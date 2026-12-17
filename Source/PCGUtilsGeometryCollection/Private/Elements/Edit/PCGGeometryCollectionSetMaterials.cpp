// Copyright Max Harris

#include "Elements/Edit/PCGGeometryCollectionSetMaterials.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGeometryCollectionSetMaterials"

namespace
{
	/** Reads and loads one of the two materials. False, already logged, when this GC must be skipped. */
	bool ResolveGeometryCollectionMaterial(const FPCGUtilsInputShorthandMaterial& InSetting, const FText& InLabel,
		const UPCGGeometryCollectionData* InData, int32 InDataIndex, FPCGContext* InContext, UMaterialInterface*& OutMaterial)
	{
		FSoftObjectPath Path;
		FText Error;
		if (!InSetting.TryReadDataValue(InData, Path, Error, InLabel, InDataIndex))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ReadFailed", "GC | Set Materials: {0}"), Error), InContext);
			return false;
		}
		if (Path.IsNull())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoMaterial",
				"GC | Set Materials (GC input {0}): {1} is ticked but empty. Pick a material, or untick it."),
				FText::AsNumber(InDataIndex), InLabel), InContext);
			return false;
		}
		UObject* Loaded = Path.TryLoad();
		OutMaterial = Cast<UMaterialInterface>(Loaded);
		if (!OutMaterial)
		{
			PCGLog::LogErrorOnGraph(Loaded
				? FText::Format(LOCTEXT("NotAMaterial", "GC | Set Materials (GC input {0}): {1} is '{2}', which is a {3}, not a material."),
					FText::AsNumber(InDataIndex), InLabel, FText::FromString(Path.ToString()), FText::FromString(Loaded->GetClass()->GetName()))
				: FText::Format(LOCTEXT("NotLoaded", "GC | Set Materials (GC input {0}): {1} '{2}' could not be loaded."),
					FText::AsNumber(InDataIndex), InLabel, FText::FromString(Path.ToString())), InContext);
			return false;
		}
		return true;
	}
}

UPCGGeometryCollectionSetMaterialsSettings::UPCGGeometryCollectionSetMaterialsSettings()
{
	// A bare name on a GC means its Bones domain, and these are read once per GC.
	InteriorMaterial.Attribute.SetDomainName(PCGDataConstants::DataDomainName);
	ExteriorMaterial.Attribute.SetDomainName(PCGDataConstants::DataDomainName);
}

#if WITH_EDITOR
FText UPCGGeometryCollectionSetMaterialsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Set Materials");
}

FText UPCGGeometryCollectionSetMaterialsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Gives the interior faces (made by cuts) and the exterior faces (the original surface) a material each. Only the "
		"ticked one changes.\n\n"
		"The interior material is remembered: faces that later GC | Fracture nodes cut from these bones get it as well, "
		"so one node before the first fracture is enough. With a Selection, only the selected bones and the pieces under "
		"them change. Materials already in the list stay there.");
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionSetMaterialsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionSetMaterialsConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	Pins.Emplace(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("SelectionTooltip", "Bones to change, with the pieces under them. Empty: every bone."));
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionSetMaterialsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGGeometryCollectionSetMaterialsConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionSetMaterialsSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionSetMaterialsElement>();
}

bool FPCGGeometryCollectionSetMaterialsElement::ExecuteInternal(FPCGContext* Context) const
{
	namespace Materials = PCGUtilsGeometryCollectionMaterials;

	check(Context);
	const UPCGGeometryCollectionSetMaterialsSettings* Settings = Context->GetInputSettings<UPCGGeometryCollectionSetMaterialsSettings>();
	check(Settings);

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGGeometryCollectionSetMaterialsConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("InvalidInput", "GC | Set Materials: GC input {0} holds no Geometry Collection and was skipped."),
				FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		UMaterialInterface* Interior = nullptr;
		UMaterialInterface* Exterior = nullptr;
		if ((Settings->bSetInteriorMaterial && !ResolveGeometryCollectionMaterial(
				Settings->InteriorMaterial, LOCTEXT("Interior", "Interior Material"), InputData, DataIndex, Context, Interior))
			|| (Settings->bSetExteriorMaterial && !ResolveGeometryCollectionMaterial(
				Settings->ExteriorMaterial, LOCTEXT("Exterior", "Exterior Material"), InputData, DataIndex, Context, Exterior)))
		{
			continue;
		}

		TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();
		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, *Collection);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, EvaluationContext,
				/*bRequired=*/false, Selection, bHasSelection))
			{
				continue;
			}
		}

		// The selected bones and everything under them. A bone's own flag is inherited from any selected ancestor.
		TArray<int32> Bones;
		for (int32 Bone = 0; Bone < Collection->NumElements(FGeometryCollection::TransformGroup); ++Bone)
		{
			bool bChosen = !bHasSelection;
			for (int32 Ancestor = Bone; !bChosen && Ancestor != INDEX_NONE; Ancestor = Collection->Parent[Ancestor])
			{
				bChosen = Selection.IsSelected(Ancestor);
			}
			if (bChosen)
			{
				Bones.Add(Bone);
			}
		}

		if (Bones.IsEmpty() || (!Interior && !Exterior))
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = PCGGeometryCollectionSetMaterialsConstants::CollectionOutputPin;
			continue;
		}

		TArray<TObjectPtr<UMaterialInterface>> MaterialList = InputData->GetMaterials();
		// Faces can use slots the list does not reach (a mesh without materials uses slot 0). Keep those slots empty, or a
		// material added there would show on them too.
		for (int32 Face = 0; Face < Collection->NumElements(FGeometryCollection::FacesGroup); ++Face)
		{
			if (Collection->MaterialID[Face] >= MaterialList.Num())
			{
				MaterialList.SetNum(Collection->MaterialID[Face] + 1);
			}
		}
		const int32 InteriorSlot = Interior ? Materials::FindOrAddSlot(MaterialList, Interior) : INDEX_NONE;
		const int32 ExteriorSlot = Exterior ? Materials::FindOrAddSlot(MaterialList, Exterior) : INDEX_NONE;

		int32 NumInterior = 0;
		int32 NumExterior = 0;
		for (const int32 Bone : Bones)
		{
			if (Interior)
			{
				NumInterior += Materials::SetFaceSlot(*Collection, Bone, /*bInInterior=*/true, InteriorSlot);
				Materials::SetInteriorSlot(*Collection, Bone, InteriorSlot);
			}
			if (Exterior)
			{
				NumExterior += Materials::SetFaceSlot(*Collection, Bone, /*bInInterior=*/false, ExteriorSlot);
			}
		}

		FPCGUtilsGeometryCollectionMutationResult Mutation;
		Mutation.bGeometryChanged = true;
		UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(
			Context, InputData, Collection, Mutation);
		if (!OutputData)
		{
			continue;
		}
		OutputData->SetMaterials(MoveTemp(MaterialList));

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionSetMaterialsConstants::CollectionOutputPin;

		UE_LOG(LogPCGUtilsGeometryCollection, Log,
			TEXT("GC | Set Materials: %d bone(s), %d interior and %d exterior face(s) moved to another slot."),
			Bones.Num(), NumInterior, NumExterior);
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
