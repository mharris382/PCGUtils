// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshMerge.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/Registry/PCGDataTypeIdentifier.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynMeshMerge)

#define LOCTEXT_NAMESPACE "PCGDynMeshMerge"

namespace PCGUtilsDynMeshMerge
{
	void Append(UE::Geometry::FDynamicMesh3& Into, TArray<UMaterialInterface*>& IntoMaterials,
		const UE::Geometry::FDynamicMesh3& From, TConstArrayView<TObjectPtr<UMaterialInterface>> FromMaterials)
	{
		using namespace UE::Geometry;
		if (From.TriangleCount() == 0)
		{
			return;
		}

		FDynamicMesh3 Part(From);
		if (!FromMaterials.IsEmpty())
		{
			// Where each of From's materials sits in the merged list. IDs past From's own list are left as they are.
			TArray<int32> NewID;
			NewID.Reserve(FromMaterials.Num());
			bool bChanged = false;
			for (int32 Index = 0; Index < FromMaterials.Num(); ++Index)
			{
				UMaterialInterface* Material = FromMaterials[Index].Get();
				int32 Found = IntoMaterials.Find(Material);
				if (Found == INDEX_NONE)
				{
					Found = IntoMaterials.Add(Material);
				}
				NewID.Add(Found);
				bChanged |= Found != Index;
			}
			if (bChanged)
			{
				if (!Part.HasAttributes())
				{
					Part.EnableAttributes();
				}
				Part.Attributes()->EnableMaterialID();
				FDynamicMeshMaterialAttribute* MaterialIDs = Part.Attributes()->GetMaterialID();
				for (const int32 TriangleID : Part.TriangleIndicesItr())
				{
					const int32 Old = MaterialIDs->GetValue(TriangleID);
					if (NewID.IsValidIndex(Old))
					{
						MaterialIDs->SetValue(TriangleID, NewID[Old]);
					}
				}
			}
		}

		// AppendWithOffsets only carries what the destination already has, so the destination gains what Part has and it
		// lacks. Done by hand: FDynamicMesh3::EnableMatchingAttributes reset the destination's material IDs here
		// (PCGUtils.DynMesh.MergeNode.MeshesKeepTheirMaterials fails with it).
		if (Part.HasTriangleGroups() && !Into.HasTriangleGroups())
		{
			Into.EnableTriangleGroups();
		}
		if (Part.HasAttributes())
		{
			if (!Into.HasAttributes())
			{
				Into.EnableAttributes();
			}
			FDynamicMeshAttributeSet& To = *Into.Attributes();
			const FDynamicMeshAttributeSet& FromSet = *Part.Attributes();
			if (FromSet.NumUVLayers() > To.NumUVLayers())
			{
				To.SetNumUVLayers(FromSet.NumUVLayers());
			}
			if (FromSet.NumNormalLayers() > To.NumNormalLayers())
			{
				To.SetNumNormalLayers(FromSet.NumNormalLayers());
			}
			if (FromSet.HasPrimaryColors() && !To.HasPrimaryColors())
			{
				To.EnablePrimaryColors();
			}
			if (FromSet.HasMaterialID() && !To.HasMaterialID())
			{
				To.EnableMaterialID();
			}
			const int32 ExistingLayers = To.NumPolygroupLayers();
			if (FromSet.NumPolygroupLayers() > ExistingLayers)
			{
				To.SetNumPolygroupLayers(FromSet.NumPolygroupLayers());
				for (int32 Layer = ExistingLayers; Layer < To.NumPolygroupLayers(); ++Layer)
				{
					To.GetPolygroupLayer(Layer)->Initialize(0);
					To.GetPolygroupLayer(Layer)->SetName(FromSet.GetPolygroupLayer(Layer)->GetName());
				}
			}
		}
		Into.AppendWithOffsets(Part);
	}
}

