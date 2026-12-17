// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Selections/PCGDynMeshPolygroupSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Algo/Unique.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#if WITH_EDITOR
#include "Helpers/PCGDynamicTrackingHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshTopologyProcessBase"

namespace PCGUtilsDynMeshTopologyIterationInternal
{
	using namespace UE::Geometry;

	UE::Geometry::FDynamicMeshPolygroupAttribute* TopologyFindLayer(FDynamicMesh3& Mesh, FName Name)
	{
		if (Name.IsNone() || !Mesh.HasAttributes()) { return nullptr; }
		for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName() == Name) { return Mesh.Attributes()->GetPolygroupLayer(Index); }
		}
		return nullptr;
	}

	/** The layer called Name, added at the end (every face 0) if missing. bOutAdded says whether it was added. */
	UE::Geometry::FDynamicMeshPolygroupAttribute* TopologyFindOrAddLayer(FDynamicMesh3& Mesh, FName Name, bool& bOutAdded)
	{
		bOutAdded = false;
		if (FDynamicMeshPolygroupAttribute* Found = TopologyFindLayer(Mesh, Name)) { return Found; }
		if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
		const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
		Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
		FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
		Layer->SetName(Name);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
		bOutAdded = true;
		return Layer;
	}

	void TopologySetValues(FDynamicMesh3& Mesh, FName Name, TConstArrayView<int32> Triangles, int32 Value)
	{
		if (FDynamicMeshPolygroupAttribute* Layer = TopologyFindLayer(Mesh, Name))
		{
			for (const int32 TriangleID : Triangles) { if (Mesh.IsTriangle(TriangleID)) { Layer->SetValue(TriangleID, Value); } }
		}
	}

	FGeometrySelection TopologyFaceSelection(const FDynamicMesh3& Mesh, TConstArrayView<int32> Triangles)
	{
		FGeometrySelection Selection;
		Selection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
		for (const int32 TriangleID : Triangles)
		{
			if (Mesh.IsTriangle(TriangleID)) { Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
		}
		return Selection;
	}

	FPCGUtilsDynMeshTransformFrames TopologyTransformFrames(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshInlineTransform& A, const FPCGUtilsDynMeshInlineTransform& B)
	{
		FPCGUtilsDynMeshTransformFrames Frames;
		Frames.bHasBuilderFrame = Invocation.bHasBuilderFrame;
		Frames.BuilderFrame = Invocation.BuilderFrame;
		auto UsesWorld = [](const FPCGUtilsDynMeshInlineTransform& T)
		{
			return !T.IsIdentity() && (T.Pivot == EPCGUtilsDynMeshTransformPivot::WorldOrigin || T.Orientation == EPCGUtilsDynMeshTransformOrientation::World);
		};
		// Only resolved when used: it warns when the mesh has no target actor.
		if (UsesWorld(A) || UsesWorld(B))
		{
			Frames.ActorTransform = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, true);
		}
		return Frames;
	}
}

