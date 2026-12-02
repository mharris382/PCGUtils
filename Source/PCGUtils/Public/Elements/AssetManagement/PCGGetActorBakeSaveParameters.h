// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PCGElement.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGGetActorBakeSaveParameters.generated.h"

class AActor;

/** Where Write Save Parameters takes the base asset name and folder from. */
UENUM(BlueprintType)
enum class EPCGUtilsSaveParametersSource : uint8
{
	/** Use the source actor's BakeSettings property when it has one; otherwise use the node's Default Save Path and Default Base Name. */
	PreferBakeSettings UMETA(DisplayName = "Bake Settings, Else Node"),
	/** Ignore any BakeSettings property and always use the node's Default Save Path and Default Base Name. */
	NodeSettings UMETA(DisplayName = "Node Settings"),
	/** Require a source actor with a BakeSettings property; error when there is none (the original Get Actor Bake Save Parameters behaviour). */
	RequireBakeSettings UMETA(DisplayName = "Bake Settings Required")
};

/**
 * Works out the asset name, folder and soft reference a baked asset is saved under, without saving or loading it.
 *
 * Two palette entries share this class:
 *  - Param | Write Save Parameters: one typeless In/Out pair. Each input is output with AssetName, AssetPath and
 *    Asset added to its @Data, everything else on it preserved. Pins take the type of whatever is connected.
 *  - Param | Get Actor Bake Save Parameters: no input; one Attribute Set read from the actor's BakeSettings.
 *
 * The base name and folder come from a BakeSettings property (FPCGUtilsBakeSettings, found by reflection on any
 * actor class) or from the node's fallback settings, chosen by Save Parameters Source.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), meta=(Keywords="Bake Settings Save Name Path Asset Label Write Get Actor Parameters"))
class PCGUTILS_API UPCGGetActorBakeSaveParametersSettings : public UPCGSettings
{
	GENERATED_BODY()
public:
	//~Begin UObject interface
	virtual void PostLoad() override;
	virtual void Serialize(FArchive& Ar) override;
	//~End UObject interface

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Params); }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual bool HasDynamicPins() const override { return bUseInputData && bWriteToDataDomain; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	/** Palette entries, in serialized order: append, never reorder. */
	enum class EPreset : int32 { GetActorBakeSaveParameters = 0, WriteSaveParameters = 1 };

	/**
	 * What a node saved before Save Parameters Source existed must keep doing: require bake settings, and ignore
	 * Asset Label in input mode (it was hidden there). PostLoad applies it to such nodes; public for tests.
	 */
	void ApplyLegacyLoadDefaults();

	/** Take data on In: one output per input dataset. Disabled: no data input, one Attribute Set. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	bool bUseInputData = false;

	/** Output each input with the three attributes added to @Data (pass-through, typeless pins). Disabled: one single-row Attribute Set per input, with regular attributes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(EditCondition="bUseInputData", EditConditionHides))
	bool bWriteToDataDomain = false;

	/** Use the original PCG component's owner, including when executing on a partition component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bUseSelf = true;

	/** Loaded source actor, optionally containing an FPCGUtilsBakeSettings property named BakeSettings. Never loads another level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="!bUseSelf", EditConditionHides))
	TSoftObjectPtr<AActor> SourceActor;

	/**
	 * Optional. Read the source actor per input from a @Data attribute (Soft Object Path or String naming a loaded
	 * actor), instead of Self / Source Actor. An input without the attribute uses Self / Source Actor; one whose
	 * value does not resolve to a loaded actor is an error for that input. Matches GetActorPropertyRef, which tries
	 * @Data.ActorReference first.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bUseInputData", EditConditionHides))
	bool bReadSourceActorFromData = false;

	/** Optional @Data attribute, Soft Object Path or String, naming the source actor for that input. Read only on @Data; write the name without @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bUseInputData && bReadSourceActorFromData", EditConditionHides))
	FName SourceActorAttributeName = TEXT("ActorReference");

	/**
	 * Where the base name and folder come from. Bake Settings, Else Node: the source actor's BakeSettings when it has
	 * that property, otherwise the node's Default Save Path and Default Base Name (a plain PCG component in a level
	 * works). Node Settings: always the node's. Bake Settings Required: error when the actor or property is missing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsSaveParametersSource SaveParametersSource = EPCGUtilsSaveParametersSource::PreferBakeSettings;

	/**
	 * Folder used when no BakeSettings are used: a long package path such as /Game/Baked. Empty uses Project
	 * Settings > PCGUtils > Default Asset Save Path (/Game/_Generated by default).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="SaveParametersSource != EPCGUtilsSaveParametersSource::RequireBakeSettings", EditConditionHides))
	FString DefaultSavePath;

	/**
	 * Base asset name used when no BakeSettings are used. Empty derives one per source: {ActorLabel}_{GraphName}_{Id},
	 * where Id is 8 hex digits hashed from the actor's GUID (its path outside the editor) and the PCG component's
	 * name, so two actors, or two components on one actor, never share a name by default. Characters other than
	 * letters, digits, '_' and '-' become '_'.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="SaveParametersSource != EPCGUtilsSaveParametersSource::RequireBakeSettings", EditConditionHides))
	FString DefaultBaseName;

	/**
	 * Optional String appended verbatim to the base name, after any per-input @Data label. Include an underscore
	 * here if wanted (Cliff + _Barnacles = Cliff_Barnacles).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FString AssetLabel;

	/** Optional String or Name on each input's @Data domain, appended verbatim to the actor's base save name so one actor can bake multiple assets. Add it upstream with Add Attribute targeting @Data.Label (or @Data.<your name>). Missing/empty labels leave the base name unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bUseInputData", EditConditionHides))
	FName AssetLabelAttributeName = TEXT("Label");

	/** Required String output containing the base name plus the labels. Always written; the name is editable to match the consuming save node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName OutputAssetNameAttribute = TEXT("AssetName");

	/** Required String output containing the normalized asset folder (for example /Game/Baked). Always written, in the selected output domain. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName OutputAssetPathAttribute = TEXT("AssetPath");

	/** Required Soft Object Path output for the planned asset: /Folder/Name.Name. Always written. Does not require the baked asset to exist or load it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName OutputAssetReferenceAttribute = TEXT("Asset");

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILS_API FPCGGetActorBakeSaveParametersElement : public IPCGElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
	// Actor properties are external to the input CRC. Read them anew on each generation.
	virtual bool IsCacheable(const UPCGSettings*) const override { return false; }
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