namespace
{
	TArray<UMaterialInterface*> MergeRawMaterials(const UPCGDynamicMeshData* Data)
	{
		TArray<UMaterialInterface*> Out;
		Out.Reserve(Data->GetMaterials().Num());
		for (const TObjectPtr<UMaterialInterface>& Material : Data->GetMaterials())
		{
			Out.Add(Material.Get());
		}
		return Out;
	}

	/** Appends From's mesh and materials to Into's. */
	void MergeAppendData(UPCGDynamicMeshData* Into, const UPCGDynamicMeshData* From)
	{
		const UDynamicMesh* FromMesh = From ? From->GetDynamicMesh() : nullptr;
		if (!Into || !Into->GetDynamicMesh() || !FromMesh || !FromMesh->GetMeshPtr())
		{
			return;
		}
		TArray<UMaterialInterface*> Materials = MergeRawMaterials(Into);
		Into->GetMutableDynamicMesh()->EditMesh([&Materials, From, FromMesh](UE::Geometry::FDynamicMesh3& Mesh)
		{
			PCGUtilsDynMeshMerge::Append(Mesh, Materials, *FromMesh->GetMeshPtr(), From->GetMaterials());
		});
		Into->SetMaterials(MoveTemp(Materials));
	}

	class FMergeBuilderOperation final : public FPCGUtilsDynMeshBuilderOperation
	{
	public:
		explicit FMergeBuilderOperation(const UPCGDynMeshMergeBuilderData* InData) : Data(InData) {}

		virtual bool Prepare() override
		{
			for (int32 Index = 0; Index < Data->Sources.Num(); ++Index)
			{
				const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Child =
					Data->Sources[Index] ? Data->Sources[Index]->CreateOperation(Context) : nullptr;
				if (!Child.IsValid())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ChildFailed",
						"DynMesh | Merge: merged Builder {0} could not be prepared."), FText::AsNumber(Index)), Context);
					return false;
				}
				Children.Add(Child);
			}
			return !Children.IsEmpty();
		}

		virtual bool Build(const FPCGUtilsDynMeshBuildContext& BuildContext, FPCGUtilsDynMeshBuildResult& OutResult) const override
		{
			bool bAny = false;
			for (const TSharedPtr<FPCGUtilsDynMeshBuilderOperation>& Child : Children)
			{
				// Every child gets the seed as it is, so each fits itself exactly as it would alone.
				FPCGUtilsDynMeshBuildResult Part;
				if (!Child->Build(BuildContext, Part) || !Part.IsValid())
				{
					continue;
				}
				if (!bAny)
				{
					// The first child's mesh becomes the result, and its Builder frame the merged Builder's frame.
					OutResult = Part;
					bAny = true;
				}
				else
				{
					MergeAppendData(OutResult.MeshData, Part.MeshData);
				}
			}
			// A selection names elements of one child; it does not describe the merged mesh.
			OutResult.ClearSelection();
			return bAny;
		}

	private:
		const UPCGDynMeshMergeBuilderData* Data = nullptr;
		TArray<TSharedPtr<FPCGUtilsDynMeshBuilderOperation>> Children;
	};
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGDynMeshMergeBuilderData::CreateOperationInternal() const
{
	return MakeShared<FMergeBuilderOperation>(this);
}

void UPCGDynMeshMergeBuilderData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}
	int32 Num = Sources.Num();
	Ar << Num;
	for (const TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>& Source : Sources)
	{
		uint32 SourceCrc = Source ? Source->GetOrComputeCrc(true).GetValue() : 0;
		Ar << SourceCrc;
	}
}

#if WITH_EDITOR
FText UPCGDynMeshMergeSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Merge");
}

FText UPCGDynMeshMergeSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Merges everything connected into one, as separate geometry in one mesh: no Boolean and no welding. DynMesh data "
		"becomes one DynMesh, which keeps the first input's attributes and tags. Builders become one Builder: for each "
		"seed every merged Builder is built against that seed with its own fitting, as it would be alone, and the "
		"results are appended. Materials are combined, so every part keeps its own. Connect DynMesh data or Builders, "
		"not both.");
}
#endif

