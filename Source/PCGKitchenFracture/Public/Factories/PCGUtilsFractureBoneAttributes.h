// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Metadata/PCGMetadataCommon.h"

#include "PCGUtilsFractureBoneAttributes.generated.h"

class FGeometryCollection;
class UPCGGeometryCollectionData;
class UPCGUtilsFractureFactoryData;
struct FPCGContext;
struct FPCGUtilsFractureCutRecord;

/** What a fracture operation can say about the pieces it makes. */
UENUM()
enum class EPCGUtilsFractureBoneAttribute : uint8
{
	/** Boolean: the piece has at least one face from the original surface. */
	HasExterior,
	/** Integer32: which of the operations on the GC | Fracture node made the piece, from 0 in the order they ran. */
	OperationIndex,
	/** Boolean: the piece is grout (a copy of the flag the bone itself carries). */
	IsGrout,
	/** Boolean: the piece is the part that was inside the cutter. */
	InsideCutter,
	/** Integer32: the Voronoi site whose cell the piece came from. */
	SiteIndex,
	/** Integer32: that site's random seed. */
	SiteSeed,
	/** Double: from the middle of the piece to its site. */
	DistanceToSite,
	/** Integer32: the radial pattern the piece came from. */
	CenterIndex,
	/** Integer32: the ring of that pattern, from 0 at the centre. */
	Ring,
	/** Integer32: the wedge of that pattern, from 0 at Angle Offset. */
	Wedge,
	/** Double: from the middle of the piece to the pattern's axis. */
	DistanceToCenter,
	/** Integer32: a random seed for the piece's centre, ring and wedge. */
	RadialSeed,
	/** Integer32: the path that cut the piece out, the earliest when there are several. */
	PathIndex,
	/** Boolean: the piece lies in the cut of more than one path. */
	IsIntersection
};

/** One attribute an operation was asked to write, and the name to write it under. */
USTRUCT()
struct FPCGUtilsFractureBoneAttributeRequest
{
	GENERATED_BODY()

	UPROPERTY()
	EPCGUtilsFractureBoneAttribute Kind = EPCGUtilsFractureBoneAttribute::HasExterior;

	UPROPERTY()
	FName Name;
};

