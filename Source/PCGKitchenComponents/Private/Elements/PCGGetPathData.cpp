#include "Elements/PCGGetPathData.h"

#include "Modifiers/PCGUtilsModifierStack.h"
#include "PCGUtilsComponentHelpers.h"
#include "PCGUtilsHelpers.h"
#include "Algo/Transform.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Data/PCGPathPoint.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "GameFramework/Actor.h"
#include "Interfaces/PCGPathProvider.h"
#include "Metadata/PCGMetadata.h"
#include "Components/SplineComponent.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGetPathDataElement"

UPCGGetPathDataSettings::UPCGGetPathDataSettings()
{
	Mode = EPCGGetDataFromActorMode::ParseActorComponents;
	bAlwaysRequeryActors = true;
}

#if WITH_EDITOR
FText UPCGGetPathDataSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Get PCG Path Data");
}

FText UPCGGetPathDataSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Collects PCG path providers as point-array data or spline data. Spline components are copied directly in spline mode.");
}

EPCGChangeType UPCGGetPathDataSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGGetPathDataSettings, OutputMode))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

TArray<FPCGPinProperties> UPCGGetPathDataSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	if (OutputMode == EPCGPathDataOutputMode::SplineData)
	{
		PinProperties.Emplace(TEXT("Spline"), EPCGDataType::Spline);
	}
	else
	{
		PinProperties.Emplace(TEXT("Points"), EPCGDataType::Point);
	}
	return PinProperties;
}

FPCGElementPtr UPCGGetPathDataSettings::CreateElement() const
{
	return MakeShared<FPCGGetPathElement>();
}