FPCGDataTypeIdentifier UPCGDynMeshMergeSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (InPin && InPin->IsOutputPin() && InPin->Properties.Label == PCGDynMeshMergeConstants::OutputPin)
	{
		const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
		const FPCGDataTypeIdentifier Connected = GetTypeUnionIDOfIncidentEdges(PCGDynMeshMergeConstants::InputPin);
		if (Connected.IsValid())
		{
			return Connected.Intersects(BuilderType) ? BuilderType : FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh);
		}
		return InPin->Properties.AllowedTypes;
	}
	return Super::GetCurrentPinTypesID(InPin);
}

TArray<FPCGPinProperties> UPCGDynMeshMergeSettings::InputPinProperties() const
{
	FPCGDataTypeIdentifier Types(EPCGDataType::DynamicMesh);
	Types |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshMergeConstants::InputPin, MoveTemp(Types), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("InTooltip", "The DynMesh data to merge into one DynMesh, or the Builders to merge into one Builder. Merged in "
			"connection order.")).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshMergeSettings::OutputPinProperties() const
{
	FPCGDataTypeIdentifier Types(EPCGDataType::DynamicMesh);
	Types |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGDynMeshMergeConstants::OutputPin, MoveTemp(Types), true, false,
		LOCTEXT("OutTooltip", "One DynMesh, or one Builder when Builders were connected."));
	return Pins;
}

FPCGElementPtr UPCGDynMeshMergeSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshMergeElement>();
}

bool FPCGDynMeshMergeElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGDynMeshMergeConstants::InputPin);

	TArray<const UPCGUtilsDynMeshBuilderFactoryData*> Builders;
	TArray<const UPCGDynamicMeshData*> Meshes;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<const UPCGUtilsDynMeshBuilderFactoryData>(Inputs[Index].Data))
		{
			Builders.Add(Builder);
		}
		else if (const UPCGDynamicMeshData* Mesh = Cast<const UPCGDynamicMeshData>(Inputs[Index].Data))
		{
			Meshes.Add(Mesh);
		}
		else
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WrongType",
				"DynMesh | Merge: input {0} is neither DynMesh data nor a Builder."), FText::AsNumber(Index)), Context);
			return true;
		}
	}
	if (Inputs.IsEmpty())
	{
		return true;
	}
	if (!Builders.IsEmpty() && !Meshes.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("Mixed",
			"DynMesh | Merge: In holds {0} DynMesh data and {1} Builder(s); it merges one kind at a time. Realize the Builders "
			"first to merge them as meshes."), FText::AsNumber(Meshes.Num()), FText::AsNumber(Builders.Num())), Context);
		return true;
	}

	// The result keeps the first input's tags.
	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Inputs[0]);
	Output.Pin = PCGDynMeshMergeConstants::OutputPin;
	if (Inputs.Num() == 1)
	{
		// One input is already merged.
		return true;
	}

	if (!Builders.IsEmpty())
	{
		UPCGDynMeshMergeBuilderData* Merged = FPCGContext::NewObject_AnyThread<UPCGDynMeshMergeBuilderData>(Context);
		for (const UPCGUtilsDynMeshBuilderFactoryData* Builder : Builders)
		{
			Merged->Sources.Add(Builder);
		}
		Output.Data = Merged;
		return true;
	}

	// The first input, copied with its attributes and tags, then every other mesh appended to it.
	UPCGDynamicMeshData* Merged = Cast<UPCGDynamicMeshData>(Meshes[0]->DuplicateData(Context));
	if (!Merged)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("CopyFailed", "DynMesh | Merge: input 0 could not be copied."), Context);
		Context->OutputData.TaggedData.Pop();
		return true;
	}
	for (int32 Index = 1; Index < Meshes.Num(); ++Index)
	{
		MergeAppendData(Merged, Meshes[Index]);
	}
	Output.Data = Merged;
	return true;
}

#undef LOCTEXT_NAMESPACE
