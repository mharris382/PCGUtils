// Copyright Max Harris
#pragma once
#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "PCGUtilsSettingsCategories.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "PCGDynMeshRefitBuilder.generated.h"

/**
 * Saved Target Mode of a Builder | Refit. No longer a setting (2026-12-12): a Builder connected to Target is the
 * target, and with nothing connected the seed is. Kept so a node saved as Incoming Axes keeps measuring that way.
 */
UENUM()
enum class EPCGUtilsRefitTarget : uint8
{
	Seed,
	/** The Target Builder's bounds measured in that Builder's own frame. What every node does now. */
	TargetBuilder,
	/** The Target Builder's bounds measured along the incoming axes (for example the seed's up). */
	TargetBuilderIncomingAxes
};

UCLASS()
class PCGKITCHENDYNMESH_API UPCGDynMeshRefitBuilderData : public UPCGUtilsDynMeshBuilderFactoryData
{
	GENERATED_BODY()
  public:
	UPROPERTY() TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> Source;
	UPROPERTY() TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> Target;
	/** Scale To Fit, Justification (bDoJustify* = override that axis), padding, orientation and the legacy Local
	 * Transform. Retarget reads only its orientation and padding. */
	UPROPERTY() FPCGUtilsFittingDetails Fitting;
	UPROPERTY() bool bRetarget = false;
	UPROPERTY() bool bUseTargetFrame = true;
	/**
	 * Override switches. They default to on here, which is how Refit behaved before the overrides became opt-in: the
	 * node settings write their own values in, so these defaults only matter to data built directly in C++ (tests).
	 */
	UPROPERTY() bool bOverrideScaleToFit = true;
	UPROPERTY() bool bOverrideJustification = true;
	UPROPERTY() bool bOverridePaddingMin = true;
	UPROPERTY() bool bOverridePaddingMax = true;
	/** Moves the result from its own Builder frame onto the fitting frame before fitting (the pre-2026-12-11 Refit). */
	UPROPERTY() bool bAlignToTargetFrame = true;

	/** The source's fitting with only the overridden settings replaced. None for Retarget and the legacy Refit options. */
	virtual bool GetCarriedFitting(FPCGUtilsFittingDetails &OutFitting) const override;

  protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32 &Ar, bool bFullDataCrc) const override;
};

/** Whole-result placement: selections are carried along, never used to fit only part of a recipe. */
UCLASS(BlueprintType, meta = (Keywords = "DynMesh Builder fitting alignment compound placement"))
class PCGKITCHENDYNMESH_API UPCGDynMeshRefitBuilderSettings : public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()
  public:
	UPCGDynMeshRefitBuilderSettings();
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	virtual FName GetDefaultNodeName() const override
	{
		return TEXT("RefitBuilder");
	}
	virtual FText GetDefaultNodeTitle() const override
	{
		return NSLOCTEXT("BuilderRefit", "Title", "Builder | Refit");
	}
	virtual FText GetNodeTooltipText() const override
	{
		return NSLOCTEXT("BuilderRefit", "Tip",
		                 "Changes only the ticked fitting settings of the completed Builder, fitted as one object to "
		                 "whatever it is placed on. With nothing ticked the Builder is unchanged. For example, tick only "
		                 "Justify Z to move a flipped column base to the top. Whole-object operation; active selections "
		                 "travel with the geometry.");
	}
