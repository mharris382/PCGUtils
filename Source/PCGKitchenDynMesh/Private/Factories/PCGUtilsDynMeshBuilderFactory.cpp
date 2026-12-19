// Copyright Max Harris
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#include "Factories/PCGUtilsDynMeshBuilderFactory.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Elements/Creation/PCGDynMeshFromBuilder.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

PCG_DEFINE_TYPE_INFO(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo, UPCGUtilsDynMeshBuilderFactoryData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo)

bool FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::SupportsConversionTo(
	const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType,
	TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const
{
	if (OutputType.IsSameType(EPCGDataType::DynamicMesh))
	{
		if (OptionalOutConversionSettings)
		{
			*OptionalOutConversionSettings = UPCGDynMeshFromBuilderSettings::StaticClass();
		}
		if (OptionalOutCompatibilityMessage)
		{
			*OptionalOutCompatibilityMessage = NSLOCTEXT("PCGUtilsDynMeshBuilderFactory", "BuilderToDynMesh", "Convert with Builder | To DynMesh");
		}
		return true;
	}
	return Super::SupportsConversionTo(ThisType, OutputType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage);
}

namespace
{
	/** Places a Builder as a finished mesh. See UPCGUtilsDynMeshBuilderFactoryData::CreatePlacementOperation. */
	class FFinishedMeshPlacementOperation final : public FPCGUtilsDynMeshBuilderOperation
	{
	public:
		FFinishedMeshPlacementOperation(const TSharedPtr<FPCGUtilsDynMeshBuilderOperation>& InChain, const FPCGUtilsFittingDetails& InFitting)
			: Chain(InChain), Fitting(InFitting) {}

		virtual bool Build(const FPCGUtilsDynMeshBuildContext& BuildContext, FPCGUtilsDynMeshBuildResult& OutResult) const override
		{
			if (BuildContext.IsAuthored())
			{
				// Nothing to fit to: the finished mesh at its own size.
				return Chain->Build(BuildContext, OutResult);
			}

			FPCGContext* EvaluationContext = BuildContext.Context ? BuildContext.Context : Context;
			if (!EnsureFinished(EvaluationContext))
			{
				return false;
			}

			FString OrientationError;
			if (!Fitting.Orientation.Validate(OrientationError))
			{
				PCGLog::LogErrorOnGraph(FText::FromString(FString::Printf(TEXT("Seed %d: %s"), BuildContext.SeedIndex, *OrientationError)), EvaluationContext);
				return false;
			}
			FTransform Placement;
			Fitting.ComputeLocalTransform(BuildContext.GetFittingTransform(), BuildContext.GetFittingBounds(), ShapeBounds, Placement,
				BuildContext.UnfittedSeedScale);

			UE::Geometry::FDynamicMesh3 Mesh(*Finished.MeshData->GetDynamicMesh()->GetMeshPtr());
			MeshTransforms::ApplyTransform(Mesh, UE::Geometry::FTransformSRT3d(Placement), /*bReverseOrientationIfNeeded=*/true);

			TArray<UMaterialInterface*> Materials;
			for (UMaterialInterface* Material : Finished.MeshData->GetMaterials())
			{
				Materials.Add(Material);
			}
			UPCGDynamicMeshData* MeshData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(EvaluationContext);
			MeshData->Initialize(MoveTemp(Mesh), MoveTemp(Materials));
			OutResult.SetMeshData(MeshData);
			if (Finished.SelectionData)
			{
				// The copy keeps every element ID, so the same selection names the same elements.
				UPCGDynamicMeshSelectionData* Selection = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(EvaluationContext);
				Selection->Initialize(MeshData, UE::Geometry::FGeometrySelection(Finished.SelectionData->GetSelection()));
				OutResult.SetSelectionData(Selection);
				OutResult.bLegacySelection = Finished.bLegacySelection;
			}
			if (Finished.bHasBuilderFrame)
			{
				OutResult.SetBuilderFrame(Finished.BuilderFrame);
				OutResult.MoveBuilderFrame(Placement);
			}
			return true;
		}

	private:
		/** Builds the mesh the first time it is needed and keeps it for every later placement. */
		bool EnsureFinished(FPCGContext* EvaluationContext) const
		{
			if (bTriedToFinish)
			{
				return Finished.IsValid();
			}
			bTriedToFinish = true;
			const FPCGUtilsDynMeshBuildContext Authored = PCGUtilsDynMeshBuilderRealization::MakeAuthoredBuildContext(
				EvaluationContext, EPCGUtilsDynMeshBuilderSpace::ActorLocal, NSLOCTEXT("PCGUtilsDynMeshBuilderFactory", "FinishedMesh", "Builder"));
			FPCGUtilsDynMeshBuildResult Result;
			if (!Chain->Build(Authored, Result) || !Result.IsValid())
			{
				return false;
			}

			// The finished mesh already has the shape's Local Transform in it, and fitting applies that again. Take it back
			// out, so a chain that changes nothing lands exactly where the shape alone does.
			const FTransform& Local = Fitting.LocalTransform;
			if (!Local.Equals(FTransform::Identity, 0.0))
			{
				if (Local.GetScale3D().GetAbsMin() <= UE_SMALL_NUMBER)
				{
					// Flattened by its own Local Transform: that cannot be undone, so fit the flat mesh as it is.
					Fitting.LocalTransform = FTransform::Identity;
				}
				else
				{
					Result.MeshData->GetMutableDynamicMesh()->EditMesh([&Local](UE::Geometry::FDynamicMesh3& Mesh)
					{
						MeshTransforms::ApplyTransformInverse(Mesh, UE::Geometry::FTransformSRT3d(Local), /*bReverseOrientationIfNeeded=*/true);
					});
					if (Result.bHasBuilderFrame)
					{
						Result.SetBuilderFrame(FTransform(
							Local.GetRotation().Inverse() * Result.BuilderFrame.GetRotation(),
							Local.InverseTransformPosition(Result.BuilderFrame.GetLocation())));
					}
				}
			}

			ShapeBounds = FBox(Result.MeshData->GetDynamicMesh()->GetMeshRef().GetBounds());
			if (!ShapeBounds.IsValid || Result.MeshData->GetDynamicMesh()->GetMeshRef().VertexCount() == 0)
			{
				ShapeBounds = FBox(FVector::ZeroVector, FVector::ZeroVector);
			}
			Finished = Result;
			return true;
		}

		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Chain;
		mutable FPCGUtilsFittingDetails Fitting;
		// The meshes are owned by the context that built them, which outlives this operation.
		mutable FPCGUtilsDynMeshBuildResult Finished;
		mutable FBox ShapeBounds = FBox(ForceInit);
		mutable bool bTriedToFinish = false;
	};
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGUtilsDynMeshBuilderFactoryData::CreatePlacementOperation(FPCGContext* InContext) const
{
	FPCGUtilsFittingDetails Fitting;
	if (GetCarriedFitting(Fitting))
	{
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Chain = CreateOperation(InContext);
		if (!Chain)
		{
			return nullptr;
		}
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Placement = MakeShared<FFinishedMeshPlacementOperation>(Chain, Fitting);
		Placement->BindContext(InContext);
		return Placement;
	}

	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = CreateOperationInternal();
	if (!Operation)
	{
		return nullptr;
	}
	Operation->BindContext(InContext);
	Operation->bPlaceChildren = true;
	return Operation->Prepare() ? Operation : nullptr;
}

bool FPCGUtilsDynMeshBuildResult::IsValid() const
{
	const UDynamicMesh* MeshObject = MeshData ? MeshData->GetDynamicMesh() : nullptr;
	return MeshObject != nullptr && MeshObject->GetMeshPtr() != nullptr;
}

const UPCGData* FPCGUtilsDynMeshBuildResult::GetProcessInputData() const
{
	return SelectionData ? static_cast<const UPCGData*>(SelectionData) : static_cast<const UPCGData*>(MeshData);
}

void FPCGUtilsDynMeshBuildResult::SetMeshData(UPCGDynamicMeshData* InMeshData)
{
	if (MeshData != InMeshData)
	{
		// The old selection referenced the mesh being replaced, so it cannot stay active.
		SelectionData = nullptr;
		bLegacySelection = false;
	}
	MeshData = InMeshData;
}

void FPCGUtilsDynMeshBuildResult::SetBuilderFrame(const FTransform& InFrame)
{
	// Rotation and location only - see the note on BuilderFrame about why a pivot carries no scale.
	BuilderFrame = FTransform(InFrame.GetRotation(), InFrame.GetLocation());
	bHasBuilderFrame = true;
}

void FPCGUtilsDynMeshBuildResult::MoveBuilderFrame(const FTransform& GeometryTransform)
{
	if (!bHasBuilderFrame)
	{
		return;
	}

	// Track where the frame's *origin* ends up, rather than composing the two transforms. This distinction
	// matters: a scale performed about the frame's own origin composes to a transform carrying a compensating
	// translation, which would drag the frame even though the pivot demonstrably did not move. Asking where
	// the origin landed gives zero motion in that case, and the expected motion for a translation.
	SetBuilderFrame(FTransform(
		GeometryTransform.GetRotation() * BuilderFrame.GetRotation(),
		GeometryTransform.TransformPosition(BuilderFrame.GetLocation())));
}

void FPCGUtilsDynMeshBuildResult::SetSelectionData(const UPCGDynamicMeshSelectionData* InSelectionData)
{
	checkf(!InSelectionData || InSelectionData->GetSourceMeshData() == MeshData,
		TEXT("A Builder result's active selection must reference that result's own mesh data."));
	SelectionData = InSelectionData;
	bLegacySelection = false;
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGUtilsDynMeshBuilderFactoryData::CreateOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = CreateOperationInternal();
	if (!Operation)
	{
		return nullptr;
	}

	Operation->BindContext(InContext);
	if (!Operation->Prepare())
	{
		return nullptr;
	}
	return Operation;
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGUtilsDynMeshBuilderFactoryData::CreateOperationInternal() const
{
	return nullptr;
}

namespace PCGUtilsDynMeshFactories
{
	const TSet<FPCGDataTypeBaseId>& GetBuilderFactoryTypes()
	{
		static const TSet<FPCGDataTypeBaseId> Types = {FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId()};
		return Types;
	}
}
