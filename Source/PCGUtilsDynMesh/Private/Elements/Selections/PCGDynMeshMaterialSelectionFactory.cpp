// Copyright Max Harris

#include "Elements/Selections/PCGDynMeshMaterialSelectionFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshMaterialSelectionFactory"

namespace
{
	/**
	 * The root of a material's parent chain: the material itself for a UMaterial, the parent material for an
	 * instance. Walks UMaterialInstance::Parent directly rather than calling GetBaseMaterial(), whose re-entrance
	 * guard writes a flag on the instance and is not safe when parallel selector evaluations share a material.
	 */
	const UMaterialInterface* MaterialSelectionBaseOf(const UMaterialInterface* Material)
	{
		const UMaterialInterface* Current = Material;
		// A parent cycle is invalid content; stop rather than loop.
		for (int32 Depth = 0; Current && Depth < 64; ++Depth)
		{
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
			if (!Instance)
			{
				return Current;
			}
			Current = Instance->Parent;
		}
		return nullptr;
	}

	FText MaterialSelectionMatchText(EPCGUtilsDynMeshMaterialMatch Match)
	{
		return StaticEnum<EPCGUtilsDynMeshMaterialMatch>()->GetDisplayNameTextByValue(static_cast<int64>(Match));
	}

	class FMaterialSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FMaterialSelectionOperation(const UPCGDynMeshMaterialSelectionFactoryData& Data)
			: Material(Data.Material), Match(Data.Match), MaterialSlot(Data.MaterialSlot),
			  PreparedConstantMaterial(Data.PreparedConstantMaterial)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InContext)) { return false; }
			MaterialIDs = nullptr;
			SlotMatches.Reset();

			const UE::Geometry::FDynamicMesh3& Mesh = InContext.Mesh;
			if (Mesh.HasAttributes() && Mesh.Attributes()->HasMaterialID())
			{
				MaterialIDs = Mesh.Attributes()->GetMaterialID();
			}

			const UPCGDynamicMeshData* MeshData = InContext.MeshData;
			const int32 NumMaterials = MeshData ? MeshData->GetMaterials().Num() : 0;

			if (Match == EPCGUtilsDynMeshMaterialMatch::SlotIndex)
			{
				if (MaterialSlot < 0)
				{
					return Fail(FText::Format(LOCTEXT("NegativeSlot",
						"Material Slot {0} is negative; slots start at 0."), FText::AsNumber(MaterialSlot)));
				}
				if (NumMaterials > 0 && MaterialSlot >= NumMaterials)
				{
					return Fail(FText::Format(LOCTEXT("SlotOutOfRange",
						"Material Slot {0} is outside the mesh's {1} materials (slots 0 to {2})."),
						FText::AsNumber(MaterialSlot), FText::AsNumber(NumMaterials), FText::AsNumber(NumMaterials - 1)));
				}
				return true;
			}

			if (!MeshData)
			{
				return Fail(FText::Format(LOCTEXT("NoMeshData",
					"Match is {0}, which reads the DynMesh data's material list, but this mesh has no DynMesh data. Use Match Slot Index."),
					MaterialSelectionMatchText(Match)));
			}

			FSoftObjectPath Target;
			FText ReadError;
			if (!Material.TryReadDataValue(MeshData, Target, ReadError, LOCTEXT("MaterialLabel", "Material")))
			{
				return Fail(ReadError);
			}
			if (Target.IsNull())
			{
				return Fail(Material.IsConstant()
					? LOCTEXT("ConstantUnset", "Material is not set. Pick a material, or set Match to Slot Index.")
					: FText::Format(LOCTEXT("AttributeEmpty", "Material attribute '{0}' holds an empty path."),
						FText::FromString(Material.Attribute.ToString())));
			}

			const TArray<TObjectPtr<UMaterialInterface>>& Materials = MeshData->GetMaterials();
			SlotMatches.SetNumZeroed(Materials.Num());

			if (Match == EPCGUtilsDynMeshMaterialMatch::ExactMaterial)
			{
				// Path comparison: no load, and the mesh's own materials are already in memory.
				for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
				{
					const UMaterialInterface* SlotMaterial = Materials[Slot];
					SlotMatches[Slot] = SlotMaterial && FSoftObjectPath(SlotMaterial) == Target;
				}
				return true;
			}

			// Same Base Material: the target must be a loaded material. Look for it without loading anything.
			const UMaterialInterface* TargetMaterial = nullptr;
			if (Material.IsConstant() && PreparedConstantMaterial && FSoftObjectPath(PreparedConstantMaterial) == Target)
			{
				TargetMaterial = PreparedConstantMaterial;
			}
			for (int32 Slot = 0; !TargetMaterial && Slot < Materials.Num(); ++Slot)
			{
				if (Materials[Slot] && FSoftObjectPath(Materials[Slot].Get()) == Target)
				{
					TargetMaterial = Materials[Slot];
				}
			}
			if (!TargetMaterial)
			{
				const UObject* Resolved = Target.ResolveObject();
				if (!Resolved)
				{
					return Fail(FText::Format(LOCTEXT("NotLoaded",
						"Same Base Material needs material '{0}' loaded, and it is not: it is neither one of the mesh's materials nor in memory. Load it first, or use Match Exact Material."),
						FText::FromString(Target.ToString())));
				}
				TargetMaterial = Cast<UMaterialInterface>(Resolved);
				if (!TargetMaterial)
				{
					return Fail(FText::Format(LOCTEXT("NotAMaterial",
						"Material '{0}' is a {1}, not a material."),
						FText::FromString(Target.ToString()), FText::FromString(Resolved->GetClass()->GetName())));
				}
			}

			const UMaterialInterface* TargetBase = MaterialSelectionBaseOf(TargetMaterial);
			if (!TargetBase)
			{
				return Fail(FText::Format(LOCTEXT("NoBase",
					"Material '{0}' has no base material (its parent chain ends in an empty parent)."),
					FText::FromString(Target.ToString())));
			}
			for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
			{
				SlotMatches[Slot] = Materials[Slot] && MaterialSelectionBaseOf(Materials[Slot]) == TargetBase;
			}
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			if (!SelectionContext->Mesh.IsTriangle(ElementID)) { return false; }
			const int32 Slot = MaterialIDs ? MaterialIDs->GetValue(ElementID) : 0;
			if (Match == EPCGUtilsDynMeshMaterialMatch::SlotIndex)
			{
				return Slot == MaterialSlot;
			}
			return SlotMatches.IsValidIndex(Slot) && SlotMatches[Slot];
		}

	private:
		bool Fail(const FText& Reason) const
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ErrorPrefix", "Select | By Material: {0}"), Reason), Context);
			return false;
		}

		FPCGUtilsInputShorthandMaterial Material;
		EPCGUtilsDynMeshMaterialMatch Match;
		int32 MaterialSlot;
		const UMaterialInterface* PreparedConstantMaterial = nullptr;
		const UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = nullptr;
		TArray<bool> SlotMatches;
	};
}