bool FPCGUtilsDynMeshTopologyOperation::Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshTopologyIterationInternal;
	UDynamicMesh* Target = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!Target) { return false; }
	const FPCGUtilsDynMeshTopologyIterationOptions& Iter = IterationOptions;
	if (!Iter.ConfigError.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(Iter.ConfigError, Invocation.Context);
		return false;
	}
	const FGeometrySelection* Selection = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
	FGeometrySelection Result;
	Result.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	bool bSuccess = true;
	TArray<FText> Warnings;
	const FPCGUtilsDynMeshTransformFrames Frames = TopologyTransformFrames(Invocation, Iter.PassTransform, Iter.InlineTransform);
	Target->EditMesh([&](FDynamicMesh3& Mesh)
	{
		TArray<int32> ResultTriangles;
		// Layers are added before the operation so new faces inherit 0 and the layers' order is the same in every mode.
		bool bPassLayerAdded = false, bRegionLayerAdded = false;
		if (Iter.bWritePassLayer)
		{
			FDynamicMeshPolygroupAttribute* Layer = TopologyFindOrAddLayer(Mesh, Iter.PassLayerName, bPassLayerAdded);
			// A reused name replaces the record, even when this execution produced nothing.
			for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
		}
		if (Iter.bStampRegions)
		{
			FDynamicMeshPolygroupAttribute* Layer = TopologyFindOrAddLayer(Mesh, Iter.RegionLayerName, bRegionLayerAdded);
			for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
		}

		// Geometry Script commonly interprets an empty selection as "all". Here it always means no work.
		if (!Selection || !Selection->Selection.IsEmpty())
		{
			const int32 NumPasses = Iter.NumPasses();
			const bool bFeedPrimary = Iter.FeedbackValues.Contains(1);
			const bool bFeedSecondary = Iter.FeedbackValues.Contains(2);
			TArray<int32> FedBack;
			FGeometrySelection PassSelection;
			for (int32 PassIndex = 0; PassIndex < NumPasses; ++PassIndex)
			{
				FPCGUtilsDynMeshTopologyPass Pass;
				Pass.Index = PassIndex;
				Pass.Count = NumPasses;
				Pass.AmountScale = Iter.PassAmountScales.IsValidIndex(PassIndex) ? Iter.PassAmountScales[PassIndex] : 1.0;
				const FGeometrySelection* PassInput = Selection;
				if (PassIndex > 0)
				{
					if (FedBack.IsEmpty())
					{
						Warnings.Add(FText::Format(LOCTEXT("PassNothingToDo", "{0}: pass {1} of {2} has no faces to work on (pass {3} left none); kept the mesh from pass {3}."),
							FText::FromString(Iter.NodeLabel), PassIndex + 1, NumPasses, PassIndex));
						break;
					}
					FString Reason;
					if (!CanRunPass(Mesh, FedBack, Pass, Reason))
					{
						Warnings.Add(FText::Format(LOCTEXT("PassStopped", "{0}: stopped before pass {1} of {2}: {3}. Kept the mesh from pass {4}."),
							FText::FromString(Iter.NodeLabel), PassIndex + 1, NumPasses, FText::FromString(Reason), PassIndex));
						break;
					}
					PassSelection = TopologyFaceSelection(Mesh, FedBack);
					PassInput = &PassSelection;
					if (Iter.bStampRegions)
					{
						// Each pass's own regions; earlier passes' secondary faces stay only when outputs cover all passes.
						if (FDynamicMeshPolygroupAttribute* Layer = TopologyFindLayer(Mesh, Iter.RegionLayerName))
						{
							for (const int32 TriangleID : Mesh.TriangleIndicesItr())
							{
								const int32 Value = Layer->GetValue(TriangleID);
								if (Value == 1 || (Value == 2 && !Iter.bRegionsCoverAllPasses)) { Layer->SetValue(TriangleID, 0); }
							}
						}
					}
				}
				FPCGUtilsDynMeshTopologyPassResult PassResult;
				if (!ApplyPass(Mesh, PassInput, Pass, PassResult))
				{
					if (PassIndex == 0) { bSuccess = false; return; }
					// The operation may have changed part of the mesh before failing; what it left is kept.
					Warnings.Add(FText::Format(LOCTEXT("PassFailed", "{0}: pass {1} of {2} failed; iterating stopped and the mesh is what that pass left."),
						FText::FromString(Iter.NodeLabel), PassIndex + 1, NumPasses));
					break;
				}
				ResultTriangles = MoveTemp(PassResult.ResultTriangles);
				if (Iter.bStampRegions)
				{
					TopologySetValues(Mesh, Iter.RegionLayerName, PassResult.SecondaryTriangles, 2);
					TopologySetValues(Mesh, Iter.RegionLayerName, PassResult.PrimaryTriangles, 1);
				}
				if (Iter.bWritePassLayer)
				{
					TopologySetValues(Mesh, Iter.PassLayerName, ResultTriangles, PassIndex + 1);
					TopologySetValues(Mesh, Iter.PassLayerName, PassResult.PrimaryTriangles, PassIndex + 1);
					TopologySetValues(Mesh, Iter.PassLayerName, PassResult.SecondaryTriangles, PassIndex + 1);
				}
				FedBack.Reset();
				if (bFeedPrimary) { FedBack.Append(PassResult.PrimaryTriangles); }
				if (bFeedSecondary) { FedBack.Append(PassResult.SecondaryTriangles); }
				FedBack.RemoveAll([&Mesh](int32 TriangleID) { return !Mesh.IsTriangle(TriangleID); });
				FedBack.Sort();
				FedBack.SetNum(Algo::Unique(FedBack));
				if (!Iter.PassTransform.IsIdentity() && !FedBack.IsEmpty())
				{
					FPCGUtilsDynMeshTransformTarget TransformTarget;
					TransformTarget.Triangles = FedBack;
					TSet<int32> Seen;
					for (const int32 TriangleID : FedBack)
					{
						const FIndex3i T = Mesh.GetTriangle(TriangleID);
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							bool bAlready = false;
							Seen.Add(T[Corner], &bAlready);
							if (!bAlready) { TransformTarget.Vertices.Add(T[Corner]); }
						}
					}
					TransformTarget.Vertices.Sort();
					const double Strength = Iter.PassTransformStrengths.IsValidIndex(PassIndex) ? Iter.PassTransformStrengths[PassIndex] : 1.0;
					FString Note;
					PCGUtilsDynMeshInlineTransforms::Apply(Mesh, TransformTarget, Iter.PassTransform, Frames, Strength, &Note);
					if (!Note.IsEmpty() && Warnings.IsEmpty())
					{
						Warnings.Add(FText::Format(LOCTEXT("PassTransformNote", "{0}: Pass Transform: {1}."), FText::FromString(Iter.NodeLabel), FText::FromString(Note)));
					}
				}
			}
		}
		for (int32 TriangleID : ResultTriangles)
		{
			if (Mesh.IsTriangle(TriangleID)) { Result.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
		}

		if (!Iter.InlineTransform.IsIdentity())
		{
			FPCGUtilsDynMeshTransformTarget TransformTarget;
			if (Iter.InlineTarget.Terms.IsEmpty())
			{
				TransformTarget = PCGUtilsDynMeshInlineTransforms::TargetFromSelection(Mesh, Result);
			}
			else
			{
				const EGeometryElementType Domain = Iter.InlineTarget.GetNaturalElementType();
				FGeometrySelection Targeted;
				Targeted.InitializeTypes(Domain, EGeometryTopologyType::Triangle);
				for (const int32 ElementID : Iter.InlineTarget.Evaluate(Mesh, TopologyFindLayer(Mesh, Iter.RegionLayerName), Domain))
				{
					if (Domain == EGeometryElementType::Face) { Targeted.Selection.Add(FGeoSelectionID::MeshTriangle(ElementID).Encoded()); }
					else if (Domain == EGeometryElementType::Edge) { Targeted.Selection.Add(FGeoSelectionID::MeshEdge(Mesh.GetTriEdgeIDFromEdgeID(ElementID)).Encoded()); }
					else { Targeted.Selection.Add(FGeoSelectionID::MeshVertex(ElementID).Encoded()); }
				}
				TransformTarget = PCGUtilsDynMeshInlineTransforms::TargetFromSelection(Mesh, Targeted);
			}
			FString Note;
			PCGUtilsDynMeshInlineTransforms::Apply(Mesh, TransformTarget, Iter.InlineTransform, Frames, 1.0, &Note);
			if (!Note.IsEmpty())
			{
				Warnings.Add(FText::Format(LOCTEXT("InlineTransformNote", "{0}: Inline Transform: {1}."), FText::FromString(Iter.NodeLabel), FText::FromString(Note)));
			}
		}
		if (Iter.bStampRegions && !Iter.bKeepRegionLayer && bRegionLayerAdded)
		{
			// Written only for Inline Transform Target: not left on the result. It was added last, so it is the last layer.
			const int32 Num = Mesh.Attributes()->NumPolygroupLayers();
			if (Num > 0 && Mesh.Attributes()->GetPolygroupLayer(Num - 1)->GetName() == Iter.RegionLayerName)
			{
				Mesh.Attributes()->SetNumPolygroupLayers(Num - 1);
			}
		}

		if (ResultOptions.bAssignPolygroup)
		{
			const bool bMerge = ResultOptions.bMergeIntoOneDefaultGroup;
			if (bMerge && !Mesh.HasTriangleGroups()) { Mesh.EnableTriangleGroups(0); }
			const int32 GroupID = (!bMerge || Result.Selection.IsEmpty()) ? INDEX_NONE : Mesh.AllocateTriangleGroup();
			if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
			FDynamicMeshPolygroupAttribute* Layer = nullptr;
			for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				auto* Candidate = Mesh.Attributes()->GetPolygroupLayer(Index);
				if (Candidate->GetName() == ResultOptions.PolygroupName) { Layer = Candidate; break; }
			}
			if (!Layer)
			{
				const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
				Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
				Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
				Layer->SetName(ResultOptions.PolygroupName);
			}
			// A reused name replaces the region, even when this execution produced nothing.
			for (int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
			for (uint64 EncodedID : Result.Selection)
			{
				const int32 TriangleID = FGeoSelectionID(EncodedID).GeometryID;
				if (bMerge) { Mesh.SetTriangleGroup(TriangleID, GroupID); }
				Layer->SetValue(TriangleID, 1);
			}
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	for (const FText& Warning : Warnings) { PCGLog::LogWarningOnGraph(Warning, Invocation.Context); }
	if (!bSuccess)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("TopologyFailed", "DynMesh topology operation failed; this input was skipped."), Invocation.Context);
		return false;
	}
	auto* ResultData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Invocation.Context);
	ResultData->Initialize(Invocation.MeshData, MoveTemp(Result));
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Replace;
	OutOutcome.NewSelectionData = ResultData;
	return true;
}

