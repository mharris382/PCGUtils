// Copyright Max Harris

#include "Factories/PCGUtilsDynMeshOperandProcessBuilderFactory.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshOperandProcessBuilder"

namespace
{
	class FOperandProcessBuilderOperation final : public FPCGUtilsDynMeshBuilderOperation
	{
	public:
		explicit FOperandProcessBuilderOperation(const UPCGUtilsDynMeshOperandProcessBuilderFactoryData* InSource)
			: Source(InSource) {}

		virtual bool Prepare() override
		{
			if (!Source->PrimaryBuilder || !Source->OperandBuilder || !Source->Operation)
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("IncompleteExpression",
					"A deferred DynMesh operand process is missing a child Builder or its operation."), Context);
				return false;
			}
			Primary = CreateChildOperation(*Source->PrimaryBuilder);
			Operand = CreateChildOperation(*Source->OperandBuilder);
			return Primary.IsValid() && Operand.IsValid();
		}

		virtual bool Build(const FPCGUtilsDynMeshBuildContext& BuildContext,
			FPCGUtilsDynMeshBuildResult& OutResult) const override
		{
			FPCGUtilsDynMeshBuildResult A, B;
			if (!Primary->Build(BuildContext, A) || !A.IsValid())
			{
				return false;
			}

			// The primary, as it is, is the frame the operand is fitted to.
			const FTransform Frame = BuildContext.GetFittingTransform();
			// Every operand of a sequence fits the same primary, not what the earlier operands made of it.
			FBox FrameBounds = Source->bContinuesFold ? A.OperandFrameBounds : FBox(ForceInit);
			if (!FrameBounds.IsValid)
			{
				const UE::Geometry::FDynamicMesh3& PrimaryMesh = A.MeshData->GetDynamicMesh()->GetMeshRef();
				for (const int32 VertexID : PrimaryMesh.VertexIndicesItr())
				{
					FrameBounds += Frame.InverseTransformPosition(FVector(PrimaryMesh.GetVertex(VertexID)));
				}
			}
			FPCGUtilsDynMeshBuildContext OperandContext = BuildContext;
			OperandContext.bHasFittingTarget = true;
			OperandContext.FittingTransform = Frame;
			// An empty primary has no box; the operand then fits what the primary itself was given.
			OperandContext.FittingBounds = FrameBounds.IsValid ? FrameBounds : BuildContext.GetFittingBounds();
			// With no seed the operand is a finished mesh that is placed. On a seed it is evaluated the way this one is:
			// placed, or (Rerun Builder Chain) rebuilt with its first shape fitted to the primary.
			const FPCGUtilsDynMeshBuilderOperation* OperandOperation = BuildContext.IsAuthored() ? GetPlacedOperand() : Operand.Get();
			if (!OperandOperation || !OperandOperation->Build(OperandContext, B) || !B.IsValid())
			{
				// A failed evaluation is not a missing input. Do not hide malformed Builder expressions.
				return false;
			}
			FPCGContext* EvaluationContext = BuildContext.Context ? BuildContext.Context : Context;
			// Realised, these nodes refuse DynMesh Selection data on either input; a child Builder with an active
			// selection (Realize Selection, Output Selection Data) is the same input, so it is refused with the same
			// error. A selection handed on only by a legacy node (Pass Selection On In Builders) stands for the bare
			// mesh in the realised graph and is ignored, as it always was.
			if ((A.HasSelection() && !A.bLegacySelection) || (B.HasSelection() && !B.bLegacySelection))
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("SelectionInput",
					"DynMesh operand processes require only DynMeshes on both inputs or only Builders on both inputs. Selections and mixed types are not supported."),
					EvaluationContext);
				return false;
			}
			const FPCGUtilsDynMeshProcessSelectionPolicy WholeMeshPolicy;
			const FPCGUtilsDynMeshResolvedInput ResolvedA = FPCGUtilsDynMeshProcessFunctions::ResolveInput(
				A.MeshData, nullptr, WholeMeshPolicy, EvaluationContext);
			const FPCGUtilsDynMeshResolvedInput ResolvedB = FPCGUtilsDynMeshProcessFunctions::ResolveInput(
				B.MeshData, nullptr, WholeMeshPolicy, EvaluationContext);
			if (!ResolvedA.IsValid() || !ResolvedB.IsValid())
			{
				return false;
			}

			FPCGUtilsDynMeshProcessInvocation Invocation;
			Invocation.Context = EvaluationContext;
			Invocation.MeshData = A.MeshData;
			Invocation.SourceMeshData = A.MeshData;
			Invocation.OperandMeshData = ResolvedB.MeshData;
			Invocation.bHasBuilderFrame = A.bHasBuilderFrame;
			Invocation.BuilderFrame = A.BuilderFrame;
			Invocation.bDeferred = true;
			Invocation.bContinuesFold = Source->bContinuesFold;
			FPCGUtilsDynMeshProcessOutcome Outcome;
			if (!Source->Operation->Execute(Invocation, Outcome))
			{
				return false;
			}
			OutResult = A;
			OutResult.SetMeshData(Invocation.MeshData);
			OutResult.ClearSelection();
			OutResult.OperandFrameBounds = FrameBounds;
			OutResult.MoveBuilderFrame(Outcome.GeometryTransform);
			return true;
		}

	private:
		/** The operand as a finished mesh placed by its own fitting. Made the first time it is needed. */
		const FPCGUtilsDynMeshBuilderOperation* GetPlacedOperand() const
		{
			if (PlacesChildren())
			{
				return Operand.Get();
			}
			if (!bTriedToPlaceOperand)
			{
				bTriedToPlaceOperand = true;
				PlacedOperand = Source->OperandBuilder->CreatePlacementOperation(Context);
			}
			return PlacedOperand.Get();
		}

		TObjectPtr<const UPCGUtilsDynMeshOperandProcessBuilderFactoryData> Source;
		TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Primary, Operand;
		mutable TSharedPtr<FPCGUtilsDynMeshBuilderOperation> PlacedOperand;
		mutable bool bTriedToPlaceOperand = false;
	};
}

#undef LOCTEXT_NAMESPACE

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGUtilsDynMeshOperandProcessBuilderFactoryData::CreateOperationInternal() const
{
	return MakeShared<FOperandProcessBuilderOperation>(this);
}

void UPCGUtilsDynMeshOperandProcessBuilderFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		// Dependencies are an unordered set. Include the ordered roles so A-B and B-A cannot alias.
		uint32 PrimaryCrc = PrimaryBuilder ? PrimaryBuilder->GetOrComputeCrc(true).GetValue() : 0;
		uint32 OperandCrc = OperandBuilder ? OperandBuilder->GetOrComputeCrc(true).GetValue() : 0;
		uint32 ConfigCrc = OperationConfigCrc;
		Ar << PrimaryCrc << OperandCrc << ConfigCrc;
		if (bContinuesFold)
		{
			// Only added when set, so existing identities do not change.
			uint8 Continues = 1;
			Ar << Continues;
		}

	}
}