bool UPCGDynMeshMaterialSelectionFactoryData::Prepare(FPCGContext* InContext)
{
	if (!Super::Prepare(InContext)) { return false; }
	PreparedConstantMaterial = nullptr;
	if (Match != EPCGUtilsDynMeshMaterialMatch::SameBaseMaterial || !Material.IsConstant() || Material.Constant.IsNull())
	{
		return true;
	}
	// The authoring node runs on the game thread, the only place a load is allowed. Elsewhere take what is loaded;
	// evaluation then reports a material that is not.
	PreparedConstantMaterial = IsInGameThread() ? Material.Constant.LoadSynchronous() : Material.Constant.Get();
	if (!PreparedConstantMaterial && IsInGameThread())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LoadFailed",
			"Select | By Material: Material '{0}' could not be loaded."),
			FText::FromString(Material.Constant.ToSoftObjectPath().ToString())), InContext);
		return false;
	}
	return true;
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshMaterialSelectionFactoryData::CreateNativeOperationInternal() const
{
	return MakeShared<FMaterialSelectionOperation>(*this);
}

void UPCGDynMeshMaterialSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 InputMode = static_cast<uint8>(Material.Input);
		FString AttributeText = Material.Attribute.ToString();
		FString ConstantPath = Material.Constant.ToSoftObjectPath().ToString();
		uint8 MatchMode = static_cast<uint8>(Match);
		int32 Slot = MaterialSlot;
		Ar << InputMode << AttributeText << ConstantPath << MatchMode << Slot;
	}
}

UPCGDynMeshMaterialSelectionFactoryProviderSettings::UPCGDynMeshMaterialSelectionFactoryProviderSettings()
{
	Material.Attribute.Update(TEXT("@Data.Material"));
}

#if WITH_EDITOR
FText UPCGDynMeshMaterialSelectionFactoryProviderSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Select | By Material");
}

FText UPCGDynMeshMaterialSelectionFactoryProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Selects the triangles whose material matches: the same asset, any material sharing its base material, or one material slot. A triangle's material is the mesh's material list at its material ID; a mesh with no material IDs has every triangle in slot 0. Selects faces and automatically converts to vertices or edges when requested. A material no triangle uses selects nothing.");
}
#endif

FString UPCGDynMeshMaterialSelectionFactoryProviderSettings::GetAdditionalTitleInformation() const
{
	if (Match == EPCGUtilsDynMeshMaterialMatch::SlotIndex)
	{
		return FString::Printf(TEXT("Slot %d"), MaterialSlot);
	}
	FString Name;
	if (Material.IsConstant())
	{
		Name = Material.Constant.IsNull() ? FString() : Material.Constant.GetAssetName();
	}
	else
	{
		Name = Material.Attribute.ToString();
	}
	if (Name.IsEmpty() || Match == EPCGUtilsDynMeshMaterialMatch::ExactMaterial)
	{
		return Name;
	}
	return FString::Printf(TEXT("Base of %s"), *Name);
}

const FPCGDataTypeBaseId& UPCGDynMeshMaterialSelectionFactoryProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshMaterialSelectionFactoryProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	auto* Factory = InFactory ? Cast<UPCGDynMeshMaterialSelectionFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshMaterialSelectionFactoryData>(InContext);
	if (!Factory) { return nullptr; }
	Factory->Priority = Priority;
	Factory->Material = Material;
	Factory->Match = Match;
	Factory->MaterialSlot = MaterialSlot;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
