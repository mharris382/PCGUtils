// Copyright Max Harris
#pragma once
#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "PCGUtilsSettingsCategories.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "PCGDynMeshRefitBuilder.generated.h"

/** What Builder | Refit fits the finished result to. */
UENUM(BlueprintType)
enum class EPCGUtilsRefitTarget : uint8
{
	/** The incoming fitting target: the seed's bounds, or the target a Builder | Retarget around this node set. */
	Seed UMETA(DisplayName = "Seed"),
	/** The geometry bounds of the Builder connected to Target, measured in that Builder's own frame. */
	TargetBuilder UMETA(DisplayName = "Target Builder"),
	/** The geometry bounds of the Builder connected to Target, measured along the incoming axes (for example the
	 * seed's up). */
	TargetBuilderIncomingAxes UMETA(DisplayName = "Target Builder (Incoming Axes)")
};

UCLASS()
class PCGUTILSDYNMESH_API UPCGDynMeshRefitBuilderData : public UPCGUtilsDynMeshBuilderFactoryData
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
	UPROPERTY() bool bOverridePaddingMin = true;
	UPROPERTY() bool bOverridePaddingMax = true;
	/** Moves the result from its own Builder frame onto the fitting frame before fitting (the pre-2026-12-11 Refit). */
	UPROPERTY() bool bAlignToTargetFrame = true;

  protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32 &Ar, bool bFullDataCrc) const override;
};

/** Whole-result placement: selections are carried along, never used to fit only part of a recipe. */
UCLASS(BlueprintType, meta = (Keywords = "DynMesh Builder fitting alignment compound placement"))
class PCGUTILSDYNMESH_API UPCGDynMeshRefitBuilderSettings : public UPCGUtilsDynMeshFactoryProviderSettings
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
		                 "Changes only the ticked fitting settings of the completed Builder, fitted as one object. With "
		                 "nothing ticked the Builder is unchanged. Whole-object operation; active selections travel with "
		                 "the geometry.");
	}
	/** Target Mode adds or removes the Target pin. */
	using Super::GetChangeTypeForProperty;
	virtual EPCGChangeType GetChangeTypeForProperty(const FName &InPropertyName) const override;
#endif

	/**
	 * What the result is refitted to. Seed: the seed's own bounds (or the target a Builder | Retarget around this node
	 * set); no Target pin. Target Builder: the bounds of the Builder connected to Target, which is never included in
	 * the output, measured in that Builder's own frame. Target Builder (Incoming Axes): the same bounds measured along
	 * the incoming axes. With nothing connected to Target, both Target Builder modes use the seed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
	          meta = (PCG_Overridable, EditCondition = "!bRetarget", EditConditionHides))
	EPCGUtilsRefitTarget TargetMode = EPCGUtilsRefitTarget::Seed;

	/**
	 * Off (default): the result keeps its rotation, and the ticked settings act along the target's axes. On: the result
	 * is first moved from its own Builder frame onto the target's frame (turned to the target's axes, its pivot at the
	 * target's origin), then the ticked settings apply. Refit nodes saved before 2026-12-11 load with this on, which is
	 * what they always did.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
	          meta = (PCG_Overridable, EditCondition = "!bRetarget", EditConditionHides))
	bool bAlignToTargetFrame = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bOverrideScaleToFit = false;

	/**
	 * Ticked: replaces how the finished result is scaled to the target. Unticked: the result keeps the size its source
	 * built. In Individual mode an axis set to None is not overridden and keeps the source's size on that axis; Uniform
	 * rescales all three axes. An axis scaled here whose alignment is not overridden scales about the result's own
	 * pivot. Values wired to these settings' override pins apply only while the tick is on.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, EditCondition = "bOverrideScaleToFit"))
	FPCGUtilsScaleToFitDetails ScaleToFit;

	/**
	 * On Refit each axis tick means override. A ticked axis moves the finished result so its From point lands on the
	 * target's To point. An unticked axis leaves the result where its source put it on that axis.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable))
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

	/** Reorients the fitting axes while keeping the target volume. Padding uses target axes; fitting uses the remapped
	 * axes. The result turns with them only when Align To Target Frame is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
	          meta = (PCG_Overridable, EditCondition = "!bRetarget", EditConditionHides))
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

	/** Reorders the reference frame without changing its physical volume before reevaluating the source recipe. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Target",
	          meta = (PCG_Overridable, EditCondition = "bRetarget", EditConditionHides))
	FPCGUtilsFittingOrientation TargetOrientation;
	/** Insets the target minimum in its original axes before orientation. Positive is inward, negative outward. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Target",
	          meta = (PCG_Overridable, EditCondition = "bRetarget", EditConditionHides))
	FVector TargetPaddingMin = FVector::ZeroVector;
	/** Insets the target maximum in its original axes before orientation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Target",
	          meta = (PCG_Overridable, EditCondition = "bRetarget", EditConditionHides))
	FVector TargetPaddingMax = FVector::ZeroVector;
	/** Measure Target in its own rigid Builder frame. Disable to keep incoming target axes (for example parent up).
	 * Builder | Retarget only; Builder | Refit chooses this with Target Mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Target",
	          meta = (PCG_Overridable, EditCondition = "bRetarget", EditConditionHides))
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
	 * other old override label (Scale To Fit members, bDoJustify*, PaddingMin, PaddingMax, LocalTransform, Orientation,
	 * Target settings) is unchanged.
	 */
	static TConstArrayView<TPair<FName, FName>> GetLegacyOverridePinRenames();
	/** Whether this node shows and reads the Target pin. */
	bool UsesTargetPin() const
	{
		return bRetarget || TargetMode != EPCGUtilsRefitTarget::Seed;
	}
	virtual FName GetMainOutputPin() const override
	{
		return TEXT("Builder");
	}
	virtual FName GetOutputSourcePin() const override
	{
		return TEXT("Builder");
	}
	virtual UPCGUtilsDynMeshFactoryData *CreateFactory(FPCGContext *Context,
	                                                   UPCGUtilsDynMeshFactoryData *Existing = nullptr) const override;

  protected:
#if WITH_EDITOR
	/** Moves edges on the old "Fitting/Justification/..." override pins to the pins those settings have now. */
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
class PCGUTILSDYNMESH_API UPCGDynMeshRetargetBuilderSettings : public UPCGDynMeshRefitBuilderSettings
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
		                 "Reevaluates the source recipe against the optional Target Builder's geometry bounds. Source "
		                 "leaf fitting is retained. Target is evaluated in the incoming context and is not included in "
		                 "the output. Original seed attributes remain available.");
	}
#endif
};
