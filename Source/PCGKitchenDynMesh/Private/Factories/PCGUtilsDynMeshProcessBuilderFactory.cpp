// Copyright Max Harris

#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshProcessBuilderFactory"

namespace
{
	/**
	 * Evaluation order, mirroring immediate mode exactly:
	 *   build child -> resolve incoming selection -> evaluate Selector and inline Selectors -> convert/intersect domains ->
	 *   run the reusable operation -> return a Builder result.
	 */
	class FPCGUtilsDynMeshProcessBuilderDecoratorOperation final : public FPCGUtilsDynMeshBuilderOperation
	{
	public:
		explicit FPCGUtilsDynMeshProcessBuilderDecoratorOperation(
			const UPCGUtilsDynMeshProcessBuilderFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Prepare() override
		{
			if (!Factory || !Factory->ChildBuilder || !Factory->Operation)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("IncompleteDecorator", "A deferred DynMesh process Builder is missing its child Builder or its process operation."),
					Context);
				return false;
			}

			// Created once per materializer rather than once per seed, so a child leaf keeps its own per-node
			// caches (eg the primitive's reference mesh) across every seed it is evaluated for.
			ChildOperation = Factory->ChildBuilder->CreateOperation(Context);
			if (Factory->ReferenceBuilder)
			{
				ReferenceOperation = Factory->ReferenceBuilder->CreateOperation(Context);
				if (!ReferenceOperation.IsValid())
				{
					return false;
				}
			}
			return ChildOperation.IsValid();
		}

		virtual bool Build(
			const FPCGUtilsDynMeshBuildContext& BuildContext, FPCGUtilsDynMeshBuildResult& OutResult) const override
		{
			FPCGContext* EvaluationContext = BuildContext.Context ? BuildContext.Context : Context;

			FPCGUtilsDynMeshBuildResult ChildResult;
			if (!ChildOperation->Build(BuildContext, ChildResult) || !ChildResult.IsValid())
			{
				return false;
			}

			const FPCGUtilsDynMeshResolvedInput Resolved = FPCGUtilsDynMeshProcessFunctions::ResolveInput(
				ChildResult.GetProcessInputData(), Factory->Selector, Factory->Policy, EvaluationContext, Factory->InlineSelectors);
			if (!Resolved.IsValid())
			{
				// The shared resolver already reported why this input was skipped, including warning-only requirements.
				return false;
			}

			// The child's mesh is private to this subtree, so mutating it in place is safe and is exactly the
			// point of the Builder architecture: no deep copy between decorators.
			FPCGUtilsDynMeshProcessInvocation Invocation;
			Invocation.Context = EvaluationContext;
			Invocation.MeshData = const_cast<UPCGDynamicMeshData*>(Resolved.MeshData);
			Invocation.SelectionData = Resolved.SelectionData;
			// Deferred: the subtree's own result is the source. These deliberately alias - see the caution on
			// FPCGUtilsDynMeshProcessInvocation::SourceMeshData.
			Invocation.SourceMeshData = Resolved.MeshData;
			Invocation.bHasBuilderFrame = ChildResult.bHasBuilderFrame;
			Invocation.BuilderFrame = ChildResult.BuilderFrame;
			Invocation.bDeferred = true;
			Invocation.BuildContext = &BuildContext;
			Invocation.ChildBuilderOperation = ChildOperation.Get();

			// The reference is realised for the same seed, after the child, and only read.
			FPCGUtilsDynMeshBuildResult ReferenceResult;
			if (ReferenceOperation.IsValid())
			{
				if (!ReferenceOperation->Build(BuildContext, ReferenceResult) || !ReferenceResult.IsValid())
				{
					PCGLog::LogErrorOnGraph(FText::Format(
						LOCTEXT("ReferenceBuildFailed", "{0}: its reference Builder could not be realised for this seed; the seed was skipped."),
						FText::FromName(Factory->ProcessLabel)), EvaluationContext);
					return false;
				}
				Invocation.ReferenceMeshData = ReferenceResult.MeshData;
				Invocation.bHasReferenceBuilderFrame = ReferenceResult.bHasBuilderFrame;
				Invocation.ReferenceBuilderFrame = ReferenceResult.BuilderFrame;
			}

			FPCGUtilsDynMeshProcessOutcome Outcome;
			if (!Factory->Operation->ExecuteOnIslands(Invocation, Outcome))
			{
				return false;
			}

			OutResult.SetMeshData(Invocation.MeshData);

			// The frame travels with the subtree, moved by whatever rigid motion the operation reported, so a
			// builder-local transform further up the chain still acts about where the content actually is.
			if (ChildResult.bHasBuilderFrame)
			{
				OutResult.SetBuilderFrame(ChildResult.BuilderFrame);
				OutResult.MoveBuilderFrame(Outcome.GeometryTransform);
			}

			// The next node of the chain receives exactly what it would receive from this node on a realised mesh:
			// the bare mesh, or the node's emitted selection when Output Selection Data is on. Handing on the result
			// faces regardless made the next node's Selector intersect them, so Delete Selection [By Normal] after
			// Bevel Edges deleted only the matching bevel faces instead of every matching face.
			switch (Factory->SelectionHandoff)
			{
			case EPCGUtilsDynMeshBuilderSelectionHandoff::OutputSelectionData:
			{
				const UDynamicMesh* ProcessedObject = Invocation.MeshData->GetDynamicMesh();
				const UE::Geometry::FDynamicMesh3* ProcessedMesh = ProcessedObject ? ProcessedObject->GetMeshPtr() : nullptr;
				UE::Geometry::FGeometrySelection Emitted;
				if (!ProcessedMesh || !FPCGUtilsDynMeshProcessFunctions::BuildOutputSelection(
					*ProcessedMesh, Factory->Policy, Outcome, Resolved.SelectionData, Emitted))
				{
					PCGLog::LogErrorOnGraph(FText::Format(
						LOCTEXT("OutputSelectionFailed", "{0}: could not build the selection it hands on (Output Selection Data); the seed was skipped."),
						FText::FromName(Factory->ProcessLabel)), EvaluationContext);
					return false;
				}
				UPCGDynamicMeshSelectionData* EmittedData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(EvaluationContext);
				EmittedData->Initialize(Invocation.MeshData, MoveTemp(Emitted));
				OutResult.SetSelectionData(EmittedData);
				break;
			}
			case EPCGUtilsDynMeshBuilderSelectionHandoff::Legacy:
				switch (Outcome.SelectionOutcome)
				{
				case EPCGUtilsDynMeshProcessSelectionOutcome::Preserve:
					OutResult.SetSelectionData(Resolved.SelectionData);
					break;
				case EPCGUtilsDynMeshProcessSelectionOutcome::Replace:
					OutResult.SetSelectionData(Outcome.NewSelectionData);
					break;
				case EPCGUtilsDynMeshProcessSelectionOutcome::Clear:
				default:
					OutResult.ClearSelection();
					break;
				}
				// Marked, so a node that refuses a selection (Boolean) keeps ignoring this one as it always did: the
				// realised graph this legacy chain stands for hands on the bare mesh.
				OutResult.bLegacySelection = OutResult.HasSelection();
				break;
			case EPCGUtilsDynMeshBuilderSelectionHandoff::None:
			default:
				OutResult.ClearSelection();
				break;
			}
			return true;
		}