void FPCGGetPathElement::ProcessActor(
	FPCGContext* Context,
	const UPCGDataFromActorSettings* Settings,
	AActor* FoundActor) const
{
	check(Context && Settings);
	if (!IsValid(FoundActor)) return;

	const UPCGGetPathDataSettings* GetSettings = CastChecked<UPCGGetPathDataSettings>(Settings);
	const FPCGDataFromActorContext* ActorContext = static_cast<const FPCGDataFromActorContext*>(Context);
	if (GetSettings->bOutputPathIndex && GetSettings->PathIndexAttributeName.IsNone())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoPathIndexName", "Output Path Index is on but Path Index Attribute Name is None; no path index is written."), Context);
	}
	if (GetSettings->bOutputIsHole && GetSettings->IsHoleAttributeName.IsNone())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoIsHoleName", "Output Is Hole is on but Is Hole Attribute Name is None; no hole flag is written."), Context);
	}
	auto HasPathProvider = [](const AActor* Actor)
	{
		if (!IsValid(Actor)) return false;
		if (Actor->GetClass()->ImplementsInterface(UPCGPathProvider::StaticClass())) return true;
		TInlineComponentArray<UActorComponent*, 8> CandidateComponents;
		Actor->GetComponents(CandidateComponents);
		return CandidateComponents.ContainsByPredicate([](const UActorComponent* Component)
		{
			return IsValid(Component) && Component->GetClass()->ImplementsInterface(UPCGPathProvider::StaticClass());
		});
	};

	AActor* ProviderActor = FoundActor;
	const bool bSelfOrOriginalSelection = GetSettings->ActorSelector.ActorFilter == EPCGActorFilter::Self
		|| GetSettings->ActorSelector.ActorFilter == EPCGActorFilter::Original;
	if (bSelfOrOriginalSelection && !HasPathProvider(ProviderActor))
	{
		const IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
		const IPCGGraphExecutionSource* OriginalSource = ExecutionSource
			? ExecutionSource->GetExecutionState().GetOriginalSource()
			: nullptr;
		AActor* OriginalActor = OriginalSource
			? OriginalSource->GetExecutionState().GetTypedTarget<AActor>()
			: nullptr;
		if (IsValid(OriginalActor) && HasPathProvider(OriginalActor)) ProviderActor = OriginalActor;
	}

	const auto NameToString = [](const FName& Name) { return Name.ToString(); };
	TSet<FString> ActorTags;
	Algo::Transform(ProviderActor->Tags, ActorTags, NameToString);

	auto ProcessProvider = [&](const UObject* Provider, USceneComponent* SceneComponent,
		const FTransform& LocalToWorld, const TArray<FName>* ProviderTags)
	{
		if (!IsValid(Provider) || !Provider->GetClass()->ImplementsInterface(UPCGPathProvider::StaticClass())) return;
		if (!ShouldProcessPathProvider(Context, GetSettings, Provider)) return;

		const FPathComponentData PathData = IPCGPathProvider::Execute_GetPathData(Provider);

		// One output per path. PathIndex is INDEX_NONE for a single-path provider, which writes no path attributes.
		// ModifiedSpline: a result of the provider's modifier stack. In spline mode it is emitted as is; in points
		// mode ProviderPoints are its control points and its @Data (modifier attributes) is carried over.
		auto EmitPath = [&](TArray<FPCGPathPoint>&& ProviderPoints, bool bIsLocalSpace, bool bIsLinearPath, bool bIsClosed,
			int32 PathIndex, bool bIsHole, UPCGSplineData* ModifiedSpline)
		{
			UPCGData* ProducedData = nullptr;
			UPCGMetadata* Metadata = nullptr;

			if (GetSettings->OutputMode == EPCGPathDataOutputMode::SplineData && ModifiedSpline)
			{
				ProducedData = ModifiedSpline;
				Metadata = ModifiedSpline->MutableMetadata();
			}
			else if (GetSettings->OutputMode == EPCGPathDataOutputMode::SplineData)
			{
				UPCGSplineData* SplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
				const USplineComponent* SplineComponent = PathIndex == INDEX_NONE ? Cast<USplineComponent>(Provider) : nullptr;
				if (SplineComponent)
				{
					// Preserve the source component's exact control points, tangents, rotations, scales and transform.
					bIsClosed = SplineComponent->IsClosedLoop();
					SplineData->Initialize(SplineComponent);
				}
				else
				{
					if (ProviderPoints.IsEmpty()) return;

					TArray<FSplinePoint> SplinePoints;
					SplinePoints.Reserve(ProviderPoints.Num());
					for (int32 Index = 0; Index < ProviderPoints.Num(); ++Index)
					{
						const FPCGPathPoint& PathPoint = ProviderPoints[Index];
						const bool bHasTangents = !PathPoint.ArriveTangent.IsNearlyZero()
							|| !PathPoint.LeaveTangent.IsNearlyZero();
						const ESplinePointType::Type PointType = bIsLinearPath
							? ESplinePointType::Linear
							: (bHasTangents ? ESplinePointType::CurveCustomTangent : ESplinePointType::Curve);
						SplinePoints.Emplace(
							static_cast<float>(Index), PathPoint.Transform.GetLocation(),
							PathPoint.ArriveTangent, PathPoint.LeaveTangent,
							PathPoint.Transform.Rotator(), PathPoint.Transform.GetScale3D(), PointType);
					}
					SplineData->Initialize(SplinePoints, bIsClosed,
						bIsLocalSpace ? LocalToWorld : FTransform::Identity);
				}
				ProducedData = SplineData;
				Metadata = SplineData->MutableMetadata();
			}
			else
			{
				if (ProviderPoints.IsEmpty()) return;
				if (bIsLocalSpace)
				{
					for (FPCGPathPoint& Point : ProviderPoints)
					{
						Point.Transform = Point.Transform * LocalToWorld;
						Point.ArriveTangent = LocalToWorld.TransformVector(Point.ArriveTangent);
						Point.LeaveTangent = LocalToWorld.TransformVector(Point.LeaveTangent);
					}
				}
				UPCGPointArrayData* PointData = UPCGUtilsHelpers::CreatePointArrayDataFromPathPoints(Context, ProviderPoints);
				if (!PointData) return;
				ProducedData = PointData;
				Metadata = PointData->MutableMetadata();
				FPCGUtilsModifierHelpers::CopyDataDomain(ModifiedSpline, PointData);

				if (Metadata && !bIsLinearPath)
				{
					FPCGMetadataDomain* ElementsDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
					FPCGMetadataAttribute<FVector>* ArriveTangentAttribute = ElementsDomain
						? ElementsDomain->FindOrCreateAttribute<FVector>(FName("ArriveTangent"), FVector::ZeroVector, true, true)
						: nullptr;
					FPCGMetadataAttribute<FVector>* LeaveTangentAttribute = ElementsDomain
						? ElementsDomain->FindOrCreateAttribute<FVector>(FName("LeaveTangent"), FVector::ZeroVector, true, true)
						: nullptr;
					auto MetadataEntries = PointData->GetMetadataEntryValueRange();
					for (int32 Index = 0; Index < ProviderPoints.Num(); ++Index)
					{
						ElementsDomain->InitializeOnSet(MetadataEntries[Index]);
						if (ArriveTangentAttribute) ArriveTangentAttribute->SetValue(MetadataEntries[Index], ProviderPoints[Index].ArriveTangent);
						if (LeaveTangentAttribute) LeaveTangentAttribute->SetValue(MetadataEntries[Index], ProviderPoints[Index].LeaveTangent);
					}
				}
			}

			if (Metadata)
			{
				if (FPCGMetadataAttribute<bool>* IsClosedAttribute = Metadata->FindOrCreateAttribute<bool>(
					FPCGAttributeIdentifier(FName("IsClosed"), PCGMetadataDomainID::Data),
					bIsClosed, false, false, true))
				{
					IsClosedAttribute->SetValue(PCGInvalidEntryKey, bIsClosed);
				}

				if (PathIndex != INDEX_NONE)
				{
					if (GetSettings->bOutputPathIndex && !GetSettings->PathIndexAttributeName.IsNone())
					{
						if (FPCGMetadataAttribute<int32>* Attribute = Metadata->FindOrCreateAttribute<int32>(
							FPCGAttributeIdentifier(GetSettings->PathIndexAttributeName, PCGMetadataDomainID::Data), PathIndex, false, true, true))
						{
							Attribute->SetValue(PCGInvalidEntryKey, PathIndex);
						}
					}
					if (GetSettings->bOutputIsHole && !GetSettings->IsHoleAttributeName.IsNone())
					{
						if (FPCGMetadataAttribute<bool>* Attribute = Metadata->FindOrCreateAttribute<bool>(
							FPCGAttributeIdentifier(GetSettings->IsHoleAttributeName, PCGMetadataDomainID::Data), bIsHole, false, true, true))
						{
							Attribute->SetValue(PCGInvalidEntryKey, bIsHole);
						}
					}
				}

				if (SceneComponent)
				{
					UPCGUtilPathDataLibrary::GetComponentDataFromSettings(
						Metadata, &GetSettings->ComponentSettings, SceneComponent);
				}
				UPCGUtilPathDataLibrary::GetPathDataFromSettings(
					Metadata, &GetSettings->PathSettings, &PathData);
			}

			TSet<FString> AdditionalTags;
			ProcessPathComponent(Context, GetSettings, ProviderActor, Provider, ProducedData, Metadata, AdditionalTags);

			FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
			TaggedData.Data = ProducedData;
			TaggedData.Pin = GetSettings->OutputMode == EPCGPathDataOutputMode::SplineData ? TEXT("Spline") : TEXT("Points");
			if (ProviderTags) Algo::Transform(*ProviderTags, TaggedData.Tags, NameToString);
			TaggedData.Tags.Append(ActorTags);
			TaggedData.Tags.Append(AdditionalTags);
		};

		// Runs the provider's modifier stack, when it has one, and emits every result.
		auto EmitThroughStack = [&](TArray<FPCGPathPoint>&& ProviderPoints, bool bIsLocalSpace, bool bIsLinearPath, bool bIsClosed,
			int32 PathIndex, bool bIsHole)
		{
			if (!FPCGUtilsModifierHelpers::HasStack(Provider))
			{
				EmitPath(MoveTemp(ProviderPoints), bIsLocalSpace, bIsLinearPath, bIsClosed, PathIndex, bIsHole, nullptr);
				return;
			}

			UPCGSplineData* SourceSpline = nullptr;
			const USplineComponent* SplineComponent = PathIndex == INDEX_NONE ? Cast<USplineComponent>(Provider) : nullptr;
			if (SplineComponent && GetSettings->OutputMode == EPCGPathDataOutputMode::SplineData)
			{
				SourceSpline = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
				SourceSpline->Initialize(SplineComponent);
			}
			else
			{
				if (ProviderPoints.IsEmpty()) return;
				SourceSpline = FPCGUtilsComponentPathHelpers::MakeSpline(Context, ProviderPoints, bIsLocalSpace, LocalToWorld, bIsLinearPath, bIsClosed);
			}

			for (UPCGSplineData* Result : FPCGUtilsModifierHelpers::ApplyOwnerStackToPath(Context, Provider, SourceSpline, !GetSettings->ComponentSettings.bSuppressWarnings))
			{
				EmitPath(FPCGUtilsComponentPathHelpers::SplineToPathPoints(Result), /*bIsLocalSpace=*/false,
					FPCGUtilsModifierHelpers::IsLinearSpline(Result), Result->IsClosed(), PathIndex, bIsHole, Result);
			}
		};

		const int32 PathCount = IPCGPathProvider::Execute_GetPCGPathCount(Provider);
		if (PathCount <= 0)
		{
			bool bIsLocalSpace = false;
			bool bIsLinearPath = true;
			bool bIsClosed = false;
			TArray<FPCGPathPoint> ProviderPoints;
			// A spline component in spline mode is copied directly; everything else goes through its points.
			if (!(GetSettings->OutputMode == EPCGPathDataOutputMode::SplineData && Cast<USplineComponent>(Provider)))
			{
				ProviderPoints = IPCGPathProvider::Execute_GetPCGPathPoints(Provider, bIsLocalSpace, bIsLinearPath, bIsClosed);
				if (ProviderPoints.IsEmpty()) return;
			}
			EmitThroughStack(MoveTemp(ProviderPoints), bIsLocalSpace, bIsLinearPath, bIsClosed, INDEX_NONE, false);
			return;
		}

		for (int32 PathIndex = 0; PathIndex < PathCount; ++PathIndex)
		{
			bool bIsLocalSpace = false;
			bool bIsLinearPath = true;
			bool bIsClosed = false;
			bool bIsHole = false;
			TArray<FPCGPathPoint> ProviderPoints = IPCGPathProvider::Execute_GetPCGPathPointsAt(
				Provider, PathIndex, bIsLocalSpace, bIsLinearPath, bIsClosed, bIsHole);
			EmitThroughStack(MoveTemp(ProviderPoints), bIsLocalSpace, bIsLinearPath, bIsClosed, PathIndex, bIsHole);
		}
	};

	// Actors can provide paths directly. Their local points are relative to the actor transform.
	ProcessProvider(ProviderActor, nullptr, ProviderActor->GetActorTransform(), nullptr);

	TInlineComponentArray<UActorComponent*, 8> Components;
	ProviderActor->GetComponents(Components);
	for (UActorComponent* Component : Components)
	{
		if (!IsValid(Component)
			|| !ActorContext->ComponentSelector.FilterComponent(Component)
			|| !Component->GetClass()->ImplementsInterface(UPCGPathProvider::StaticClass()))
		{
			continue;
		}

		USceneComponent* SceneComponent = Cast<USceneComponent>(Component);
		const FTransform LocalToWorld = SceneComponent
			? SceneComponent->GetComponentTransform()
			: ProviderActor->GetActorTransform();
		ProcessProvider(Component, SceneComponent, LocalToWorld, &Component->ComponentTags);
	}
}

void FPCGGetPathElement::ProcessPathComponent(FPCGContext* Context, const UPCGGetPathDataSettings* Settings,
                                              const AActor* Actor, const UObject* PathProvider, UPCGData* ProducedData,
                                              UPCGMetadata* MutableMetadata, TSet<FString>& OutTags) const
{
}


#undef LOCTEXT_NAMESPACE