UPCGUtilsDynMeshTopologyProcessBaseSettings::UPCGUtilsDynMeshTopologyProcessBaseSettings()
{
	bRequireSelection = true;
	// A visible flat line at 1 (the weight every pass has with no curve), so the curve editor opens on something.
	IterationCurve.LocalCurve.GetRichCurve()->AddKey(0.f, 1.f);
	IterationCurve.LocalCurve.GetRichCurve()->AddKey(1.f, 1.f);
}

FName UPCGUtilsDynMeshTopologyProcessBaseSettings::GetResultPolygroupName() const
{
	if (!ResultPolygroupName.IsNone()) { return ResultPolygroupName; }
	// Property overrides duplicate settings into the transient package. Always derive identity from the authoring node.
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Result.") + Source->GetPathName()));
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGUtilsDynMeshTopologyProcessBaseSettings::CreateProcessOperation(FPCGContext* Context) const
{
	TSharedPtr<FPCGUtilsDynMeshTopologyOperation> Operation = CreateTopologyOperation(Context);
	if (Operation)
	{
		Operation->ResultOptions.bAssignPolygroup = ShouldWriteResultLayer();
		Operation->ResultOptions.bMergeIntoOneDefaultGroup = Operation->ResultOptions.bAssignPolygroup && bMergeResultIntoOneDefaultGroup;
		Operation->ResultOptions.PolygroupName = GetResultPolygroupName();

		FPCGUtilsDynMeshTopologyIterationOptions& Iter = Operation->IterationOptions;
#if WITH_EDITOR
		Iter.NodeLabel = GetDefaultNodeTitle().ToString();
#else
		Iter.NodeLabel = GetClass()->GetName();
#endif
		TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
		GetSelectorOutputs(Declared);
		if (CanIterate())
		{
			// The weights are captured here, while the node runs on the game thread: the operation (and a deferred Builder that
			// runs it later) holds the values, never the curve asset.
			TArray<double> Weights;
			FText WeightsError;
			if (!ComputePassWeights(Weights, WeightsError))
			{
				Iter.ConfigError = WeightsError;
				Weights.Init(1.0, GetEffectiveIterations());
			}
#if WITH_EDITOR
			// An overridden asset is not known statically (GetStaticTrackedKeys): track the one this execution read.
			const FName CurveChain[] = { GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshTopologyProcessBaseSettings, IterationCurve), FPCGUtilsFloatCurveInput::GetCurveAssetMemberName() };
			if (Context && UsesIterationCurve() && !IterationCurve.bUseLocalCurve && !IterationCurve.CurveAsset.IsNull() && Context->IsValueOverriden(CurveChain))
			{
				FPCGDynamicTrackingHelper::AddSingleDynamicTrackingKey(Context, FPCGSelectionKey::CreateFromPath(IterationCurve.CurveAsset.ToSoftObjectPath()), /*bIsCulled=*/false);
			}
#endif
			double Sum = 0.0;
			for (const double Weight : Weights) { Sum += Weight; }
			Iter.PassTransformStrengths = Weights;
			Iter.PassAmountScales = Weights;
			if (IterationAmount == EPCGUtilsDynMeshIterationAmount::Total)
			{
				if (!FMath::IsFinite(Sum) || FMath::Abs(Sum) < UE_DOUBLE_KINDA_SMALL_NUMBER)
				{
					Iter.ConfigError = FText::Format(LOCTEXT("TotalWeightsSumToZero",
						"Amount Is Total: the weights of the {0} passes sum to {1}, so the amount cannot be shared between them. Expected a non-zero sum: change Variation, Multiplier or Curve, or use Amount Is Per Iteration."),
						Weights.Num(), FText::AsNumber(Sum));
				}
				else
				{
					for (double& Scale : Iter.PassAmountScales) { Scale /= Sum; }
				}
			}
			Iter.PassTransform = PassTransform;
			Iter.bRegionsCoverAllPasses = bSelectionOutputsCoverAllPasses;
			Iter.bWritePassLayer = bWritePassLayer;
			Iter.PassLayerName = GetPassLayerName();
			const FName FeedbackId = GetIterationFeedbackOutput();
			for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared)
			{
				if (Output.Id != FeedbackId) { continue; }
				for (const FPCGUtilsDynMeshLayerRuleTerm& Term : Output.Rule.Terms)
				{
					if (Term.Kind == EPCGUtilsDynMeshLayerRuleTermKind::Faces) { Iter.FeedbackValues.Append(Term.Values); }
				}
			}
		}
		Iter.bKeepRegionLayer = HasEnabledSelectorOutputs();
		Iter.RegionLayerName = GetRegionLayerName();
		if (SupportsInlineTransform() && !InlineTransform.IsIdentity())
		{
			Iter.InlineTransform = InlineTransform;
			if (!InlineTransformTarget.IsNone() && InlineTransformTarget != PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin)
			{
				const FPCGUtilsDynMeshSelectorOutputDeclaration* Found = Declared.FindByPredicate([this](const FPCGUtilsDynMeshSelectorOutputDeclaration& Output)
				{
					return Output.bAvailable && (Output.PinLabel == InlineTransformTarget || Output.Id == InlineTransformTarget);
				});
				if (Found)
				{
					Iter.InlineTarget = Found->Rule;
				}
				else if (Iter.ConfigError.IsEmpty())
				{
					Iter.ConfigError = FText::Format(LOCTEXT("InlineTargetUnknown",
						"Inline Transform Target is '{0}', which is not an output of this node in its current settings. Expected one of: {1}."),
						FText::FromName(InlineTransformTarget), FText::FromString(FString::Join(GetInlineTransformTargetOptions(), TEXT(", "))));
				}
			}
		}
		Iter.bStampRegions = Iter.bKeepRegionLayer || !Iter.InlineTarget.Terms.IsEmpty();
	}
	return Operation;
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::AddSelectorOutput(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs, const TCHAR* Id,
	const TCHAR* Label, FText Tooltip, const FPCGUtilsDynMeshSelectorOutputSettings& Settings, FPCGUtilsDynMeshLayerRule Rule, bool bAvailable)
{
	FPCGUtilsDynMeshSelectorOutputDeclaration& Output = OutOutputs.AddDefaulted_GetRef();
	Output.Id = Id;
	Output.PinLabel = Label;
	Output.Tooltip = MoveTemp(Tooltip);
	Output.Settings = &Settings;
	Output.Rule = MoveTemp(Rule);
	Output.bAvailable = bAvailable;
}

