// Copyright Max Harris

#pragma once

// GC only. Lives in PCGUtilsSelectors (moved from PCGUtilsFracture 2026-12-11) so it can use the selector module's
// shared step settings (Random); it is still a GC selection decorator, not a general Selector.

#include "CoreMinimal.h"
#include "PCGUtilsSettingsCategories.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionDecorator.h"
#include "Utilities/PCGUtilsRandomSubset.h"

#include "PCGGeometryCollectionSelectContact.generated.h"

/** Expands a bone selection to the bones physically touching it. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENSELECTORS_API UPCGGeometryCollectionSelectContactFactoryData
	: public UPCGUtilsGeometryCollectionSelectionDecoratorFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	bool bIncludeNeighborsInParentLevels = true;

	UPROPERTY()
	int32 Iterations = 1;

	/** Each step adds only a random pick of the bones it reaches for the first time. */
	UPROPERTY()
	bool bRandom = false;

	UPROPERTY()
	FPCGUtilsRandomSubsetSettings Random;

protected:
	virtual bool TransformSelection(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		TArray<int32>& InOutBones) const override;

	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Selects the fracture pieces adjacent to the ones already selected - Fracture Mode's Contact button.
 *
 * Adjacency is the engine's *precise* proximity: bones sharing vertices, or touching coplanar opposite-facing
 * triangles, which is exactly the shape a fracture cut produces. Because proximity is only ever computed
 * between pieces, selecting the contacts of a cluster gives neighbouring clusters rather than the pieces
 * inside them.
 *
 * This is the expensive selector in the family: proximity is recomputed from the collection's geometry every
 * time. For spreading a selection with rules of your own - weighted by contact area, or by distance - emit the
 * adjacency graph with GC Bones To Points instead and flood fill it with PCGEx.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Select Contact Neighbors Neighbours Adjacent Touching Proximity Grow"))
class PCGKITCHENSELECTORS_API UPCGGeometryCollectionSelectContactSettings
	: public UPCGUtilsGeometryCollectionSelectionDecoratorSettings
{
	GENERATED_BODY()

public:
	UPCGGeometryCollectionSelectContactSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectContact"); }
	/** Hierarchy selectors sit in their own palette subcategory, below the selectors that start a selection. */
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(
			PCGUtilsSettingsCategories::EValue::GeometryCollectionSelectionHierarchy);
	}
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** Compact, titled with its name (2026-12-11). */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
#endif

	/**
	 * Also select a touching bone that sits nearer the root than the bones being queried.
	 *
	 * Only matters in a hierarchy of mixed depth - a piece touching a cluster's worth of geometry. Matches the
	 * engine's own default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bIncludeNeighborsInParentLevels = true;

	/**
	 * How far to spread: 1 is the touching bones, 2 also their neighbours, and so on.
	 *
	 * Proximity is computed once and reused across iterations, so raising this is far cheaper than chaining
	 * several of these nodes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1"))
	int32 Iterations = 1;

	/**
	 * Make each step random: of the bones a step reaches for the first time, only Random's Count or Percent of them,
	 * picked at random, are added, and only those spread further on the next step. Off: every touching bone.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ScriptName="EnableRandom", PCG_Overridable, InlineEditConditionToggle))
	bool bRandom = false;

	/** How many of the newly reached bones each step adds, and the seed that picks them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bRandom"))
	FPCGUtilsRandomSubsetSettings Random;

protected:
	virtual UPCGUtilsGeometryCollectionSelectionDecoratorFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext) const override;
};
