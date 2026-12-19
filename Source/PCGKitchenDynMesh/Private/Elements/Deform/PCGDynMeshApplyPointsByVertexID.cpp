// Copyright Max Harris

#include "Elements/Deform/PCGDynMeshApplyPointsByVertexID.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsDynMeshAttributeHelpers.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "GameFramework/Actor.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshApplyPointsByVertexID"

using namespace UE::Geometry;

// ─────────────────────────────────────────────────────────────────────────────
// Settings
// ─────────────────────────────────────────────────────────────────────────────

UPCGDynMeshApplyPointsByVertexIDSettings::UPCGDynMeshApplyPointsByVertexIDSettings()
{
	// Its old space switch was off by default: new nodes keep that.
	bConvertWorldToLocal = false;
}

void UPCGDynMeshApplyPointsByVertexIDSettings::PostLoad()
{
	Super::PostLoad();
	// The base gives every Builder-capable node saved before BuilderSelectionParity the legacy hand-off, so an old Builder
	// chain keeps its look. This node only became Builder-capable later, so no saved chain depends on it.
	if (!HasAnyFlags(RF_ClassDefaultObject) &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BuilderSelectionParity)
	{
		bLegacyBuilderSelectionHandoff = false;
	}
	MigrateLegacySpaceSwitch(bConvertToLocalSpace, /*bOldDefault=*/false);
}

TArray<FPCGPinProperties> UPCGDynMeshApplyPointsByVertexIDSettings::InputPinProperties() const
{
	// Mutated data (In), then the required dependency (Points), then the optional Selector. Pins are matched by label,
	// so moving Points ahead of Selector keeps every saved wire.
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	FPCGPinProperties PointsPin(PCGDynMeshApplyPointsByVertexIDConstants::PointsInputPin, EPCGDataType::Point, true, true);
	PointsPin.SetRequiredPin();
	Pins.Insert(MoveTemp(PointsPin), FMath::Min(1, Pins.Num()));
	return Pins;
}

FPCGElementPtr UPCGDynMeshApplyPointsByVertexIDSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshApplyPointsByVertexIDElement>();
}

// ─────────────────────────────────────────────────────────────────────────────
// The application, shared by concrete meshes and Builder chains
// ─────────────────────────────────────────────────────────────────────────────

namespace PCGDynMeshApplyPointsByVertexIDPrivate
{
	/** Everything the application reads from the node, captured so a Builder chain realised later reads the same. */
	struct FApplyPointsConfig
	{
		FName VertexIDAttribute;
		bool bCopyRotationAsNormals = false;
		bool bConvertToLocalSpace = false;
		bool bWriteVertexColors = false;
		EPCGDynMeshApplyPointsVertexColorMode VertexColorMode = EPCGDynMeshApplyPointsVertexColorMode::FullOverwrite;
		FPCGDynMeshApplyPointsVertexColorComponentMapping ComponentColorMapping;
		TArray<FPCGDynMeshApplyPointsUVChannelMapping> UVChannelMappings;
		EPCGUtilsDynMeshBuilderSpace BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

		static FApplyPointsConfig FromSettings(const UPCGDynMeshApplyPointsByVertexIDSettings& Settings)
		{
			FApplyPointsConfig Config;
			Config.VertexIDAttribute = Settings.SourceVertexIndexAttribute;
			Config.bCopyRotationAsNormals = Settings.bCopyRotationAsNormals;
			Config.bConvertToLocalSpace = Settings.bConvertWorldToLocal;
			Config.bWriteVertexColors = Settings.bWriteVertexColors;
			Config.VertexColorMode = Settings.VertexColorMode;
			Config.ComponentColorMapping = Settings.ComponentColorMapping;
			Config.UVChannelMappings = Settings.UVChannelMappings;
			Config.BuilderSpace = Settings.BuilderSpace;
			return Config;
		}
	};