TArray<double> UPCGUtilsDynMeshTopologyProcessBaseSettings::ComputePassWeights() const
{
	TArray<double> Weights;
	FText Error;
	if (!ComputePassWeights(Weights, Error)) { Weights.Reset(); }
	return Weights;
}

bool UPCGUtilsDynMeshTopologyProcessBaseSettings::ComputePassWeights(TArray<double>& Weights, FText& OutError, bool bAllowLoad) const
{
	const int32 Count = GetEffectiveIterations();
	Weights.Reset();
	// One snapshot of the curve for every pass, so they all read the same curve.
	FRichCurve Curve;
	if (IterationVariation == EPCGUtilsDynMeshIterationVariation::Curve &&
		!IterationCurve.Resolve(Curve, OutError, LOCTEXT("VariationCurveLabel", "Iterations Curve"), bAllowLoad))
	{
		return false;
	}
	Weights.SetNum(Count);
	double Running = 1.0;
	for (int32 PassIndex = 0; PassIndex < Count; ++PassIndex)
	{
		switch (IterationVariation)
		{
		case EPCGUtilsDynMeshIterationVariation::Multiplier:
			Weights[PassIndex] = Running;
			Running *= IterationMultiplier;
			break;
		case EPCGUtilsDynMeshIterationVariation::Curve:
		{
			const double Time = Count > 1 ? double(PassIndex) / double(Count - 1) : 0.0;
			// An empty curve is the flat line at 1 the tooltip promises.
			Weights[PassIndex] = Curve.Eval(static_cast<float>(Time), 1.0f);
			break;
		}
		case EPCGUtilsDynMeshIterationVariation::Constant:
		default:
			Weights[PassIndex] = 1.0;
			break;
		}
	}
	return true;
}

