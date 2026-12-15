// Copyright Max Harris

#include "Elements/Edit/PCGGeometryCollectionTransformBones.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePoints.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionTransforms.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "PCGUtilsGeometryCollection.h"
#include "Math/RandomStream.h"
#include "Serialization/Archive.h"
#include "UObject/ObjectMacros.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCTransformBones"

namespace
{
	/** Everything the points said about one bone, before duplicates have been resolved. */
	struct FBoneTargetAccumulator
	{
		/** Output-space deltas, in the order the points arrived. */
		TArray<FTransform> Deltas;
	};

	/** Counts worth reporting once at the end rather than per point. */
	struct FGatherStats
	{
		int32 NumConsidered = 0;
		int32 NumStale = 0;
		int32 NumNegative = 0;
		int32 NumOutOfRange = 0;
		int32 NumUnselected = 0;
		int32 NumNonFinite = 0;
		int32 StaleRevision = INDEX_NONE;
		bool bAnyStale = false;
		/** Points carrying a Data Id that matches none of the node's GC inputs. */
		int32 NumUnmatched = 0;
		bool bAnyDataWithIdentity = false;
		bool bAnyDataWithoutIdentity = false;

		/** Every point belonged to another GC input, so this one has nothing to do - normal under routing. */
		bool AllRoutedElsewhere() const { return bAnyDataWithIdentity && !bAnyDataWithoutIdentity && NumConsidered == 0; }
	};

