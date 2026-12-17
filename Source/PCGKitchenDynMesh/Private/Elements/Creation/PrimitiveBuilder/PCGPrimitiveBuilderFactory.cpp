// Copyright Max Harris

#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "PCGContext.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGPrimitiveBuilderFactory"

namespace
{
	void AddFittingToCrc(FArchiveCrc32& Ar, const FPCGUtilsFittingDetails& Fitting)
	{
		uint8 AxisOrder = static_cast<uint8>(Fitting.Orientation.AxisOrder);
		uint8 Construction = static_cast<uint8>(Fitting.Orientation.RotationConstruction);
		Ar << AxisOrder << Construction;
		uint8 FitMode = static_cast<uint8>(Fitting.ScaleToFit.ScaleToFitMode);
		uint8 FitUniform = static_cast<uint8>(Fitting.ScaleToFit.ScaleToFit);
		uint8 FitX = static_cast<uint8>(Fitting.ScaleToFit.ScaleToFitX);
		uint8 FitY = static_cast<uint8>(Fitting.ScaleToFit.ScaleToFitY);
		uint8 FitZ = static_cast<uint8>(Fitting.ScaleToFit.ScaleToFitZ);
		Ar << FitMode << FitUniform << FitX << FitY << FitZ;

		auto AddAxis = [&Ar](const FPCGUtilsSingleJustifyDetails& Axis, bool bEnabled)
		{
			uint8 From = static_cast<uint8>(Axis.From);
			uint8 To = static_cast<uint8>(Axis.To);
			double FromValue = Axis.FromValue;
			double ToValue = Axis.ToValue;
			Ar << bEnabled << From << To << FromValue << ToValue;
		};
		AddAxis(Fitting.Justification.JustifyX, Fitting.Justification.bDoJustifyX);
		AddAxis(Fitting.Justification.JustifyY, Fitting.Justification.bDoJustifyY);
		AddAxis(Fitting.Justification.JustifyZ, Fitting.Justification.bDoJustifyZ);

		FVector PaddingMin = Fitting.PaddingMin;
		FVector PaddingMax = Fitting.PaddingMax;
		FVector LocalLocation = Fitting.LocalTransform.GetLocation();
		FQuat LocalRotation = Fitting.LocalTransform.GetRotation();
		FVector LocalScale = Fitting.LocalTransform.GetScale3D();
		Ar << PaddingMin << PaddingMax << LocalLocation << LocalRotation << LocalScale;
	}

	class FPrimitiveBuilderLeafOperation final : public FPCGUtilsDynMeshBuilderOperation
	{
	public:
		explicit FPrimitiveBuilderLeafOperation(const UPCGPrimitiveBuilderFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Build(
			const FPCGUtilsDynMeshBuildContext& BuildContext, FPCGUtilsDynMeshBuildResult& OutResult) const override
		{
			FPCGContext* EvaluationContext = BuildContext.Context ? BuildContext.Context : Context;
			UDynamicMesh* LeafMesh = PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(EvaluationContext);
			if (!Factory || !Factory->Primitive)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("LeafNoPrimitive", "Primitive Builder has no primitive type configured."), EvaluationContext);
				return false;
			}

			FTransform PlacementTransform;
			if (BuildContext.IsAuthored())
			{
				// No seed: the primitive as authored, its pivot at the Builder origin. Nothing to fit to, so the native
				// bounds are not even measured.
				Factory->Fitting.ComputeAuthoredTransform(BuildContext.SeedTransform, PlacementTransform);
			}
			else
			{
				const UE::Geometry::FAxisAlignedBox3d NativeBounds = GetNativeBounds(EvaluationContext);
				const FBox CandidateBounds(FVector(NativeBounds.Min), FVector(NativeBounds.Max));

				FString OrientationError;
				if (!Factory->Fitting.Orientation.Validate(OrientationError))
				{
					PCGLog::LogErrorOnGraph(FText::FromString(FString::Printf(TEXT("Seed %d: %s"), BuildContext.SeedIndex, *OrientationError)), EvaluationContext);
					return false;
				}
				Factory->Fitting.ComputeLocalTransform(
					BuildContext.GetFittingTransform(), BuildContext.GetFittingBounds(), CandidateBounds, PlacementTransform,
					BuildContext.UnfittedSeedScale);
			}