#if WITH_EDITOR
void UPCGUtilsDynMeshTopologyProcessBaseSettings::GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings,
	TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const
{
	Super::GetStaticTrackedKeys(OutKeysToSettings, OutVisitedGraphs);
	if (!UsesIterationCurve()) { return; }
	const FName CurveChain[] = { GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshTopologyProcessBaseSettings, IterationCurve), FPCGUtilsFloatCurveInput::GetCurveAssetMemberName() };
	if (!IterationCurve.bUseLocalCurve && IsPropertyOverriddenByPin(CurveChain)) { return; }
	const FSoftObjectPath Path = IterationCurve.GetReferencedAssetPath();
	if (!Path.IsNull())
	{
		OutKeysToSettings.FindOrAdd(FPCGSelectionKey::CreateFromPath(Path)).Emplace(this, /*bCulling=*/false);
	}
}
#endif

FName UPCGUtilsDynMeshTopologyProcessBaseSettings::GetRegionLayerName() const
{
	if (!RegionLayerName.IsNone()) { return RegionLayerName; }
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Regions.") + Source->GetPathName()));
}

FName UPCGUtilsDynMeshTopologyProcessBaseSettings::GetPassLayerName() const
{
	if (!PassLayerName.IsNone()) { return PassLayerName; }
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Pass.") + Source->GetPathName()));
}