	/** Ensure the mesh has a UV overlay at the given layer index, matching the legacy ApplyPointsToDynamicMesh. */
	FDynamicMeshUVOverlay* ApplyPointsEnsureUVOverlay(FDynamicMesh3* Mesh, int32 LayerIndex)
	{
		if (!Mesh->HasAttributes())
			Mesh->EnableAttributes();

		FDynamicMeshAttributeSet* Attrs = Mesh->Attributes();
		const int32 NumNeeded = LayerIndex + 1;
		if (Attrs->NumUVLayers() < NumNeeded)
			Attrs->SetNumUVLayers(NumNeeded);

		FDynamicMeshUVOverlay* Overlay = Attrs->GetUVLayer(LayerIndex);
		check(Overlay);

		if (Overlay->ElementCount() == 0)
		{
			TArray<int32> VIDToElem;
			VIDToElem.Init(INDEX_NONE, Mesh->MaxVertexID());
			for (int32 VID : Mesh->VertexIndicesItr())
				VIDToElem[VID] = Overlay->AppendElement(FVector2f(0.f, 0.f));

			for (int32 TID : Mesh->TriangleIndicesItr())
			{
				FIndex3i T = Mesh->GetTriangle(TID);
				Overlay->SetTriangle(TID, FIndex3i(VIDToElem[T[0]], VIDToElem[T[1]], VIDToElem[T[2]]));
			}
		}

		return Overlay;
	}

	/** Set all overlay elements that belong to VID to NewValue. */
	template<typename OverlayType, typename ValueType>
	void ApplyPointsSetVertexOverlayElements(FDynamicMesh3* Mesh, OverlayType* Overlay, int32 VID, const ValueType& NewValue)
	{
		Mesh->EnumerateVertexTriangles(VID, [&](int32 TID)
		{
			if (!Overlay->IsSetTriangle(TID)) return;
			FIndex3i TVerts = Mesh->GetTriangle(TID);
			FIndex3i TElems = Overlay->GetTriangle(TID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (TVerts[Corner] == VID && Overlay->IsElement(TElems[Corner]))
					Overlay->SetElement(TElems[Corner], NewValue);
			}
		});
	}