			Factory->Primitive->AppendPrimitive(LeafMesh, PlacementTransform);

			// The leaf owns this mesh outright; every decorator above is free to mutate it in place.
			UPCGDynamicMeshData* MeshData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(EvaluationContext);
			MeshData->Initialize(LeafMesh, /*bCanTakeOwnership=*/true, Factory->Primitive->GetPrimitiveMaterials());
			OutResult.SetMeshData(MeshData);

			// Record where this primitive actually landed, so decorators above can transform in the shape's
			// own space rather than the actor's.
			OutResult.SetBuilderFrame(PlacementTransform);
			return true;
		}

	private:
		/** Generates the primitive once at identity to measure its native bounds; the config is static per node, so the reference mesh is cached across every seed this operation is evaluated for. */
		UE::Geometry::FAxisAlignedBox3d GetNativeBounds(FPCGContext* EvaluationContext) const
		{
			if (!ReferenceMesh)
			{
				ReferenceMesh = PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(EvaluationContext);
				Factory->Primitive->AppendPrimitive(ReferenceMesh, FTransform::Identity);
			}
			if (const UE::Geometry::FDynamicMesh3* MeshPtr = ReferenceMesh->GetMeshPtr())
			{
				return MeshPtr->GetBounds();
			}
			return UE::Geometry::FAxisAlignedBox3d();
		}

		TObjectPtr<const UPCGPrimitiveBuilderFactoryData> Factory;
		mutable TObjectPtr<UDynamicMesh> ReferenceMesh;
	};
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGPrimitiveBuilderFactoryData::CreateOperationInternal() const
{
	return MakeShared<FPrimitiveBuilderLeafOperation>(this);
}

void UPCGPrimitiveBuilderFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}

	uint32 PrimitiveClassHash = Primitive ? GetTypeHash(Primitive->GetClass()) : 0;
	Ar << PrimitiveClassHash;
	if (Primitive)
	{
		// Folds every reflected primitive parameter (Radius, Steps, Origin, PrimitiveOptions, ...) into the CRC so
		// tweaking them invalidates downstream caches. Only the properties the primitive classes declare: Primitive is a
		// fresh UPCGSettings object per execution, and serializing the whole object also folded in engine-owned
		// UPCGSettings state that differs between two otherwise identical objects, so an unchanged Builder never had
		// the same full CRC twice (PCGUtils.DynMesh.BuilderParity.ChainCacheIdentity).
		for (TFieldIterator<FProperty> It(Primitive->GetClass()); It; ++It)
		{
			const UClass* Owner = It->GetOwnerClass();
			if (!Owner || !Owner->IsChildOf(UPCGCreatePrimitiveSettingsBase::StaticClass()))
			{
				continue;
			}
			FString Value;
			It->ExportTextItem_Direct(Value, It->ContainerPtrToValuePtr<void>(Primitive.Get()), nullptr, nullptr, PPF_None);
			FString Name = It->GetName();
			Ar << Name << Value;
		}
	}

	AddFittingToCrc(Ar, Fitting);
}

void UPCGPrimitiveBuilderProviderSettingsBase::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Scale To Fit became None by default. A node saved before then never wrote the old default (Uniform), so it is put
	// back here, before the saved properties are read; a mode the node did save then overrides it. Only for real loads
	// of saved data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BuilderScaleToFitOffByDefault)
	{
		Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
	}
	Super::Serialize(Ar);
}

FName UPCGPrimitiveBuilderProviderSettingsBase::GetMainOutputPin() const
{
	return PCGUtilsDynMeshBuilderFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGPrimitiveBuilderProviderSettingsBase::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId();
}

UPCGUtilsDynMeshFactoryData* UPCGPrimitiveBuilderProviderSettingsBase::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	// Built from this node's own properties, so any PCG override applied to them is already reflected here.
	UPCGCreatePrimitiveSettingsBase* PrimitiveSettings = CreatePrimitiveSettings(InContext);
	if (!PrimitiveSettings)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("NoPrimitiveSettings", "This Builder could not construct its primitive options."), InContext);
		return nullptr;
	}

	UPCGPrimitiveBuilderFactoryData* Factory = InFactory
		? Cast<UPCGPrimitiveBuilderFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGPrimitiveBuilderFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Primitive = PrimitiveSettings;
	Factory->Fitting = Fitting;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