#endif

	/**
	 * Not a setting any more (2026-12-12), not shown and not overridable. A Refit fits to the seed's bounds (or the
	 * target a Builder | Retarget around this node set). Only a node saved with a Builder on the old Target pin as
	 * Target Builder (Incoming Axes) still reads this, and keeps measuring along the incoming axes.
	 */
	UPROPERTY()
	EPCGUtilsRefitTarget TargetMode = EPCGUtilsRefitTarget::Seed;

	/**
	 * Removed from new nodes (2026-12-18), and shown only while it is on. The result is first turned and moved from its
	 * own Builder frame onto the frame it is placed on, then the ticked settings apply. Refit nodes saved before
	 * 2026-12-11 load with this on, which is what they always did. Untick it to keep the result's rotation.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deprecated",
	          meta = (DisplayName = "Align To Target Frame (Legacy)", EditCondition = "bAlignToTargetFrame", EditConditionHides, HideEditConditionToggle))
	bool bAlignToTargetFrame = false;

	/**
	 * Refit has no Target pin since 2026-12-18. A node loaded with a Builder connected to it keeps the pin and keeps
	 * fitting to that Builder; disconnect it and reload to lose the pin. Never set on Retarget, which always has Target.
	 */
	UPROPERTY()
	bool bLegacyTargetPin = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bOverrideScaleToFit = false;

	/**
	 * Ticked: replaces how the finished result is scaled to what it is placed on. Unticked: the result keeps the size its source
	 * built. In Individual mode an axis set to None is not overridden and keeps the source's size on that axis; Uniform
	 * rescales all three axes. An axis scaled here whose alignment is not overridden scales about the result's own
	 * pivot. Values wired to these settings' override pins apply only while the tick is on.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, EditCondition = "bOverrideScaleToFit"))
	FPCGUtilsScaleToFitDetails ScaleToFit;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
			  meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bOverrideJustification = false;
	
	/**
	 * On Refit each axis tick means override. A ticked axis moves the finished result so its From point lands on the To
	 * point of what it is placed on. An unticked axis leaves the result where its source put it on that axis.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", 
		meta = (PCG_Overridable, EditCondition = "bOverrideJustification"))
	FPCGUtilsJustificationDetails Justification;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bOverridePaddingMin = false;

	/**
	 * Ticked: insets the target's minimum corner per axis before the ticked settings fit to it (positive is inward,
	 * negative outward). Unticked: no padding at this minimum corner. A finished result has no single earlier padding
	 * to keep, since each of its parts may have padded differently. A value wired to this setting's override pin applies
	 * only while the tick is on (its own override pin can turn it on).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, EditCondition = "bOverridePaddingMin"))
	FVector PaddingMin = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bOverridePaddingMax = false;

	/** Ticked: insets the target's maximum corner per axis. Unticked: no padding at this maximum corner. A value wired to
	 * this setting's override pin applies only while the tick is on (its own override pin can turn it on). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, EditCondition = "bOverridePaddingMax"))
	FVector PaddingMax = FVector::ZeroVector;

	/**
	 * Removed from the node (2026-12-12): not shown and not overridable. A Refit saved with an axis order or rotation
	 * construction keeps applying it, so that graph keeps its result.
	 */
	UPROPERTY()
	FPCGUtilsFittingOrientation Orientation;

	/**
	 * Offset, rotation and scale applied to the result's measured bounds before fitting, as on Builder nodes. Not shown
	 * on Refit (Refit nodes saved before 2026-12-11 keep theirs); still overridable so a wire saved on the old
	 * "LocalTransform" override pin keeps working.
	 */
	UPROPERTY(meta = (PCG_Overridable))
	FTransform LocalTransform = FTransform::Identity;

	/**
	 * The whole fitting as saved before the overrides became opt-in (2026-12-11). Not shown and not overridable:
	 * loading an older node copies its values into the settings above.
	 */
	UPROPERTY()
	FPCGUtilsFittingDetails Fitting;

	/**
	 * Builder | Retarget's old Target settings, removed from the node (2026-12-12): not shown and not overridable. The
	 * Builder connected to Target is the target, measured in its own frame, with no padding and no reorientation. A
	 * Retarget saved with other values keeps applying them, so that graph keeps its result.
	 */
	UPROPERTY()
	FPCGUtilsFittingOrientation TargetOrientation;
	UPROPERTY()
	FVector TargetPaddingMin = FVector::ZeroVector;
	UPROPERTY()
	FVector TargetPaddingMax = FVector::ZeroVector;
	UPROPERTY()
	bool bUseTargetFrame = true;
	UPROPERTY() bool bRetarget = false;

	/** Refit nodes saved before FPCGUtilsCustomVersion::RefitOptInOverrides load with every override on. */
	virtual void Serialize(FArchive &Ar) override;
	/** Moves an Orientation saved inside Fitting (where it lived before it became its own setting) to Orientation. */
	virtual void PostLoad() override;
	/**
	 * Turns a node loaded from before the overrides became opt-in into the equivalent opt-in node: copies the saved
	 * fitting into the override settings, ticks every override, picks the Target Mode matching Use Target Frame and
	 * turns Align To Target Frame on. Public so tests can run it directly.
	 */
	void ApplyLegacyWholeFitting();
	/**
	 * Override pin labels the Refit had before 2026-12-11 that no longer match a setting, with the label each now has.
	 * The Justify From/To members were under Fitting, so their clash-resolved labels carried a "Fitting/" prefix. Every
	 * other old override label still offered (Scale To Fit members, bDoJustify*, PaddingMin, PaddingMax,
	 * LocalTransform) is unchanged. Orientation and the Target settings have no override pin since 2026-12-12.
	 */
	static TConstArrayView<TPair<FName, FName>> GetLegacyOverridePinRenames();
	virtual FName GetMainOutputPin() const override
	{
		return TEXT("Builder");
	}
	virtual FName GetOutputSourcePin() const override
	{
		return TEXT("Builder");
	}
	/** The first refit of CreateFactoriesBase: the whole result when one Builder is connected. */
	virtual UPCGUtilsDynMeshFactoryData *CreateFactory(FPCGContext *Context,
	                                                   UPCGUtilsDynMeshFactoryData *Existing = nullptr) const override;
	/**
	 * One refit per Builder on the Builder pin. Target (Retarget, and old Refit nodes) holds one Builder for all of
	 * them, or one per Builder, in order.
	 */
	virtual void CreateFactoriesBase(FPCGContext *Context, TArray<UPCGUtilsFactoryData *> &OutFactories) const override;

  protected:
#if WITH_EDITOR
	/**
	 * Moves edges on the old "Fitting/Justification/..." override pins to the pins those settings have now, and keeps
	 * the Target pin of a Refit that has something connected to it.
	 */
	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode *InOutNode, TArray<TObjectPtr<UPCGPin>> &InputPins,
	                                              TArray<TObjectPtr<UPCGPin>> &OutputPins) override;
#endif
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual const FPCGDataTypeBaseId &GetFactoryTypeId() const override
	{
		return FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId();
	}
};

UCLASS(BlueprintType, HideCategories = (Fitting),
       meta = (Keywords = "DynMesh Builder fitting reference bounds recipe orientation"))
class PCGKITCHENDYNMESH_API UPCGDynMeshRetargetBuilderSettings : public UPCGDynMeshRefitBuilderSettings
{
	GENERATED_BODY()
  public:
	UPCGDynMeshRetargetBuilderSettings()
	{
		bRetarget = true;
	}
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override
	{
		return TEXT("RetargetBuilder");
	}
	virtual FText GetDefaultNodeTitle() const override
	{
		return NSLOCTEXT("BuilderRefit", "RetargetTitle", "Builder | Retarget");
	}
	virtual FText GetNodeTooltipText() const override
	{
		return NSLOCTEXT("BuilderRefit", "RetargetTip",
		                 "Reevaluates the source recipe against the geometry bounds of the Builder connected to Target. "
		                 "Source leaf fitting is retained. Target is evaluated in the incoming context and is not "
		                 "included in the output. With nothing connected to Target the source is unchanged. Original "
		                 "seed attributes remain available.");
	}
#endif
};