	/** Reads the Vertex ID attribute, or reports exactly why it cannot (no such attribute on this point set). */
	bool ApplyPointsCreateVertexIDAccessor(const UPCGBasePointData& Points, const FApplyPointsConfig& Config,
		TUniquePtr<const IPCGAttributeAccessor>& OutAccessor, TUniquePtr<const IPCGAttributeAccessorKeys>& OutKeys,
		FPCGContext* Context, const FText& NodeLabel, int32 InputIndex)
	{
		FPCGAttributePropertyInputSelector IDSelector;
		IDSelector.SetAttributeName(Config.VertexIDAttribute);
		OutAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(&Points, IDSelector);
		OutKeys = PCGAttributeAccessorHelpers::CreateConstKeys(&Points, IDSelector);
		if (!OutAccessor || !OutKeys)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("MissingVertexIndexAttribute",
					"{0}: point input {1} has no attribute '{2}' (Source Vertex Index Attribute), so that input was skipped."),
				NodeLabel, FText::AsNumber(InputIndex), FText::FromName(Config.VertexIDAttribute)), Context);
			return false;
		}
		return true;
	}

	/**
	 * Writes Points onto Mesh by Vertex ID. PointsToMesh converts a point into the mesh frame (identity unless Convert To
	 * Local Space); Placement, when given, then carries that position (and, by its inverse transpose, that normal) to where
	 * a Builder realisation put the Builder. Returns false when the input had to be skipped (already logged).
	 */
	bool ApplyPointsToMesh(FDynamicMesh3& Mesh, const UPCGBasePointData& Points, const FApplyPointsConfig& Config,
		const TOptional<TSet<int32>>& AllowedVertexIDs, const FTransform& PointsToMesh, const FMatrix* Placement,
		FPCGContext* Context, const FText& NodeLabel, int32 InputIndex)
	{
		TUniquePtr<const IPCGAttributeAccessor> IDAccessor;
		TUniquePtr<const IPCGAttributeAccessorKeys> IDKeys;
		if (!ApplyPointsCreateVertexIDAccessor(Points, Config, IDAccessor, IDKeys, Context, NodeLabel, InputIndex))
		{
			return false;
		}

		FDynamicMesh3* RawMesh = &Mesh;
		const FMatrix NormalPlacement = Placement ? Placement->Inverse().GetTransposed() : FMatrix::Identity;
		const bool bCopyNormals = Config.bCopyRotationAsNormals
			&& RawMesh->HasAttributes()
			&& RawMesh->Attributes()->PrimaryNormals() != nullptr;
		FDynamicMeshNormalOverlay* NormalOverlay = bCopyNormals ? RawMesh->Attributes()->PrimaryNormals() : nullptr;

		FDynamicMeshColorOverlay* ColorOverlay = Config.bWriteVertexColors
			? PCGUtilsDynMeshAttributeHelpers::EnsurePrimaryColorOverlay(*RawMesh) : nullptr;

		// ── Component-wise vertex color accessors ──────────────────────────────
		TUniquePtr<const IPCGAttributeAccessor> RAccessor, GAccessor, BAccessor, AAccessor;
		TUniquePtr<const IPCGAttributeAccessorKeys> RKeys, GKeys, BKeys, AKeys;
		bool bHasR = false, bHasG = false, bHasB = false, bHasA = false;
		if (Config.bWriteVertexColors && Config.VertexColorMode == EPCGDynMeshApplyPointsVertexColorMode::ComponentWise)
		{
			const FPCGDynMeshApplyPointsVertexColorComponentMapping& CM = Config.ComponentColorMapping;
			auto TryBuild = [&](bool bEnabled, const FPCGAttributePropertyInputSelector& Sel,
				TUniquePtr<const IPCGAttributeAccessor>& OutAcc, TUniquePtr<const IPCGAttributeAccessorKeys>& OutKeys) -> bool
			{
				if (!bEnabled) return false;
				const FPCGAttributePropertyInputSelector Fixed = Sel.CopyAndFixLast(&Points);
				OutAcc = PCGAttributeAccessorHelpers::CreateConstAccessor(&Points, Fixed);
				OutKeys = PCGAttributeAccessorHelpers::CreateConstKeys(&Points, Fixed);
				return OutAcc.IsValid() && OutKeys.IsValid();
			};
			bHasR = TryBuild(CM.bWriteR, CM.RSource, RAccessor, RKeys);
			bHasG = TryBuild(CM.bWriteG, CM.GSource, GAccessor, GKeys);
			bHasB = TryBuild(CM.bWriteB, CM.BSource, BAccessor, BKeys);
			bHasA = TryBuild(CM.bWriteA, CM.ASource, AAccessor, AKeys);
		}

		// ── UV accessors ───────────────────────────────────────────────────────
		struct FResolvedUVMapping
		{
			int32 UVChannelIndex = 0;
			TUniquePtr<const IPCGAttributeAccessor> Accessor;
			TUniquePtr<const IPCGAttributeAccessorKeys> Keys;
		};
		TArray<FResolvedUVMapping> ResolvedUVMappings;
		for (int32 EntryIndex = 0; EntryIndex < Config.UVChannelMappings.Num(); ++EntryIndex)
		{
			const FPCGDynMeshApplyPointsUVChannelMapping& UVMap = Config.UVChannelMappings[EntryIndex];
			if (UVMap.UVChannelIndex < 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(
					LOCTEXT("NegativeUVIndex", "{0}: UV Channel Mappings[{1}] has UV Channel Index {2}; it must be 0 or more, so the entry was skipped."),
					NodeLabel, FText::AsNumber(EntryIndex), FText::AsNumber(UVMap.UVChannelIndex)), Context);
				continue;
			}
			const FPCGAttributePropertyInputSelector Fixed = UVMap.SourceAttribute.CopyAndFixLast(&Points);
			FResolvedUVMapping Mapping;
			Mapping.UVChannelIndex = UVMap.UVChannelIndex;
			Mapping.Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(&Points, Fixed);
			Mapping.Keys = PCGAttributeAccessorHelpers::CreateConstKeys(&Points, Fixed);
			if (!Mapping.Accessor || !Mapping.Keys)
			{
				PCGLog::LogWarningOnGraph(FText::Format(
					LOCTEXT("InvalidUVAttribute",
						"{0}: UV Channel Mappings[{1}] (UV channel {2}) reads a source attribute the point input does not have, so the entry was skipped."),
					NodeLabel, FText::AsNumber(EntryIndex), FText::AsNumber(UVMap.UVChannelIndex)), Context);
				continue;
			}
			ResolvedUVMappings.Add(MoveTemp(Mapping));
		}

		const TConstPCGValueRange<FTransform> TransformRange = Points.GetConstTransformValueRange();
		const int32 NumPoints = Points.GetNumPoints();

		// Each failed invariant counted on its own, with the first offending point, so the message says which one failed.
		int32 NumUnreadableID = 0, FirstUnreadablePoint = INDEX_NONE;
		int32 NumNotAVertex = 0, FirstNotAVertexPoint = INDEX_NONE, FirstNotAVertexID = INDEX_NONE;
		int32 NumSkippedOutsideSelection = 0;

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			int32 VID = INDEX_NONE;
			if (!IDAccessor->Get<int32>(VID, PointIndex, *IDKeys))
			{
				FirstUnreadablePoint = NumUnreadableID++ == 0 ? PointIndex : FirstUnreadablePoint;
				continue;
			}
			if (!RawMesh->IsVertex(VID))
			{
				if (NumNotAVertex++ == 0)
				{
					FirstNotAVertexPoint = PointIndex;
					FirstNotAVertexID = VID;
				}
				continue;
			}
			if (AllowedVertexIDs.IsSet() && !AllowedVertexIDs->Contains(VID))
			{
				++NumSkippedOutsideSelection;
				continue;
			}

			const FTransform& PT = TransformRange[PointIndex];
			FVector MeshPosition = Config.bConvertToLocalSpace
				? PointsToMesh.TransformPosition(PT.GetLocation()) : PT.GetLocation();
			if (Placement)
			{
				MeshPosition = Placement->TransformPosition(MeshPosition);
			}
			RawMesh->SetVertex(VID, FVector3d(MeshPosition));

			if (NormalOverlay)
			{
				const FVector PointNormal = PT.GetRotation().GetUpVector();
				FVector Normal = Config.bConvertToLocalSpace
					? PointsToMesh.TransformVectorNoScale(PointNormal).GetSafeNormal() : PointNormal;
				if (Placement)
				{
					Normal = FVector(NormalPlacement.TransformVector(Normal)).GetSafeNormal();
				}
				const FVector3f Normalf(Normal.X, Normal.Y, Normal.Z);
				ApplyPointsSetVertexOverlayElements(RawMesh, NormalOverlay, VID, Normalf);
			}

			if (ColorOverlay)
			{
				if (Config.VertexColorMode == EPCGDynMeshApplyPointsVertexColorMode::FullOverwrite)
				{
					const auto C = Points.GetPointPropertyValue<EPCGPointNativeProperties::Color>(PointIndex);
					PCGUtilsDynMeshAttributeHelpers::SetVertexColor(
						*RawMesh, *ColorOverlay, VID, FVector4f(C.X, C.Y, C.Z, C.W));
				}
				else
				{
					float R = 0.f, G = 0.f, B = 0.f, A = 0.f;
					if (bHasR) { RAccessor->Get<float>(R, PointIndex, *RKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible); }
					if (bHasG) { GAccessor->Get<float>(G, PointIndex, *GKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible); }
					if (bHasB) { BAccessor->Get<float>(B, PointIndex, *BKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible); }
					if (bHasA) { AAccessor->Get<float>(A, PointIndex, *AKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible); }
					// Each seam element keeps its own value in the channels that are not written.
					PCGUtilsDynMeshAttributeHelpers::ModifyVertexColor(*RawMesh, *ColorOverlay, VID, [&](FVector4f& Color)
					{
						if (bHasR) { Color.X = R; }
						if (bHasG) { Color.Y = G; }
						if (bHasB) { Color.Z = B; }
						if (bHasA) { Color.W = A; }
					});
				}
			}

			for (const FResolvedUVMapping& Mapping : ResolvedUVMappings)
			{
				FDynamicMeshUVOverlay* UVOverlay = ApplyPointsEnsureUVOverlay(RawMesh, Mapping.UVChannelIndex);
				FVector2D UV(0.0, 0.0);
				Mapping.Accessor->Get<FVector2D>(UV, PointIndex, *Mapping.Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
				ApplyPointsSetVertexOverlayElements(RawMesh, UVOverlay, VID, FVector2f((float)UV.X, (float)UV.Y));
			}
		}

		if (NumUnreadableID > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("SkippedUnreadableID",
					"{0} skipped {1} point(s) whose '{2}' value cannot be read as an integer vertex ID (first: point {3})."),
				NodeLabel, FText::AsNumber(NumUnreadableID), FText::FromName(Config.VertexIDAttribute),
				FText::AsNumber(FirstUnreadablePoint)), Context);
		}
		if (NumNotAVertex > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("SkippedInvalidID",
					"{0} skipped {1} point(s) whose '{2}' names no vertex of the mesh (first: point {3}, vertex ID {4}; the mesh has {5} vertices, highest ID {6})."),
				NodeLabel, FText::AsNumber(NumNotAVertex), FText::FromName(Config.VertexIDAttribute),
				FText::AsNumber(FirstNotAVertexPoint), FText::AsNumber(FirstNotAVertexID),
				FText::AsNumber(RawMesh->VertexCount()), FText::AsNumber(RawMesh->MaxVertexID() - 1)), Context);
		}
		if (NumSkippedOutsideSelection > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("SkippedOutsideSelection",
					"{0} skipped {1} point(s) whose target vertex is outside the resolved Selection."),
				NodeLabel, FText::AsNumber(NumSkippedOutsideSelection)), Context);
		}
		return true;
	}

	/** Point-to-mesh conversion: the target actor's inverse with Convert To Local Space, identity otherwise. */
	FTransform ApplyPointsResolvePointsToMesh(const FApplyPointsConfig& Config, FPCGContext* Context,
		const UPCGDynamicMeshData* MeshData, const FText& NodeLabel)
	{
		if (!Config.bConvertToLocalSpace)
		{
			return FTransform::Identity;
		}
		if (const AActor* TargetActor = Context->GetTargetActor(MeshData))
		{
			return TargetActor->GetActorTransform().Inverse();
		}
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("MissingTargetActor", "{0} could not resolve a target actor; point positions remain unchanged."),
			NodeLabel), Context);
		return FTransform::Identity;
	}

	/** The exact affine map taking From's space to To's: From inverted, then To (row vectors: applied left to right). */
	FMatrix ApplyPointsRelativeMatrix(const FTransform& From, const FTransform& To)
	{
		return From.ToMatrixWithScale().Inverse() * To.ToMatrixWithScale();
	}

	/** The largest distance between a vertex here and its authored position carried by Placement, and which vertex. */
	double ApplyPointsLargestDeviation(const FDynamicMesh3& Mesh, const FDynamicMesh3& AuthoredMesh, const FMatrix& Placement,
		int32& OutVertexID, FVector& OutExpected)
	{
		double Largest = -1.0;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector Expected = Placement.TransformPosition(FVector(AuthoredMesh.GetVertex(VertexID)));
			const double Distance = FVector::Dist(Expected, FVector(Mesh.GetVertex(VertexID)));
			if (Distance > Largest)
			{
				Largest = Distance;
				OutVertexID = VertexID;
				OutExpected = Expected;
			}
		}
		return Largest;
	}

	/**
	 * The deferred step: one point set, captured when the node ran, applied each time the Builder is realised.
	 *
	 * The points describe the Builder as authored in BuilderSpace (what DynMesh | To Points on the Builder reads). When the
	 * chain is being realised exactly that way (No Seeds, same Space) they are applied as on a mesh. Otherwise the subtree
	 * is realised a second time as authored, and the points are carried by the map from the authored realisation to this
	 * one (the seed's transform, scale included, or else the Builder frames). That is only sound when this realisation is
	 * the authored subtree carried by that map, so every vertex is checked, and a seed whose fitting reshaped the subtree
	 * is refused naming the vertex.
	 */
	class FApplyPointsByVertexIDBuilderOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		FApplyPointsConfig Config;
		/** Kept alive by the decorator: it is one of its data dependencies, which also puts its CRC in the cache identity. */
		const UPCGBasePointData* Points = nullptr;
		int32 InputIndex = 0;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			FPCGContext* Context = Invocation.Context;
			const FPCGUtilsDynMeshBuildContext* BuildContext = Invocation.BuildContext;
			const int32 SeedIndex = BuildContext ? BuildContext->SeedIndex : 0;
			const FText NodeLabel = FText::Format(LOCTEXT("BuilderLabel", "Apply Points By Vertex ID (Builder, seed {0})"), FText::AsNumber(SeedIndex));

			UDynamicMesh* MeshObject = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
			FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
			if (!Mesh || !Points)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredNoMesh", "{0}: the Builder produced no mesh, or the point set is gone."), NodeLabel), Context);
				return false;
			}

			// A vertex-domain selection (the policy requires Vertex): its vertex IDs.
			TOptional<TSet<int32>> AllowedVertexIDs;
			if (Invocation.SelectionData)
			{
				TSet<int32>& Allowed = AllowedVertexIDs.Emplace();
				for (const uint64 EncodedID : Invocation.SelectionData->GetSelection().Selection)
				{
					Allowed.Add(static_cast<int32>(FGeoSelectionID(EncodedID).GeometryID));
				}
			}

			TOptional<FMatrix> Placement;
			const bool bRealisedAsAuthored = BuildContext && BuildContext->IsAuthored() && BuildContext->AuthoredSpace == Config.BuilderSpace;
			if (!bRealisedAsAuthored)
			{
				if (!BuildContext || !Invocation.ChildBuilderOperation)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredNoContext",
						"{0}: the Builder chain was realised without its seed context, so the points cannot be placed."), NodeLabel), Context);
					return false;
				}
				FPCGUtilsDynMeshBuildContext AuthoredContext = PCGUtilsDynMeshBuilderRealization::MakeAuthoredBuildContext(
					BuildContext->Context ? BuildContext->Context : Context, Config.BuilderSpace, NodeLabel);
				AuthoredContext.SeedIndex = SeedIndex;
				FPCGUtilsDynMeshBuildResult Authored;
				if (!Invocation.ChildBuilderOperation->Build(AuthoredContext, Authored) || !Authored.IsValid())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredAuthoredFailed",
						"{0}: the Builder before this node could not be realised as authored (Builder Space), which the points are measured against; the seed was skipped."),
						NodeLabel), Context);
					return false;
				}
				const FDynamicMesh3& AuthoredMesh = Authored.MeshData->GetDynamicMesh()->GetMeshRef();
				if (AuthoredMesh.VertexCount() != Mesh->VertexCount() || AuthoredMesh.MaxVertexID() != Mesh->MaxVertexID())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredVertexCount",
						"{0}: the Builder before this node has {1} vertices (highest ID {2}) here but {3} (highest ID {4}) as authored, so the points' vertex IDs do not apply; the seed was skipped."),
						NodeLabel, FText::AsNumber(Mesh->VertexCount()), FText::AsNumber(Mesh->MaxVertexID() - 1),
						FText::AsNumber(AuthoredMesh.VertexCount()), FText::AsNumber(AuthoredMesh.MaxVertexID() - 1)), Context);
					return false;
				}
				for (const int32 VertexID : Mesh->VertexIndicesItr())
				{
					if (!AuthoredMesh.IsVertex(VertexID))
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredVertexMissing",
							"{0}: vertex {1} of the Builder before this node does not exist as authored, so the points' vertex IDs do not apply; the seed was skipped."),
							NodeLabel, FText::AsNumber(VertexID)), Context);
						return false;
					}
				}

				// Two ways the authored Builder can have been carried here, tried in turn; the first that every vertex
				// agrees with is used. (1) The seed's own transform: exact, scale included, whenever the subtree was
				// placed relative to the seed without fitting to its bounds. (2) The Builder frames (rigid): a subtree
				// placed by its frame, a Retarget say.
				const FMatrix Candidates[] = {
					ApplyPointsRelativeMatrix(AuthoredContext.SeedTransform, BuildContext->GetUnfittedSeedTransform()),
					ApplyPointsRelativeMatrix(
						Authored.bHasBuilderFrame ? Authored.BuilderFrame : AuthoredContext.SeedTransform,
						Invocation.bHasBuilderFrame ? Invocation.BuilderFrame : BuildContext->SeedTransform),
				};
				const double Tolerance = 1.e-3 + 1.e-5 * FMath::Max(1.0, FMath::Max(AuthoredMesh.GetBounds().MaxDim(), Mesh->GetBounds().MaxDim()));
				int32 WorstVertex = INDEX_NONE;
				FVector WorstExpected = FVector::ZeroVector;
				double WorstDistance = TNumericLimits<double>::Max();
				for (const FMatrix& Candidate : Candidates)
				{
					int32 VertexID = INDEX_NONE;
					FVector Expected = FVector::ZeroVector;
					const double Distance = ApplyPointsLargestDeviation(*Mesh, AuthoredMesh, Candidate, VertexID, Expected);
					if (Distance <= Tolerance)
					{
						Placement = Candidate;
						break;
					}
					if (Distance < WorstDistance)
					{
						WorstDistance = Distance;
						WorstVertex = VertexID;
						WorstExpected = Expected;
					}
				}
				if (!Placement.IsSet())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeferredReshaped",
						"{0}: vertex {1} of the Builder before this node is at {2} here, but its authored position (Builder Space) carried to this seed is {3} ({4} apart; tolerance {5}). "
						"Fitting reshaped the Builder for this seed (Scale To Fit, Padding, Orientation, Justification or a Refit), so points read from the Builder as authored do not describe it; the seed was skipped. "
						"Set Scale To Fit to None (and Padding to 0) on the Builders before this node, or realise with Mode No Seeds."),
						NodeLabel, FText::AsNumber(WorstVertex), FText::FromString(FVector(Mesh->GetVertex(WorstVertex)).ToString()),
						FText::FromString(WorstExpected.ToString()), FText::AsNumber(WorstDistance), FText::AsNumber(Tolerance)), Context);
					return false;
				}
			}

			const FTransform PointsToMesh = ApplyPointsResolvePointsToMesh(Config, Context, Invocation.MeshData, NodeLabel);
			return ApplyPointsToMesh(*Mesh, *Points, Config, AllowedVertexIDs, PointsToMesh, Placement.GetPtrOrNull(),
				Context, NodeLabel, InputIndex);
		}
	};
}