/** Attributes every fracture operation can write. Shown under Bone Attributes on each operation node. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFractureCommonBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputHasExterior = false;

	/**
	 * Optional Boolean Bones attribute: true when a piece has at least one face from the original surface, false when it
	 * is buried completely inside. Written on every bone of the output, measured after the last operation; a cluster is
	 * true when any piece under it is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputHasExterior"))
	FName HasExteriorAttributeName = TEXT("HasExterior");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputOperationIndex = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: its number among the operations on
	 * the GC | Fracture node, from 0 in the order they ran. A bone no operation made keeps the value it had, or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputOperationIndex"))
	FName OperationIndexAttributeName = TEXT("OperationIndex");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

/** Is Grout, on the operations that can leave grout. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFractureGroutBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsGrout = false;

	/**
	 * Optional Boolean Bones attribute, written on the pieces this operation makes: true for the grout, false for the
	 * rest. Every bone also carries whether it is grout itself, without this (GC | Select | Grout, and Is Grout on
	 * GC | Bones To Points); that flag says what the last grouting operation decided, so use a name here to keep the
	 * grout of several operations apart. Two operations writing the same name: the later one replaces the value on the
	 * pieces it makes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputIsGrout"))
	FName IsGroutAttributeName = TEXT("IsGrout");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

/** Inside Cutter, on the operations that cut with a closed mesh. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFractureCutterBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputInsideCutter = false;

	/**
	 * Optional Boolean Bones attribute, written on the pieces this operation makes: true for a piece that was inside the
	 * cutter (any copy of it, when scattered), false for what is left around it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputInsideCutter"))
	FName InsideCutterAttributeName = TEXT("InsideCutter");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

/** Which Voronoi site made each piece, on the operations that cut with one Voronoi diagram. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFractureSiteBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputSiteIndex = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: the number of the Voronoi site whose
	 * cell the piece came from. Pieces split from one cell share it. For Voronoi From Points it is the point's place on the
	 * Sites pin, from 0, counting through every input in order. For Uniform it counts the random sites; with Group Fracture
	 * off every bone has its own sites, so the numbers start again in each bone.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputSiteIndex"))
	FName SiteIndexAttributeName = TEXT("SiteIndex");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputSiteSeed = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: a random seed for the piece's site, so
	 * pieces split from one cell vary together. For Voronoi From Points it is the site point's own Seed; for Uniform it is
	 * made from Random Seed and the site.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputSiteSeed"))
	FName SiteSeedAttributeName = TEXT("SiteSeed");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputDistanceToSite = false;

	/**
	 * Optional Double Bones attribute, written on the pieces this operation makes: the distance in cm from the middle of the
	 * piece's surface to its site.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputDistanceToSite"))
	FName DistanceToSiteAttributeName = TEXT("DistanceToSite");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

/** Where in the radial pattern each piece came from, on Fracture | Radial. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFractureRadialBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputCenterIndex = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: which pattern the piece came from, as
	 * its point's place on the Centers pin, from 0, counting through every input in order. Always 0 with no Centers.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputCenterIndex"))
	FName CenterIndexAttributeName = TEXT("CenterIndex");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputRing = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: the piece's ring in its pattern, from 0
	 * at the centre to Radial Steps - 1. The outermost ring takes everything beyond the pattern too.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputRing"))
	FName RingAttributeName = TEXT("Ring");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputWedge = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: the piece's wedge in its pattern, from 0
	 * at Angle Offset to Angular Steps - 1, turning round the axis.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputWedge"))
	FName WedgeAttributeName = TEXT("Wedge");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputDistanceToCenter = false;

	/**
	 * Optional Double Bones attribute, written on the pieces this operation makes: the distance in cm from the middle of the
	 * piece's surface to its pattern's centre, measured in the plane of the pattern. How far a piece is along the axis does
	 * not count, so a thick source gives the same values as a thin one.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputDistanceToCenter"))
	FName DistanceToCenterAttributeName = TEXT("DistanceToCenter");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputRadialSeed = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation makes: a random seed made from Random Seed and
	 * the piece's centre, ring and wedge. Pieces split from one cell share it, and changing the number of rings or wedges
	 * keeps the seeds of those that remain.
	 * Grout belongs to no cell: it is not written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputRadialSeed"))
	FName RadialSeedAttributeName = TEXT("RadialSeed");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

/** Which path cut each piece, on Fracture | Path. */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGUtilsFracturePathBoneAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputPathIndex = false;

	/**
	 * Optional Integer32 Bones attribute, written on the pieces this operation cuts out: which path cut the piece, as its
	 * place on the Paths pin, from 0. Channels that cross are cut out as one connected piece; it takes the earliest of its
	 * paths, and Is Intersection says that there are more. A piece left around the cut belongs to no path: it is not
	 * written, and keeps the value it had or gets -1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputPathIndex"))
	FName PathIndexAttributeName = TEXT("PathIndex");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsIntersection = false;

	/**
	 * Optional Boolean Bones attribute, written on the pieces this operation cuts out: true when the piece lies in the cut of
	 * more than one path. Channels that cross are cut out as one connected piece, so the whole of it is marked, not only the
	 * crossing. A piece left around the cut is not written: it keeps the value it had or gets false.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, EditCondition="bOutputIsIntersection"))
	FName IsIntersectionAttributeName = TEXT("IsIntersection");

	void Gather(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const;
};

namespace PCGUtilsFractureBoneAttributes
{
	/** The setting's name, for messages ("Has Exterior"). */
	PCGKITCHENFRACTURE_API FText GetLabel(EPCGUtilsFractureBoneAttribute Kind);

	/** Boolean, Integer32 or Double. */
	PCGKITCHENFRACTURE_API EPCGMetadataTypes GetType(EPCGUtilsFractureBoneAttribute Kind);

	/**
	 * Removes the requests that cannot be written, logging one error for each: no name, an invalid name, or a name an
	 * earlier request of the same node already uses.
	 */
	PCGKITCHENFRACTURE_API void Validate(TArray<FPCGUtilsFractureBoneAttributeRequest>& InOutRequests, FPCGContext* InContext);
}

/**
 * Collects what each operation of one GC | Fracture run says about its pieces, then writes it into the Bones domain of
 * the published result.
 *
 * Values are keyed by bone id, because the publisher may remove and reindex bones after the last operation. A bone takes
 * the value recorded on itself or on its nearest ancestor (a later operation that does not write the name cuts pieces
 * that keep their source's value); a bone with neither keeps what it carried in.
 */
class FPCGUtilsFractureBoneRecorder
{
public:
	/** Call once, before the first operation. */
	void Begin(FGeometryCollection& InOutCollection, TConstArrayView<TObjectPtr<const UPCGUtilsFractureFactoryData>> InOperations);

	/** Call after each successful operation. InCut is what it said about its cut before it ran. */
	void Record(const UPCGUtilsFractureFactoryData& InOperation, int32 InOperationIndex, FGeometryCollection& InOutCollection,
		int32 InFirstNewBone, const FPCGUtilsFractureCutRecord& InCut, FPCGContext* InContext);

	void Write(UPCGGeometryCollectionData& InOutData, int32 InDataIndex, FPCGContext* InContext) const;

	bool IsActive() const { return bActive; }

private:
	struct FColumn
	{
		FName Name;
		EPCGUtilsFractureBoneAttribute Kind = EPCGUtilsFractureBoneAttribute::HasExterior;
		int32 OperationIndex = 0;
		/** Filled for every bone when writing, before Values replace it. */
		bool bHasExterior = false;
		TMap<FGuid, double> Values;
	};

	TArray<FColumn> Columns;
	bool bActive = false;
};