bool UPCGUtilsDynMeshTopologyProcessBaseSettings::NeedsRegionLayer() const
{
	const bool bInlineTargetsOutput = SupportsInlineTransform() && !InlineTransform.IsIdentity() && !InlineTransformTarget.IsNone() &&
		InlineTransformTarget != PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin;
	return HasEnabledSelectorOutputs() || bInlineTargetsOutput;
}

bool UPCGUtilsDynMeshTopologyProcessBaseSettings::ShowRegionLayerName() const
{
	return HasEnabledSelectorOutputs();
}

TArray<FString> UPCGUtilsDynMeshTopologyProcessBaseSettings::GetInlineTransformTargetOptions() const
{
	TArray<FString> Options = { PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin.ToString() };
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared)
	{
		if (Output.bAvailable) { Options.Add(Output.PinLabel.ToString()); }
	}
	return Options;
}

bool UPCGUtilsDynMeshTopologyProcessBaseSettings::ShouldWriteResultLayer() const
{
	if (bAssignResultPolygroup) { return true; }
	if (!bOutputResultSelector) { return false; }
	return !ResultPolygroupName.IsNone() || IsOutputPinWired(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::ApplySelectorOutputLegacyLoadDefaults()
{
	Super::ApplySelectorOutputLegacyLoadDefaults();
	// Off before 2026-12-09. A node that saved it on reads it back on right after this.
	bOutputResultSelector = false;
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::ApplySelectorOutputOnByDefaultLoadDefaults()
{
	Super::ApplySelectorOutputOnByDefaultLoadDefaults();
	// On for every topology node then. Nodes whose default is still on (Extrude, Inset, Bevel...) are unaffected; Subdivide,
	// now off by default, keeps the pin it was saved with.
	bOutputResultSelector = true;
}

uint32 UPCGUtilsDynMeshTopologyProcessBaseSettings::GetOutputWiringCrc() const
{
	// Only when wiring decides the work: Result on, no explicit name, Assign Result PolyGroup off.
	if (!bOutputResultSelector || bAssignResultPolygroup || !ResultPolygroupName.IsNone()) { return Super::GetOutputWiringCrc(); }
	return IsOutputPinWired(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin) ? 0x52455331u : 0x52455330u;
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::ApplyResultGroupLegacyLoadDefaults()
{
	// Only a node that wrote result groups changes behaviour; on the rest the flag would do nothing.
	if (bAssignResultPolygroup || bOutputResultSelector)
	{
		bMergeResultIntoOneDefaultGroup = true;
	}
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::ResultKeepsDefaultGroups)
	{
		ApplyResultGroupLegacyLoadDefaults();
	}
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	Super::AddProcessOperationToCrc(Ar);
	if (ShouldWriteResultLayer())
	{
		FName Name = GetResultPolygroupName();
		Ar << Name;
	}
	// Iterations and inline transforms (2026-12-08). The reflected settings are already serialized; added here only what
	// reflection misses, and only when it is in use, so existing nodes keep their cache keys.
	if (CanIterate() && (GetEffectiveIterations() > 1 || IterationVariation == EPCGUtilsDynMeshIterationVariation::Curve))
	{
		// The weights the curve gives, not the curve object: a curve asset is hashed by the values read from it now, so an
		// asset edited (or a transient one remade) under the same path gives a new key. Called right after
		// CreateProcessOperation, on the game thread, so the asset is already resolved; never load from elsewhere.
		TArray<double> Weights;
		FText Error;
		if (ComputePassWeights(Weights, Error, /*bAllowLoad=*/IsInGameThread()))
		{
			Ar << Weights;
		}
		else
		{
			FString ErrorText = Error.ToString();
			Ar << ErrorText;
		}
	}
	if (CanIterate() && bWritePassLayer)
	{
		FName Name = GetPassLayerName();
		Ar << Name;
	}
	if (NeedsRegionLayer())
	{
		FName Name = GetRegionLayerName();
		Ar << Name;
	}
}

#if WITH_EDITOR
void UPCGUtilsDynMeshTopologyProcessBaseSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
	TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		// The pin carries a Selector; saying so twice on a pin whose type already reads Selector was noise.
		InOutNode->RenameOutputPin(TEXT("Result Selector"),
			PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	}
}
#endif

TArray<FPCGPinProperties> UPCGUtilsDynMeshTopologyProcessBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	if (bOutputResultSelector)
	{
		// A child of the Selector type: plugs into every Selector pin as before, but is coloured as a bound
		// selection (it comes with the meshes it describes) rather than a pure rule.
		Pins.Emplace(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin,
			FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), false, false);
	}
	AppendSelectedOutputPin(Pins); // Selected stays last: Out, named outputs, Result, Selected
	return Pins;
}