	private:
		TObjectPtr<const UPCGUtilsDynMeshProcessBuilderFactoryData> Factory;
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> ChildOperation;
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> ReferenceOperation;
	};
}

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGUtilsDynMeshProcessBuilderFactoryData::CreateOperationInternal() const
{
	return MakeShared<FPCGUtilsDynMeshProcessBuilderDecoratorOperation>(this);
}

void UPCGUtilsDynMeshProcessBuilderFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	// The base folds in DataDependencies, which the authoring element populates with the child Builder and the
	// Selector - so the whole deferred chain's identity comes from the existing factory dependency
	// infrastructure rather than a disconnected cache-key system invented here.
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}

	uint32 ConfigCrc = OperationConfigCrc;
	Ar << ConfigCrc;

	if (ReferenceBuilder)
	{
		// DataDependencies is an unordered set, so fold the reference's role in too: child A with reference B must not
		// alias child B with reference A. Nothing is added without a reference, so existing identities do not change.
		uint32 ReferenceCrc = ReferenceBuilder->GetOrComputeCrc(true).GetValue();
		uint8 ReferenceRole = 1;
		Ar << ReferenceRole << ReferenceCrc;
	}

	if (!InlineSelectors.IsEmpty())
	{
		// Also in DataDependencies, but that set cannot tell an inline Selector from the pin Selector. Nothing is added
		// without inline Selectors, so existing identities do not change.
		uint8 InlineRole = 2;
		int32 InlineCount = InlineSelectors.Num();
		Ar << InlineRole << InlineCount;
		for (const TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>& InlineSelector : InlineSelectors)
		{
			uint32 InlineCrc = InlineSelector ? InlineSelector->GetOrComputeCrc(true).GetValue() : 0;
			Ar << InlineCrc;
		}
	}

	uint8 PolicyRequiresSelection = Policy.bRequiresSelection ? 1 : 0;
	uint8 PolicyRequiresDomain = Policy.bRequiresSpecificDomain ? 1 : 0;
	uint8 PolicyRequiredDomain = static_cast<uint8>(Policy.RequiredDomain);
	uint8 PolicyPartialInclusion = Policy.bAllowPartialDomainInclusion ? 1 : 0;
	uint8 PolicySelectorDomain = static_cast<uint8>(Policy.SelectorEvaluationDomain);
	Ar << PolicyRequiresSelection << PolicyRequiresDomain << PolicyRequiredDomain
		<< PolicyPartialInclusion << PolicySelectorDomain;

	// What reaches the next node changes its result, so it is part of this decorator's identity.
	uint8 Handoff = static_cast<uint8>(SelectionHandoff);
	Ar << Handoff;
}

#undef LOCTEXT_NAMESPACE