	/**
	 * Mean of several rotations, as a normalised linear blend with hemisphere correction.
	 *
	 * Not a true Riemannian mean, which matters not at all here: these are duplicate points naming one bone, so
	 * the inputs are clustered and NLERP and SLERP agree to well under a degree. Worth being explicit about,
	 * because the approximation would be wrong for widely separated rotations.
	 */
	FQuat AverageRotations(TConstArrayView<FTransform> InTransforms)
	{
		check(!InTransforms.IsEmpty());
		const FQuat Reference = InTransforms[0].GetRotation();
		FVector4 Sum(Reference.X, Reference.Y, Reference.Z, Reference.W);

		for (int32 Index = 1; Index < InTransforms.Num(); ++Index)
		{
			FQuat Rotation = InTransforms[Index].GetRotation();
			// q and -q are the same rotation; without this a pair either side of the hemisphere boundary
			// cancels out instead of averaging.
			if ((Rotation | Reference) < 0.0)
			{
				Rotation = FQuat(-Rotation.X, -Rotation.Y, -Rotation.Z, -Rotation.W);
			}
			Sum += FVector4(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
		}

		const FQuat Blended(Sum.X, Sum.Y, Sum.Z, Sum.W);
		// Exactly opposed rotations sum to zero and have no meaningful mean; the reference is as good an answer
		// as any and keeps the result finite.
		return Blended.SizeSquared() > UE_DOUBLE_SMALL_NUMBER ? Blended.GetNormalized() : Reference;
	}

	/** Component-wise mean of a set of deltas. */
	FTransform AverageTransforms(TConstArrayView<FTransform> InTransforms)
	{
		FVector SumTranslation = FVector::ZeroVector;
		FVector SumScale = FVector::ZeroVector;
		for (const FTransform& Transform : InTransforms)
		{
			SumTranslation += Transform.GetTranslation();
			SumScale += Transform.GetScale3D();
		}

		const double Count = static_cast<double>(InTransforms.Num());
		return FTransform(
			AverageRotations(InTransforms), SumTranslation / Count, SumScale / Count);
	}

	/**
	 * The delta one point asks for, with the components the user disabled taken from the reference instead.
	 *
	 * The filter has to be applied to the *point*, before the delta is derived - not to the bone frame the
	 * delta solves for. A point sits at the piece's centre, so rotating it necessarily swings the bone's origin
	 * around that centre; filtering afterwards would leave that displacement in the "translation" and make
	 * Translation Only move a piece by something other than the distance its point moved.
	 */
	FTransform ComputeFilteredDelta(
		const UPCGGeometryCollectionTransformBonesSettings* Settings,
		const FTransform& Reference,
		const FTransform& PointTransform)
	{
		const FTransform Filtered(
			Settings->bApplyRotation ? PointTransform.GetRotation() : Reference.GetRotation(),
			Settings->bApplyTranslation ? PointTransform.GetTranslation() : Reference.GetTranslation(),
			Settings->bApplyScale ? PointTransform.GetScale3D() : Reference.GetScale3D());

		// Reference * Delta == Filtered. A point nothing touched gives identity, which is what makes the round
		// trip exact.
		return Reference.Inverse() * Filtered;
	}

	/**
	 * Reads every point on the Points pin and records, per bone, how its transform differs from the transform
	 * that bone currently produces.
	 *
	 * Deltas rather than absolutes: a point sits at the piece's bounds centre, not the bone's origin, so the
	 * incoming transform is not the bone's transform and never was. Measuring the difference against a freshly
	 * recomputed reference is also what makes the operation a no-op when nothing upstream touched the points.
	 *
	 * @return false if the points cannot be used at all (already logged).
	 */
	bool GatherBoneTargets(
		FPCGContext* Context,
		const UPCGGeometryCollectionTransformBonesSettings* Settings,
		const UPCGGeometryCollectionData& CollectionData,
		const FGeometryCollection& Collection,
		TConstArrayView<FTransform> GlobalTransforms,
		const FTransform& LocalToWorld,
		const FDataflowTransformSelection* Selection,
		TMap<int32, FBoneTargetAccumulator>& OutTargets,
		FGatherStats& OutStats)
	{
		const int32 NumTransforms = Collection.NumElements(FGeometryCollection::TransformGroup);

		const int64 TargetSourceId =
			PCGUtilsGeometryCollectionIdentity::FoldGuid(CollectionData.GetCollectionId());
		const int64 TargetStateId =
			PCGUtilsGeometryCollectionIdentity::FoldGuid(CollectionData.GetStateId());

		// The reference transform is the same one GC | Bones To Points writes, so it is only computed for bones
		// that a point actually named.
		TMap<int32, FTransform> ReferenceCache;

		static const FText NodeName = LOCTEXT("NodeName", "GC | Transform Bones");
		TArray<const UPCGGeometryCollectionData*> NodeCollections;
		for (const FPCGTaggedData& CollectionInput :
			Context->InputData.GetInputsByPin(PCGGeometryCollectionTransformBonesConstants::CollectionInputPin))
		{
			NodeCollections.Add(Cast<const UPCGGeometryCollectionData>(CollectionInput.Data));
		}
		FPCGUtilsGeometryCollectionPointRouter Router;
		Router.Initialize(NodeCollections, Settings->DataIdAttributeName);
		const int64 TargetDataId = CollectionData.GetDataId();
		const bool bLogNodeWarnings = Router.IsFirstInput(CollectionData);

		bool bAnyPointData = false;
		const TArray<FPCGTaggedData> PointInputs =
			Context->InputData.GetInputsByPin(PCGGeometryCollectionTransformBonesConstants::PointsInputPin);
		for (int32 PointsIndex = 0; PointsIndex < PointInputs.Num(); ++PointsIndex)
		{
			const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(PointInputs[PointsIndex].Data);
			if (!Points)
			{
				continue;
			}
			bAnyPointData = true;

			const UPCGMetadata* PointMetadata = Points->ConstMetadata();
			const FPCGMetadataDomain* ElementsDomain = PointMetadata
				? PointMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
			const FPCGMetadataAttribute<int32>* BoneAttribute = ElementsDomain
				? ElementsDomain->GetConstTypedAttribute<int32>(Settings->BoneIndexAttributeName) : nullptr;
			if (!BoneAttribute)
			{
				PCGLog::LogWarningOnGraph(FText::Format(
					LOCTEXT("MissingAttribute",
						"GC Transform Bones skipped point data without the integer attribute '{0}'."),
					FText::FromName(Settings->BoneIndexAttributeName)), Context);
				continue;
			}

			FPCGUtilsGeometryCollectionPointRouter::FPointDataIdentity Identity;
			FText IdentityError;
			if (!Router.ResolveIdentity(*Points, PointsIndex, NodeName, Identity, IdentityError))
			{
				PCGLog::LogErrorOnGraph(IdentityError, Context);
				return false;
			}
			const bool bRouteByIdentity = Identity.HasIdentity();
			(bRouteByIdentity ? OutStats.bAnyDataWithIdentity : OutStats.bAnyDataWithoutIdentity) = true;

			// Without a Data Id: the state check this node always made. With one, the Data Id already proves the
			// bone indices belong to this index space.
			const bool bValidateState = Settings->bValidateSourceIdentity && !bRouteByIdentity;
			const FPCGMetadataAttribute<int64>* SourceIdAttr = bValidateState
				? ElementsDomain->GetConstTypedAttribute<int64>(Settings->SourceIdAttributeName) : nullptr;
			const FPCGMetadataAttribute<int64>* StateIdAttr = bValidateState
				? ElementsDomain->GetConstTypedAttribute<int64>(Settings->SourceStateIdAttributeName) : nullptr;
			const FPCGMetadataAttribute<int32>* RevisionAttr = bValidateState
				? ElementsDomain->GetConstTypedAttribute<int32>(Settings->SourceRevisionAttributeName) : nullptr;

			if (bValidateState && !SourceIdAttr)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("MissingSourceId",
						"GC Transform Bones: Points input {0} has '{1}' but no Integer64 attribute '{2}' (Source Id "
						"Attribute Name), which Validate Source Identity needs. Use GC Bones To Points to author the "
						"points, or disable Validate Source Identity."),
					FText::AsNumber(PointsIndex), FText::FromName(Settings->BoneIndexAttributeName),
					FText::FromName(Settings->SourceIdAttributeName)), Context);
				return false;
			}
			if (bValidateState && !StateIdAttr)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("MissingSourceStateId",
						"GC Transform Bones: Points input {0} has '{1}' but no Integer64 attribute '{2}' (Source State "
						"Id Attribute Name), which Validate Source Identity needs. Use GC Bones To Points to author the "
						"points, or disable Validate Source Identity."),
					FText::AsNumber(PointsIndex), FText::FromName(Settings->BoneIndexAttributeName),
					FText::FromName(Settings->SourceStateIdAttributeName)), Context);
				return false;
			}

			const auto Entries = Points->GetConstMetadataEntryValueRange();
			const auto Transforms = Points->GetConstTransformValueRange();
			const int32 NumPoints = FMath::Min(Entries.Num(), Transforms.Num());

			for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
			{
				const PCGMetadataEntryKey Entry = Entries[PointIndex];

				if (bRouteByIdentity)
				{
					const FPCGUtilsGeometryCollectionPointRouter::ERoute Route = Router.Classify(Identity.GetId(Entry), TargetDataId);
					if (Route == FPCGUtilsGeometryCollectionPointRouter::ERoute::OtherInput)
					{
						continue;
					}
					if (Route == FPCGUtilsGeometryCollectionPointRouter::ERoute::Unmatched)
					{
						++OutStats.NumUnmatched;
						continue;
					}
				}
				++OutStats.NumConsidered;

				if (bValidateState)
				{
					// StateId is the authoritative check: unique per collection state, so it catches both
					// "different collection" and "same collection, different state" in one comparison.
					if (StateIdAttr->GetValueFromItemKey(Entry) != TargetStateId
						|| SourceIdAttr->GetValueFromItemKey(Entry) != TargetSourceId)
					{
						++OutStats.NumStale;
						if (!OutStats.bAnyStale)
						{
							OutStats.bAnyStale = true;
							OutStats.StaleRevision =
								RevisionAttr ? RevisionAttr->GetValueFromItemKey(Entry) : INDEX_NONE;
						}
						continue;
					}
				}

				const int32 BoneIndex = BoneAttribute->GetValueFromItemKey(Entry);
				if (BoneIndex < 0)
				{
					++OutStats.NumNegative;
					continue;
				}
				if (BoneIndex >= NumTransforms)
				{
					++OutStats.NumOutOfRange;
					continue;
				}
				if (Selection && (!Selection->IsValidIndex(BoneIndex) || !Selection->IsSelected(BoneIndex)))
				{
					++OutStats.NumUnselected;
					continue;
				}

				const FTransform& PointTransform = Transforms[PointIndex];
				if (PointTransform.ContainsNaN())
				{
					++OutStats.NumNonFinite;
					continue;
				}

				FTransform Reference;
				if (const FTransform* Cached = ReferenceCache.Find(BoneIndex))
				{
					Reference = *Cached;
				}
				else
				{
					Reference = (Settings->PointPivot == EPCGGeometryCollectionBonePointPivot::PieceCentre)
						? PCGUtilsGeometryCollectionTransforms::ComputeBonePointTransform(
							Collection, BoneIndex, GlobalTransforms, LocalToWorld)
						: PCGUtilsGeometryCollectionTransforms::ComputeBoneOriginTransform(
							BoneIndex, GlobalTransforms, LocalToWorld);
					ReferenceCache.Add(BoneIndex, Reference);
				}

				OutTargets.FindOrAdd(BoneIndex).Deltas.Add(
					ComputeFilteredDelta(Settings, Reference, PointTransform));
			}
		}

		if (!bAnyPointData)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("NoPoints", "GC Transform Bones received no point data on its Points pin."), Context);
		}

		if (bLogNodeWarnings && OutStats.bAnyDataWithoutIdentity && Router.NumDistinctInputs() > 1)
		{
			Router.WarnAmbiguousWithoutIdentity(Context, NodeName);
		}
		if (bLogNodeWarnings && OutStats.NumUnmatched > 0)
		{
			Router.WarnUnmatched(Context, NodeName, OutStats.NumUnmatched);
		}

		if (OutStats.bAnyStale)
		{
			// A hard error, not a warning: silently moving the wrong fracture pieces is far worse than failing.
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("StaleSource",
					"GC Transform Bones rejected {0} of {1} points authored against a different collection state "
					"(points say revision {2}, target is revision {3}). Re-run GC Bones To Points against the "
					"collection you are transforming."),
				FText::AsNumber(OutStats.NumStale), FText::AsNumber(OutStats.NumConsidered),
				FText::AsNumber(OutStats.StaleRevision), FText::AsNumber(CollectionData.GetRevision())), Context);
			return false;
		}

		return true;
	}

	/** Collapses each bone's accumulated deltas to one, per the duplicate policy. Logs and fails on Error. */
	bool ResolveDuplicates(
		FPCGContext* Context,
		const UPCGGeometryCollectionTransformBonesSettings* Settings,
		const TMap<int32, FBoneTargetAccumulator>& InTargets,
		TArray<int32>& OutBones,
		TArray<FTransform>& OutDeltas)
	{
		TArray<int32> DuplicatedBones;
		for (const TPair<int32, FBoneTargetAccumulator>& Pair : InTargets)
		{
			if (Pair.Value.Deltas.Num() > 1)
			{
				DuplicatedBones.Add(Pair.Key);
			}
		}

		if (!DuplicatedBones.IsEmpty()
			&& Settings->DuplicateBoneHandling == EPCGGeometryCollectionDuplicateBoneHandling::Error)
		{
			DuplicatedBones.Sort();
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("DuplicateBones",
					"GC Transform Bones found {0} bone(s) named by more than one point (first is bone {1}). Each "
					"bone can only have one transform - filter the points, or choose a Duplicate Bone Handling "
					"mode."),
				FText::AsNumber(DuplicatedBones.Num()), FText::AsNumber(DuplicatedBones[0])), Context);
			return false;
		}

		InTargets.GetKeys(OutBones);
		// Sorted so the operation is reproducible regardless of map iteration order.
		OutBones.Sort();

		OutDeltas.Reserve(OutBones.Num());
		for (const int32 Bone : OutBones)
		{
			const TArray<FTransform>& Deltas = InTargets[Bone].Deltas;
			switch (Settings->DuplicateBoneHandling)
			{
			case EPCGGeometryCollectionDuplicateBoneHandling::Last:
				OutDeltas.Add(Deltas.Last());
				break;
			case EPCGGeometryCollectionDuplicateBoneHandling::Average:
				OutDeltas.Add(Deltas.Num() > 1 ? AverageTransforms(Deltas) : Deltas[0]);
				break;
			case EPCGGeometryCollectionDuplicateBoneHandling::Error:
			case EPCGGeometryCollectionDuplicateBoneHandling::First:
			default:
				OutDeltas.Add(Deltas[0]);
				break;
			}
		}

		if (!DuplicatedBones.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("DuplicateBonesResolved",
					"GC Transform Bones resolved {0} bone(s) named by more than one point."),
				FText::AsNumber(DuplicatedBones.Num())), Context);
		}

		return true;
	}

	/** The collection-space transform a bone should end up with, given the delta its point asked for. */
	FTransform ResolveDesiredGlobal(
		const int32 BoneIndex,
		TConstArrayView<FTransform> GlobalTransforms,
		const FTransform& LocalToWorld,
		const FTransform& DeltaInOutputSpace)
	{
		const FTransform CurrentFrame = PCGUtilsGeometryCollectionTransforms::ComputeBoneOriginTransform(
			BoneIndex, GlobalTransforms, LocalToWorld);

		// Strip the output-space placement back off: GetRelativeTransform(X) is `this * X^-1`.
		return (CurrentFrame * DeltaInOutputSpace).GetRelativeTransform(LocalToWorld);
	}

	// --- Random Ranges ----------------------------------------------------------------------------------

	/** Rounds each component to its step; a step of 0 or less leaves that component alone. */
	FVector SnapTransformBonesVector(const FVector& Value, const FVector& Step)
	{
		return FVector(
			Step.X > 0.0 ? FMath::GridSnap(Value.X, Step.X) : Value.X,
			Step.Y > 0.0 ? FMath::GridSnap(Value.Y, Step.Y) : Value.Y,
			Step.Z > 0.0 ? FMath::GridSnap(Value.Z, Step.Z) : Value.Z);
	}

	FRotator SnapTransformBonesRotator(const FRotator& Value, const FRotator& Step)
	{
		return FRotator(
			Step.Pitch > 0.0 ? FMath::GridSnap(Value.Pitch, Step.Pitch) : Value.Pitch,
			Step.Yaw > 0.0 ? FMath::GridSnap(Value.Yaw, Step.Yaw) : Value.Yaw,
			Step.Roll > 0.0 ? FMath::GridSnap(Value.Roll, Step.Roll) : Value.Roll);
	}

	/** One bone's ranges, already resolved from constants or attributes. */
	struct FTransformBonesRanges
	{
		FVector OffsetMin = FVector::ZeroVector;
		FVector OffsetMax = FVector::ZeroVector;
		FRotator RotationMin = FRotator::ZeroRotator;
		FRotator RotationMax = FRotator::ZeroRotator;
		FVector ScaleMin = FVector::OneVector;
		FVector ScaleMax = FVector::OneVector;
	};

	/**
	 * Applies the random variation to a bone's pivot frame, in collection space, with PCGEx Transform Points'
	 * semantics and draw order: offset (X, Y, Z), rotation (Pitch, Yaw, Roll), scale (X, Y, Z, or one draw when
	 * uniform). Zero ranges with nothing reset or snapped return the frame bit for bit, which is what lets the
	 * node pass an untouched collection through.
	 */
	FTransform ApplyTransformBonesVariation(
		const UPCGGeometryCollectionTransformBonesSettings* Settings,
		const FTransformBonesRanges& Ranges,
		const FRandomStream& Random,
		const FTransform& Frame)
	{
		FTransform Out = Frame;
		if (Settings->bResetScale)
		{
			Out.SetScale3D(FVector::OneVector);
		}
		if (Settings->bResetRotation)
		{
			Out.SetRotation(FQuat::Identity);
		}

		// Offset, along the bone's own axes unless Absolute Offset.
		FVector Offset(
			Random.FRandRange(Ranges.OffsetMin.X, Ranges.OffsetMax.X),
			Random.FRandRange(Ranges.OffsetMin.Y, Ranges.OffsetMax.Y),
			Random.FRandRange(Ranges.OffsetMin.Z, Ranges.OffsetMax.Z));
		if (Settings->SnapPosition == EPCGGeometryCollectionVariationSnapping::SnapVariation)
		{
			Offset = SnapTransformBonesVector(Offset, Settings->OffsetSnap);
		}
		if (!Offset.IsZero())
		{
			Out.SetTranslation(Out.GetTranslation()
				+ (Settings->bAbsoluteOffset ? Offset : Out.GetRotation().RotateVector(Offset)));
		}
		if (Settings->SnapPosition == EPCGGeometryCollectionVariationSnapping::SnapResult)
		{
			Out.SetTranslation(SnapTransformBonesVector(Out.GetTranslation(), Settings->OffsetSnap));
		}

		// Rotation, per Pitch/Yaw/Roll component: added, or replacing the axes in Absolute Rotation.
		FRotator Turn(
			Random.FRandRange(Ranges.RotationMin.Pitch, Ranges.RotationMax.Pitch),
			Random.FRandRange(Ranges.RotationMin.Yaw, Ranges.RotationMax.Yaw),
			Random.FRandRange(Ranges.RotationMin.Roll, Ranges.RotationMax.Roll));
		if (Settings->SnapRotation == EPCGGeometryCollectionVariationSnapping::SnapVariation)
		{
			Turn = SnapTransformBonesRotator(Turn, Settings->RotationSnap);
		}
		const EPCGGeometryCollectionRotationAxes Absolute =
			static_cast<EPCGGeometryCollectionRotationAxes>(Settings->AbsoluteRotation);
		const bool bSnapRotationResult = Settings->SnapRotation == EPCGGeometryCollectionVariationSnapping::SnapResult;
		// Going through a rotator and back is not exact, so it only happens when the rotation actually changes.
		if (!Turn.IsZero() || Absolute != EPCGGeometryCollectionRotationAxes::None || bSnapRotationResult)
		{
			FRotator Rotation = Out.GetRotation().Rotator();
			Rotation.Pitch = EnumHasAnyFlags(Absolute, EPCGGeometryCollectionRotationAxes::Pitch) ? Turn.Pitch : Rotation.Pitch + Turn.Pitch;
			Rotation.Yaw = EnumHasAnyFlags(Absolute, EPCGGeometryCollectionRotationAxes::Yaw) ? Turn.Yaw : Rotation.Yaw + Turn.Yaw;
			Rotation.Roll = EnumHasAnyFlags(Absolute, EPCGGeometryCollectionRotationAxes::Roll) ? Turn.Roll : Rotation.Roll + Turn.Roll;
			if (bSnapRotationResult)
			{
				Rotation = SnapTransformBonesRotator(Rotation, Settings->RotationSnap);
			}
			Out.SetRotation(Rotation.Quaternion());
		}

		// Scale, multiplying the bone's scale.
		FVector Factor;
		if (Settings->bUniformScale)
		{
			Factor = FVector(Random.FRandRange(Ranges.ScaleMin.X, Ranges.ScaleMax.X));
		}
		else
		{
			Factor = FVector(
				Random.FRandRange(Ranges.ScaleMin.X, Ranges.ScaleMax.X),
				Random.FRandRange(Ranges.ScaleMin.Y, Ranges.ScaleMax.Y),
				Random.FRandRange(Ranges.ScaleMin.Z, Ranges.ScaleMax.Z));
		}
		if (Settings->SnapScale == EPCGGeometryCollectionVariationSnapping::SnapVariation)
		{
			Factor = SnapTransformBonesVector(Factor, Settings->ScaleSnap);
		}
		Out.SetScale3D(Out.GetScale3D() * Factor);
		if (Settings->SnapScale == EPCGGeometryCollectionVariationSnapping::SnapResult)
		{
			Out.SetScale3D(SnapTransformBonesVector(Out.GetScale3D(), Settings->ScaleSnap));
		}

		return Out;
	}

	/**
	 * A bone identity that survives reindexing and re-running the graph: its rest centre relative to its root bone,
	 * rounded to 0.01 cm, plus its hierarchy level. The collection's own BoneId is a fresh Guid every execution, so
	 * it cannot seed a repeatable result; the index changes when other bones are pruned. Relative to the root so
	 * moving the source actor (a placement composed onto the root) does not reshuffle anything.
	 */
	uint32 ComputeTransformBonesRandomKey(
		const FGeometryCollection& Collection,
		const int32 Bone,
		TConstArrayView<FTransform> Globals,
		TConstArrayView<FVector> Centers,
		TConstArrayView<bool> CenterValid)
	{
		int32 Root = Bone;
		for (int32 Guard = 0; Guard < 4096; ++Guard)
		{
			const int32 Parent = PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, Root);
			if (Parent == INDEX_NONE)
			{
				break;
			}
			Root = Parent;
		}

		const FVector Center = CenterValid[Bone] ? Centers[Bone] : Globals[Bone].GetTranslation();
		const FVector RootSpace = Globals.IsValidIndex(Root) ? Globals[Root].InverseTransformPosition(Center) : Center;

		uint32 Hash = GetTypeHash(FMath::RoundToInt64(RootSpace.X * 100.0));
		Hash = HashCombineFast(Hash, GetTypeHash(FMath::RoundToInt64(RootSpace.Y * 100.0)));
		Hash = HashCombineFast(Hash, GetTypeHash(FMath::RoundToInt64(RootSpace.Z * 100.0)));
		return HashCombineFast(Hash, GetTypeHash(PCGUtilsGeometryCollectionHierarchy::GetLevel(Collection, Bone)));
	}

	/** Random Ranges for one GC input. Emits the input itself when nothing moves. */
	void ExecuteTransformBonesRandom(
		FPCGContext* Context,
		const UPCGGeometryCollectionTransformBonesSettings* Settings,
		const FPCGTaggedData& Input,
		const UPCGGeometryCollectionData& InputData,
		const int32 DataIndex)
	{
		auto PassThrough = [Context, &Input]()
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = PCGGeometryCollectionTransformBonesConstants::CollectionOutputPin;
		};

		const FGeometryCollection& Source = InputData.GetCollection();
		const int32 NumBones = InputData.NumTransforms();

		// Each range is read on its own so a failure names exactly which setting and attribute it was.
		const FText BoneNoun = LOCTEXT("BoneNoun", "bone");
		const FText BonesNoun = LOCTEXT("BonesNoun", "bones");
		TPCGUtilsPointValues<FVector> OffsetMins, OffsetMaxs, ScaleMins, ScaleMaxs;
		TPCGUtilsPointValues<FRotator> RotationMins, RotationMaxs;
		FText Error;
		const bool bRead =
			Settings->OffsetMin.TryReadElements(&InputData, NumBones, OffsetMins, Error, BoneNoun, BonesNoun, LOCTEXT("OffsetMinLabel", "Offset Min"), DataIndex)
			&& Settings->OffsetMax.TryReadElements(&InputData, NumBones, OffsetMaxs, Error, BoneNoun, BonesNoun, LOCTEXT("OffsetMaxLabel", "Offset Max"), DataIndex)
			&& Settings->RotationMin.TryReadElements(&InputData, NumBones, RotationMins, Error, BoneNoun, BonesNoun, LOCTEXT("RotationMinLabel", "Rotation Min"), DataIndex)
			&& Settings->RotationMax.TryReadElements(&InputData, NumBones, RotationMaxs, Error, BoneNoun, BonesNoun, LOCTEXT("RotationMaxLabel", "Rotation Max"), DataIndex)
			&& Settings->ScaleMin.TryReadElements(&InputData, NumBones, ScaleMins, Error, BoneNoun, BonesNoun, LOCTEXT("ScaleMinLabel", "Scale Min"), DataIndex)
			&& Settings->ScaleMax.TryReadElements(&InputData, NumBones, ScaleMaxs, Error, BoneNoun, BonesNoun, LOCTEXT("ScaleMaxLabel", "Scale Max"), DataIndex);
		if (!bRead)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("RangeReadFailed", "GC | Transform Bones: {0}"), Error), Context);
			return;
		}

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(InputData, Source);
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
				EvaluationContext, /*bRequired=*/false, Selection, bHasSelection))
			{
				return;
			}
		}

		// Without a Selection, every piece; with one, exactly the bones it selects.
		TArray<int32> Targets;
		if (bHasSelection)
		{
			Targets = Selection.AsArrayValidated(Source);
			if (Targets.IsEmpty())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("EmptySelection",
					"GC | Transform Bones (GC input {0}): the Selection selected no bones, so nothing moved."),
					FText::AsNumber(DataIndex)), Context);
			}
		}
		else
		{
			PCGUtilsGeometryCollectionHierarchy::GatherPieces(Source, Targets);
		}
		if (Targets.IsEmpty())
		{
			PassThrough();
			return;
		}

		TArray<FTransform> Globals;
		PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Source, Globals);
		TArray<FVector> Centers;
		TArray<bool> CenterValid;
		PCGUtilsGeometryCollectionTransforms::ComputeBoneCenters(Source, Globals, Centers, CenterValid);

		const int32 Seed = Context->GetSeed();

		TArray<int32> Bones;
		TArray<FTransform> Desired;
		for (const int32 Bone : Targets)
		{
			if (!Globals.IsValidIndex(Bone))
			{
				continue;
			}

			FTransformBonesRanges Ranges;
			Ranges.OffsetMin = OffsetMins.Get(Bone);
			Ranges.OffsetMax = OffsetMaxs.Get(Bone);
			Ranges.RotationMin = RotationMins.Get(Bone);
			Ranges.RotationMax = RotationMaxs.Get(Bone);
			Ranges.ScaleMin = ScaleMins.Get(Bone);
			Ranges.ScaleMax = ScaleMaxs.Get(Bone);

			// The pivot frame: the bone's orientation and scale, at its centre or its origin.
			const FTransform& Global = Globals[Bone];
			FTransform Frame = Global;
			if (Settings->Pivot == EPCGGeometryCollectionRandomTransformPivot::BoneCenter && CenterValid[Bone])
			{
				Frame.SetTranslation(Centers[Bone]);
			}

			const FRandomStream Random(static_cast<int32>(HashCombineFast(
				GetTypeHash(Seed), ComputeTransformBonesRandomKey(Source, Bone, Globals, Centers, CenterValid))));
			const FTransform Varied = ApplyTransformBonesVariation(Settings, Ranges, Random, Frame);
			if (Varied.Equals(Frame, UE_KINDA_SMALL_NUMBER * 0.01))
			{
				continue;
			}

			// The bone keeps its placement relative to the pivot frame, and the frame moves.
			Bones.Add(Bone);
			Desired.Add(Global.GetRelativeTransform(Frame) * Varied);
		}

		// Zero ranges (or a variation that rounded to nothing): the input itself, so StateId and every downstream
		// selection survive and the result is bit-identical.
		if (Bones.IsEmpty())
		{
			PassThrough();
			return;
		}

		TSharedRef<FGeometryCollection> Collection = InputData.CreateMutableCopy();
		FPCGUtilsGeometryCollectionBoneTransformResult ApplyResult;
		if (!PCGUtilsGeometryCollectionTransforms::SetBoneGlobalTransforms(
			*Collection, Bones, Desired, Settings->NestedBoneHandling, ApplyResult))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("RandomNestedTargets",
				"GC | Transform Bones (GC input {0}): the Selection selects a bone and one of its ancestors, and "
				"Nested Bone Handling is Error (first nested bone is {1}). Choose Topmost or Independent, or narrow "
				"the Selection."),
				FText::AsNumber(DataIndex),
				FText::AsNumber(ApplyResult.NestedBonesDropped.IsEmpty() ? INDEX_NONE : ApplyResult.NestedBonesDropped[0])), Context);
			return;
		}

		if (!ApplyResult.NestedBonesDropped.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("RandomNestedDropped",
				"GC | Transform Bones (GC input {0}): {1} selected bone(s) were skipped because an ancestor was also "
				"selected and Nested Bone Handling is Topmost; the ancestor's move carries them. First is bone {2}."),
				FText::AsNumber(DataIndex), FText::AsNumber(ApplyResult.NestedBonesDropped.Num()),
				FText::AsNumber(ApplyResult.NestedBonesDropped[0])), Context);
		}
		if (!ApplyResult.UnrepresentableBones.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("RandomUnrepresentable",
				"GC | Transform Bones (GC input {0}): {1} bone(s) were left unchanged because their new transform "
				"cannot be stored (a scale of 0 on some axis, or a sheared parent). First is bone {2}."),
				FText::AsNumber(DataIndex), FText::AsNumber(ApplyResult.UnrepresentableBones.Num()),
				FText::AsNumber(ApplyResult.UnrepresentableBones[0])), Context);
		}
		if (ApplyResult.NumApplied == 0)
		{
			PassThrough();
			return;
		}

		FPCGUtilsGeometryCollectionMutationResult Mutation;
		Mutation.bTransformsChanged = true;
		UPCGGeometryCollectionData* OutputData =
			PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(Context, &InputData, Collection, Mutation);
		if (!OutputData)
		{
			return;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionTransformBonesConstants::CollectionOutputPin;

		UE_LOG(LogPCGUtilsGeometryCollection, Log,
			TEXT("GC | Transform Bones (Random Ranges): %d bone(s) transformed (%d skipped as nested). Result %s (revision %d)"),
			ApplyResult.NumApplied, ApplyResult.NestedBonesDropped.Num(),
			*PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection), OutputData->GetRevision());
	}
}