using namespace PCGDynMeshApplyPointsByVertexIDPrivate;

// ─────────────────────────────────────────────────────────────────────────────
// ExecuteInternal
// ─────────────────────────────────────────────────────────────────────────────

bool FPCGDynMeshApplyPointsByVertexIDElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshApplyPointsByVertexIDElement::ExecuteInternal);

	check(Context);
	const UPCGDynMeshApplyPointsByVertexIDSettings* Settings =
		Context->GetInputSettings<UPCGDynMeshApplyPointsByVertexIDSettings>();
	check(Settings);

	const FText NodeLabel = LOCTEXT("NodeLabel", "Apply Points By Vertex ID");
	if (Settings->SourceVertexIndexAttribute.IsNone())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("EmptyVertexIndexAttribute", "Apply Points By Vertex ID requires a Source Vertex Index Attribute name."),
			Context);
		return true;
	}

	// Settings->GetMainInputPinLabel()/GetMainOutputPinLabel() are protected to the process base and its element
	// (friendship is not inherited), and this Settings class never overrides them, so the default pin names are
	// used directly here.
	const TArray<FPCGTaggedData> MeshInputs =
		Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::InputPin);
	const TArray<FPCGTaggedData> PointInputs =
		Context->InputData.GetInputsByPin(PCGDynMeshApplyPointsByVertexIDConstants::PointsInputPin);

	if (MeshInputs.IsEmpty() || PointInputs.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("MissingInputs", "Apply Points By Vertex ID: missing mesh or point input."), Context);
		return true;
	}

	if (MeshInputs.Num() != PointInputs.Num())
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("SetCountMismatch",
				"Apply Points By Vertex ID: mesh input count ({0}) != point input count ({1}). Inputs must be "
				"paired 1:1 in matching order."),
			FText::AsNumber(MeshInputs.Num()), FText::AsNumber(PointInputs.Num())), Context);
		return true;
	}

	const FApplyPointsConfig Config = FApplyPointsConfig::FromSettings(*Settings);

	for (int32 InputIndex = 0; InputIndex < MeshInputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& MeshTaggedData = MeshInputs[InputIndex];
		const FPCGTaggedData& PointTaggedData = PointInputs[InputIndex];

		const UPCGBasePointData* InPointData = Cast<const UPCGBasePointData>(PointTaggedData.Data);
		if (!InPointData)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("BadPointInput", "Apply Points By Vertex ID skipped point input {0}: it is not point data."),
				FText::AsNumber(InputIndex)), Context);
			continue;
		}

		if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<const UPCGUtilsDynMeshBuilderFactoryData>(MeshTaggedData.Data))
		{
			// Builder in, Builder out: nothing is applied now. A missing Vertex ID attribute is reported here, once,
			// rather than once per seed later.
			TUniquePtr<const IPCGAttributeAccessor> IDAccessor;
			TUniquePtr<const IPCGAttributeAccessorKeys> IDKeys;
			if (!ApplyPointsCreateVertexIDAccessor(*InPointData, Config, IDAccessor, IDKeys, Context, NodeLabel, InputIndex))
			{
				continue;
			}

			const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;
			if (!FPCGUtilsDynMeshProcessFunctions::ResolveSelectorFromPin(
				Context, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Selector))
			{
				return true;
			}

			const TSharedPtr<FApplyPointsByVertexIDBuilderOperation> Operation = MakeShared<FApplyPointsByVertexIDBuilderOperation>();
			Operation->Config = Config;
			Operation->Points = InPointData;
			Operation->InputIndex = InputIndex;
			const UPCGData* Dependencies[] = { InPointData };
			UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator = CreateDeferredBuilder(
				Context, Settings, Builder, Selector, Operation, /*ReferenceBuilder=*/nullptr, Dependencies);
			if (!Decorator)
			{
				continue;
			}
			// On a mesh this node's Out pin always carries the bare mesh (EmitOutput), so the chain hands on no selection.
			Decorator->SelectionHandoff = EPCGUtilsDynMeshBuilderSelectionHandoff::None;

			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(MeshTaggedData);
			Output.Data = Decorator;
			Output.Pin = PCGUtilsDynMeshProcessConstants::OutputPin;
			continue;
		}

		// CreateTarget() resolves either a bare DynMesh or a DynMesh Selection into one mutable working copy,
		// applying the connected Selector and domain conversion (Vertex, per GetRequiredSelectionDomain) via
		// Settings. FullMeshCopy is correct here: this operation already knows how to scope its own effect (it
		// only ever touches vertices the point set names), so there is no submesh/weld-back to pay for.
		FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTarget(
			MeshTaggedData.Data, EPCGUtilsMeshTargetPreparation::FullMeshCopy, Context, Settings);
		if (!Handle.IsValid())
		{
			continue;
		}

		FDynamicMesh3* RawMesh = Handle.GetTargetMesh() ? Handle.GetTargetMesh()->GetMeshPtr() : nullptr;
		if (!RawMesh)
		{
			continue;
		}

		// Empty optional means "no selection": every point-named vertex is eligible.
		TOptional<TSet<int32>> AllowedVertexIDs;
		if (Handle.IsSelection())
		{
			TArray<int32> AllowedVertexIDArray;
			Handle.GetSelection().ConvertToMeshIndexArray(*RawMesh, AllowedVertexIDArray, EGeometryScriptIndexType::Vertex);
			AllowedVertexIDs.Emplace(AllowedVertexIDArray);
		}

		const FTransform PointsToMesh = ApplyPointsResolvePointsToMesh(Config, Context, Handle.GetSourceMeshData(), NodeLabel);
		if (!ApplyPointsToMesh(*RawMesh, *InPointData, Config, AllowedVertexIDs, PointsToMesh, /*Placement=*/nullptr,
			Context, NodeLabel, InputIndex))
		{
			continue;
		}

		// The operation mutated Handle's FullMeshCopy target directly and completely - no domain compositor is
		// needed (no Restore* call), matching Bevel Edges' pattern for an already-selection-aware operation.
		FPCGUtilsMeshTargetFunctions::EmitOutput(Context, MeshTaggedData, Handle, PCGUtilsDynMeshProcessConstants::OutputPin);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