FPCGDataTypeIdentifier UPCGUtilsDynMeshTopologyProcessBaseSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (InPin && InPin->IsOutputPin() && InPin->Properties.Label == PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin)
	{
		// Keep the Selector type even when @Data settings disable Builders and the process base falls back
		// to the engine's dynamic-pin inference from the primary mesh input.
		return InPin->Properties.AllowedTypes;
	}
	return Super::GetCurrentPinTypesID(InPin);
}

void UPCGUtilsDynMeshTopologyProcessBaseSettings::EmitAdditionalOutputs(FPCGContext* Context) const
{
	// Nothing when the layer was not written (Result unwired): the Selector would select nothing.
	if (!bOutputResultSelector || !ShouldWriteResultLayer() || Context->OutputData.GetInputsByPin(GetMainOutputPinLabel()).IsEmpty()) { return; }
	auto* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshResultSelectionFactoryData>(Context);
	Selector->GroupLayerName = GetResultPolygroupName();
	Selector->GroupIDs = { 1 };
	Selector->bAllowMissingNamedLayer = true;
	// Display only: lets inspecting the Result pin show the region on what this node emitted. Never selects.
	for (const FPCGTaggedData& MainOutput : Context->OutputData.GetInputsByPin(GetMainOutputPinLabel()))
	{
		if (MainOutput.Data) { Selector->BoundTargets.Add(MainOutput.Data); }
	}
	// One descriptor serves every result mesh and every seed. It owns no mesh and contains no allocated group ID.
	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = Selector;
	Output.Pin = PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin;
}

FPCGElementPtr UPCGUtilsDynMeshTopologyProcessBaseSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsDynMeshProcessBaseElement>();
}

#undef LOCTEXT_NAMESPACE