#if WITH_EDITOR
FText UPCGGeometryCollectionTransformBonesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Transform Bones");
}

FText UPCGGeometryCollectionTransformBonesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Moves, rotates and scales Geometry Collection bones. Random Ranges (default): each piece, or each bone in "
		"the Selection, gets a random offset, rotation and scale from the Min/Max ranges, the same every run for "
		"the same collection and Seed; the ranges can be constants or Bones / @Data attributes. From Points: "
		"writes point transforms back onto the bones they came from, completing the round trip GC Bones To "
		"Points starts; only the difference from where each point started is applied. Transforming a cluster "
		"moves everything beneath it and preserves their relative placement.");
}

TArray<FPCGSettingsOverridableParam> UPCGGeometryCollectionTransformBonesSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}

EPCGChangeType UPCGGeometryCollectionTransformBonesSettings::GetChangeTypeForProperty(
	FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	// The Points pin exists only in From Points mode.
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGGeometryCollectionTransformBonesSettings, Mode))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}

FString UPCGGeometryCollectionTransformBonesSettings::GetAdditionalTitleInformation() const
{
	// Random Ranges is the default and says nothing worth the graph width.
	if (!IsFromPoints())
	{
		return FString();
	}

	// From Points: translation + rotation is the default and says nothing worth the graph width. Anything else changes what
	// the node visibly does, which is exactly what a subtitle is for.
	if (bApplyTranslation && bApplyRotation && !bApplyScale)
	{
		return TEXT("From Points");
	}
	if (AppliesNothing())
	{
		return TEXT("From Points, Nothing");
	}

	TArray<FString> Parts;
	if (bApplyTranslation) { Parts.Add(TEXT("Move")); }
	if (bApplyRotation) { Parts.Add(TEXT("Rotate")); }
	if (bApplyScale) { Parts.Add(TEXT("Scale")); }
	return TEXT("From Points, ") + FString::Join(Parts, TEXT(" + "));
}
#endif

void UPCGGeometryCollectionTransformBonesSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Random Ranges became the default mode. A node saved before then never wrote a Mode, so From Points is put
	// back here, before the saved properties are read, and its Points pin (and wires) come back with it. Only for
	// real loads of saved data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::TransformBonesRandomRanges)
	{
		ApplyLegacyLoadDefaults();
	}
	Super::Serialize(Ar);
}

TArray<FPCGPinProperties> UPCGGeometryCollectionTransformBonesSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionTransformBonesConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	if (IsFromPoints())
	{
		Pins.Emplace_GetRef(
			PCGGeometryCollectionTransformBonesConstants::PointsInputPin,
			EPCGDataType::Point, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
			.SetRequiredPin();
	}
	// Optional. In From Points mode the Points pin is already a selection mechanism, since a bone with no point is
	// not touched, and a Selection narrows that further without filtering the points. In Random Ranges mode it
	// replaces the default target (every piece) with exactly the bones it selects.
	Pins.Emplace(
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(),
		/*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionTransformBonesSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(
		PCGGeometryCollectionTransformBonesConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionTransformBonesSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionTransformBonesElement>();
}

void PCGUtilsGeometryCollectionTransformBones::ApplyFromPoints(
	FPCGContext* Context, const UPCGGeometryCollectionTransformBonesSettings* Settings, const FPCGTaggedData& Input,
	const UPCGGeometryCollectionData* InputData, const FTransform& LocalToWorld, FName OutputPin, bool bQuietWhenUnmoved)
{
	// Passing the input straight through preserves its object identity and StateId, so any selection
	// authored against it downstream still resolves. Publishing an identical revision would break that for
	// no benefit.
	auto PassThrough = [Context, &Input, InputData, OutputPin]()
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = InputData;
		Output.Pin = OutputPin;
	};

	if (Settings->AppliesNothing())
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("NothingApplied",
				"GC Transform Bones has translation, rotation and scale all disabled, so it changed nothing."),
			Context);
		PassThrough();
		return;
	}

	TSharedRef<FGeometryCollection> Collection = InputData->CreateMutableCopy();

	FDataflowTransformSelection Selection;
	bool bHasSelection = false;
	{
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, *Collection);
		if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
			Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
			EvaluationContext, /*bRequired=*/false, Selection, bHasSelection))
		{
			return;
		}
	}

	// Resolved once, before anything is written: every delta is measured against the collection as it
	// arrived, so the result cannot depend on the order bones happen to be processed in.
	TArray<FTransform> GlobalTransforms;
	PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(*Collection, GlobalTransforms);

	TMap<int32, FBoneTargetAccumulator> Targets;
	FGatherStats Stats;
	if (!GatherBoneTargets(
		Context, Settings, *InputData, *Collection, GlobalTransforms, LocalToWorld,
		bHasSelection ? &Selection : nullptr, Targets, Stats))
	{
		return;
	}

	if (Stats.NumNegative > 0 || Stats.NumOutOfRange > 0 || Stats.NumNonFinite > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("InvalidIndices",
				"GC Transform Bones ignored {0} negative, {1} out-of-range bone index/indices and {2} point(s) "
				"with a non-finite transform (collection has {3} bones)."),
			FText::AsNumber(Stats.NumNegative), FText::AsNumber(Stats.NumOutOfRange),
			FText::AsNumber(Stats.NumNonFinite), FText::AsNumber(InputData->NumTransforms())), Context);
	}

	if (Targets.IsEmpty())
	{
		if (!Stats.AllRoutedElsewhere() && !bQuietWhenUnmoved)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("NoTargets", "GC Transform Bones resolved no bones to transform."), Context);
		}
		PassThrough();
		return;
	}

	TArray<int32> Bones;
	TArray<FTransform> Deltas;
	if (!ResolveDuplicates(Context, Settings, Targets, Bones, Deltas))
	{
		return;
	}

	if (bQuietWhenUnmoved)
	{
		// Points that sit where GC | Bones To Points put them ask for no move: the collection goes through as it is,
		// with the same StateId, so selections authored against it still resolve.
		bool bAnyMoved = false;
		for (const FTransform& Delta : Deltas)
		{
			if (!Delta.Equals(FTransform::Identity, 1.e-4))
			{
				bAnyMoved = true;
				break;
			}
		}
		if (!bAnyMoved)
		{
			PassThrough();
			return;
		}
	}

	TArray<FTransform> DesiredGlobals;
	DesiredGlobals.Reserve(Bones.Num());
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		DesiredGlobals.Add(
			ResolveDesiredGlobal(Bones[Index], GlobalTransforms, LocalToWorld, Deltas[Index]));
	}

	FPCGUtilsGeometryCollectionBoneTransformResult ApplyResult;
	if (!PCGUtilsGeometryCollectionTransforms::SetBoneGlobalTransforms(
		*Collection, Bones, DesiredGlobals, Settings->NestedBoneHandling, ApplyResult))
	{
		// The only refusal the library reports for a well-formed request.
		PCGLog::LogErrorOnGraph(
			LOCTEXT("NestedTargets",
				"GC Transform Bones was asked to transform a bone and one of its ancestors at the same time, "
				"with Nested Bone Handling set to Error. Moving a cluster already moves everything beneath "
				"it; choose Topmost or Independent to say which you meant."), Context);
		return;
	}

	if (!ApplyResult.NestedBonesDropped.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("NestedDropped",
				"GC Transform Bones skipped {0} bone(s) whose ancestor was also transformed; the ancestor's "
				"move carries them."),
			FText::AsNumber(ApplyResult.NestedBonesDropped.Num())), Context);
	}

	if (!ApplyResult.UnrepresentableBones.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("Unrepresentable",
				"GC Transform Bones could not represent the requested transform for {0} bone(s), usually a "
				"zero or sheared scale, and left them unchanged."),
			FText::AsNumber(ApplyResult.UnrepresentableBones.Num())), Context);
	}

	if (ApplyResult.NumApplied == 0)
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("NothingMoved", "GC Transform Bones transformed no bones."), Context);
		PassThrough();
		return;
	}

	// Transforms only: no bone was added, removed or reparented, and geometry is stored bone-local so not a
	// vertex changed. The publisher carries the piece mesh cache across unchanged and drops Proximity, which
	// is the one derived thing moving a bone invalidates.
	FPCGUtilsGeometryCollectionMutationResult Mutation;
	Mutation.bTransformsChanged = true;

	UPCGGeometryCollectionData* OutputData = PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(
		Context, InputData, Collection, Mutation);
	if (!OutputData)
	{
		return;
	}

	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
	Output.Data = OutputData;
	Output.Pin = OutputPin;

	UE_LOG(LogPCGUtilsGeometryCollection, Log,
		TEXT("GC Transform Bones: %d point(s) -> %d bone(s) transformed (%d skipped as nested, %d not "
			"selected). Result %s (revision %d)"),
		Stats.NumConsidered, ApplyResult.NumApplied, ApplyResult.NestedBonesDropped.Num(),
		Stats.NumUnselected,
		*PCGUtilsGeometryCollectionHelpers::DescribeCollection(*Collection), OutputData->GetRevision());
}

bool FPCGGeometryCollectionTransformBonesElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGGeometryCollectionTransformBonesSettings* Settings =
		Context->GetInputSettings<UPCGGeometryCollectionTransformBonesSettings>();
	check(Settings);

	// Points are only read in From Points mode; Random Ranges works in collection space.
	const FTransform LocalToWorld = Settings->IsFromPoints()
		? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, /*MeshData=*/nullptr, Settings->bPointsAreWorldSpace)
		: FTransform::Identity;

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGGeometryCollectionTransformBonesConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidInput", "GC Transform Bones skipped an input with no valid Geometry Collection."),
				Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		if (InputData->NumTransforms() == 0)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("EmptyCollection", "GC Transform Bones received an empty Geometry Collection."), Context);
			continue;
		}

		if (!Settings->IsFromPoints())
		{
			ExecuteTransformBonesRandom(Context, Settings, Input, *InputData, DataIndex);
			continue;
		}

		PCGUtilsGeometryCollectionTransformBones::ApplyFromPoints(
			Context, Settings, Input, InputData, LocalToWorld,
			PCGGeometryCollectionTransformBonesConstants::CollectionOutputPin, /*bQuietWhenUnmoved=*/false);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
