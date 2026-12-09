// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshPlanarCut.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGUtilsCustomVersion.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshPlanarCut"

namespace
{
	/** What a planar cut left on a mesh, found from the result: the cut outline and the faces capping it. */
	struct FPlanarCutRegions
	{
		TSet<int32> CutEdges;
		TSet<int32> CapTriangles;
	};

	/**
	 * Geometry Script's plane cut reports nothing about what it made, so the cut is read back from the result. Every
	 * vertex the cut creates lies on the plane, and so does every face that fills it:
	 *   - a cap face has all three corners on the plane;
	 *   - a cut edge has both ends on the plane and is either open (nothing filled it) or has a cap face on exactly
	 *     one side. An edge with cap faces on both sides is inside the cap; an edge with none and two neighbours is
	 *     a ridge of the mesh that merely touches the plane.
	 */
	void FindPlanarCutRegions(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& Plane, FPlanarCutRegions& OutRegions)
	{
		using namespace UE::Geometry;
		const FVector3d Origin = Plane.GetLocation();
		const FVector3d Normal = Plane.GetUnitAxis(EAxis::Z);
		// Cut vertices are placed on the plane to within rounding; the slack allows for large coordinates.
		const double Tolerance = FMath::Max(1.e-4, 1.e-7 * Mesh.GetBounds().MaxDim());

		TBitArray<> OnPlane(false, Mesh.MaxVertexID());
		for (const int32 VID : Mesh.VertexIndicesItr())
		{
			OnPlane[VID] = FMath::Abs((Mesh.GetVertex(VID) - Origin).Dot(Normal)) <= Tolerance;
		}
		auto IsCap = [&Mesh, &OnPlane](int32 TID)
		{
			if (!Mesh.IsTriangle(TID)) { return false; }
			const FIndex3i V = Mesh.GetTriangle(TID);
			return OnPlane[V.A] && OnPlane[V.B] && OnPlane[V.C];
		};

		for (const int32 TID : Mesh.TriangleIndicesItr())
		{
			if (IsCap(TID)) { OutRegions.CapTriangles.Add(TID); }
		}
		for (const int32 EID : Mesh.EdgeIndicesItr())
		{
			const FIndex2i V = Mesh.GetEdgeV(EID);
			if (!OnPlane[V.A] || !OnPlane[V.B]) { continue; }
			const FIndex2i T = Mesh.GetEdgeT(EID);
			if (T.B == FDynamicMesh3::InvalidID ? !IsCap(T.A) : (IsCap(T.A) != IsCap(T.B)))
			{
				OutRegions.CutEdges.Add(EID);
			}
		}
	}

	/** One selector per enabled category for one result mesh. The data class is the Boolean's: a mesh and ID sets. */
	void PlanarCutEmitSelectors(const UPCGDynamicMeshData* Reference, const FPlanarCutRegions& Regions, bool bCut, bool bFill,
		FName CutTag, FName FillTag, FPCGContext* Context, FPCGUtilsDynMeshProcessOutcome& Outcome)
	{
		using namespace UE::Geometry;
		const FDynamicMesh3& Mesh = *Reference->GetDynamicMesh()->GetMeshPtr();
		for (const bool bRim : { true, false })
		{
			if (bRim ? !bCut : !bFill) { continue; }
			auto* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshBooleanSelectionFactoryData>(Context);
			Selector->ReferenceMesh = Reference;
			Selector->RouteMesh = Reference;
			// The category flag: true for the cut outline, false for the cap.
			Selector->bOverlapping = bRim;
			Selector->RimEdgeIDs = Regions.CutEdges;
			if (bRim)
			{
				for (const int32 EID : Regions.CutEdges)
				{
					Selector->EdgeIDs.Add(EID);
					const FIndex2i V = Mesh.GetEdgeV(EID), T = Mesh.GetEdgeT(EID);
					Selector->VertexIDs.Add(V.A); Selector->VertexIDs.Add(V.B);
					if (Mesh.IsTriangle(T.A)) { Selector->TriangleIDs.Add(T.A); }
					if (Mesh.IsTriangle(T.B)) { Selector->TriangleIDs.Add(T.B); }
				}
			}
			else
			{
				for (const int32 TID : Regions.CapTriangles)
				{
					Selector->TriangleIDs.Add(TID);
					const FIndex3i V = Mesh.GetTriangle(TID), E = Mesh.GetTriEdges(TID);
					for (int32 C = 0; C < 3; ++C) { Selector->VertexIDs.Add(V[C]); Selector->EdgeIDs.Add(E[C]); }
				}
			}
			FPCGUtilsDynMeshAuxiliaryDataOutput& Output = Outcome.AuxiliaryDataOutputs.Emplace_GetRef();
			Output.Pin = PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
			Output.Data = Selector;
			const FName Tag = bRim ? CutTag : FillTag;
			if (!Tag.IsNone()) { Output.Tags.Add(Tag.ToString()); }
		}
	}

	/**
	 * Writes the regions to the node's layer (replacing what it held): 1 = cap face, 2 = a kept face with an edge the
	 * cut left open. Everything a Cut or Fill Selector reads afterwards comes from these values.
	 */
	void PlanarCutStampLayer(UPCGDynamicMeshData* MeshData, const FPlanarCutRegions& Regions, FName LayerName)
	{
		using namespace UE::Geometry;
		UDynamicMesh* Target = MeshData ? MeshData->GetMutableDynamicMesh() : nullptr;
		if (!Target || LayerName.IsNone()) { return; }
		Target->EditMesh([&Regions, LayerName](FDynamicMesh3& Mesh)
		{
			FDynamicMeshPolygroupAttribute* Layer = PCGUtilsDynMeshRegionLayers::FindOrAddLayer(Mesh, LayerName);
			for (const int32 TID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TID, 0); }
			for (const int32 TID : Regions.CapTriangles)
			{
				if (Mesh.IsTriangle(TID)) { Layer->SetValue(TID, PCGUtilsDynMeshPlanarCutLayerValues::Cap); }
			}
			for (const int32 EID : Regions.CutEdges)
			{
				if (!Mesh.IsEdge(EID)) { continue; }
				const FIndex2i T = Mesh.GetEdgeT(EID);
				if (T.B == FDynamicMesh3::InvalidID && Layer->GetValue(T.A) != PCGUtilsDynMeshPlanarCutLayerValues::Cap)
				{
					Layer->SetValue(T.A, PCGUtilsDynMeshPlanarCutLayerValues::OpenCutFace);
				}
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	}

	class FDynMeshPlanarCutOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		EPCGUtilsPlaneTransformMode TransformMode = EPCGUtilsPlaneTransformMode::Explicit;
		FTransform PlaneTransform = FTransform::Identity;
		FPCGUtilsBoundsRelativeTransformDetails BoundsPlacement;
		FGeometryScriptMeshPlaneCutOptions Options;
		bool bOutputSelectors = false;
		/** Any named Selection Output is enabled: the layer is written whatever the legacy combined pin does. */
		bool bNamedOutputs = false;
		/** Snapshot (legacy) Selectors on concrete inputs; Builders always write the layer. */
		bool bLegacySnapshot = false;
		FName LayerName;
		bool bCut = true;
		bool bFill = true;
		FName CutTag;
		FName FillTag;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			// A Builder decorator ignores companion data, so in a Builder chain the regions always go on the mesh.
			const bool bSnapshot = bOutputSelectors && bLegacySnapshot && !Invocation.bDeferred;
			const bool bStamp = (bOutputSelectors && !bSnapshot) || bNamedOutputs;
			FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(
				Invocation, EPCGUtilsMeshTargetPreparation::Region);
			if (!Handle.IsValid())
			{
				return false;
			}
			if (Handle.IsEmptySelectionNoOp())
			{
				// Nothing was cut. Still emit (empty) selectors, so a downstream Selector input does not become
				// disconnected in effect and process the whole mesh; the layer is written empty for the same reason.
				if (bSnapshot && Invocation.MeshData)
				{
					PlanarCutEmitSelectors(Invocation.MeshData, {}, bCut, bFill, CutTag, FillTag, Invocation.Context, OutOutcome);
				}
				if (bStamp) { PlanarCutStampLayer(Invocation.MeshData, {}, LayerName); }
				return true;
			}
			UDynamicMesh* Target = Handle.GetTargetMesh();

			FTransform ResolvedPlane = PlaneTransform;
			if (TransformMode == EPCGUtilsPlaneTransformMode::BoundsRelative)
			{
				FBox Bounds(ForceInit);
				Target->ProcessMesh([&Bounds](const UE::Geometry::FDynamicMesh3& Mesh)
				{
					const UE::Geometry::FAxisAlignedBox3d MeshBounds = Mesh.GetBounds();
					if (!MeshBounds.IsEmpty())
					{
						Bounds = FBox(FVector(MeshBounds.Min), FVector(MeshBounds.Max));
					}
				});
				ResolvedPlane = BoundsPlacement.ComputeTransform(Bounds);
			}

			UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshPlaneCut(Target, ResolvedPlane, Options);
			FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle);
			OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;

			if ((bOutputSelectors || bNamedOutputs) && Invocation.MeshData && Invocation.MeshData->GetDynamicMesh())
			{
				// Read from the finished mesh, after a cut region has been put back: the IDs are the output's.
				FPlanarCutRegions Regions;
				FindPlanarCutRegions(*Invocation.MeshData->GetDynamicMesh()->GetMeshPtr(), ResolvedPlane, Regions);
				if (bSnapshot)
				{
					PlanarCutEmitSelectors(Invocation.MeshData, Regions, bCut, bFill, CutTag, FillTag, Invocation.Context, OutOutcome);
				}
				if (bStamp)
				{
					PlanarCutStampLayer(Invocation.MeshData, Regions, LayerName);
				}
			}
			return true;
		}
	};
}

#if WITH_EDITOR
FText UPCGDynMeshPlanarCutSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Planar Cut");
}

FText UPCGDynMeshPlanarCutSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Cuts away one side of a DynMesh with an infinite plane. Use an explicit local-space transform, or place "
		"the plane against each target's bounds with Builder-style alignment, asymmetric padding, and a local "
		"offset/rotation. A DynMesh Selection or connected Selector cuts only that extracted region and reinserts "
		"the result into the untouched mesh. Output Selectors adds a pin carrying tagged selectors of the result: Cut "
		"is the outline the plane left on the mesh (the cross section, as edges), Fill is the cap when Fill Holes is on. "
		"They read a PolyGroup layer the node writes, so they work in Builder chains and after a Transform; Remesh loses it.");
}
#endif

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshPlanarCutSettings::CreateProcessOperation(FPCGContext*) const
{
	TSharedPtr<FDynMeshPlanarCutOperation> Operation = MakeShared<FDynMeshPlanarCutOperation>();
	Operation->TransformMode = TransformMode;
	Operation->PlaneTransform = PlaneTransform;
	Operation->BoundsPlacement = BoundsPlacement;
	Operation->Options = Options;
	Operation->bOutputSelectors = bOutputSelectors;
	Operation->bLegacySnapshot = bLegacySnapshotSelectors;
	Operation->bNamedOutputs = HasEnabledSelectorOutputs();
	Operation->LayerName = GetSelectionLayerName();
	Operation->bCut = bCutSelector;
	// Without Fill Holes the cut has no cap to select.
	Operation->bFill = bFillSelector && Options.bFillHoles;
	Operation->CutTag = CutSelectorTag;
	Operation->FillTag = FillSelectorTag;
	return Operation;
}

FPCGElementPtr UPCGDynMeshPlanarCutSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshPlanarCutElement>();
}

TArray<FPCGPinProperties> UPCGDynMeshPlanarCutSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	if (bOutputSelectors)
	{
		// Legacy combined pin: layer-backed Selectors are the bound (gold) type; snapshot ones keep the plain type.
		Pins.Emplace(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin,
			bLegacySnapshotSelectors ? FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId() : FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(),
			true, true,
			LOCTEXT("SelectorPin", "Legacy: one tagged selector per category (Cut, Fill) for all results. Filter by category tag before connecting to a Selector input. Untick Combined Selector Pin (Legacy) to use the named outputs instead."));
	}
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGDataTypeIdentifier UPCGDynMeshPlanarCutSettings::GetCurrentPinTypesID(const UPCGPin* Pin) const
{
	if (Pin && Pin->IsOutputPin() && Pin->Properties.Label == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin)
	{
		return Pin->Properties.AllowedTypes;
	}
	return Super::GetCurrentPinTypesID(Pin);
}

FName UPCGDynMeshPlanarCutSettings::GetSelectionLayerName() const
{
	if (!SelectionLayerName.IsNone()) { return SelectionLayerName; }
	// Property overrides duplicate settings into the transient package. Always derive identity from the authoring node.
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.PlanarCut.") + Source->GetPathName()));
}

void UPCGDynMeshPlanarCutSettings::PostLoad()
{
	Super::PostLoad();
	// Saved with Output Selectors on before the layer-backed Selectors: keep the snapshot Selectors on realised meshes.
	if (!HasAnyFlags(RF_ClassDefaultObject) && bOutputSelectors &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::RegionLayerSelectionOutputs)
	{
		bLegacySnapshotSelectors = true;
	}
}

FPCGUtilsDynMeshLayerRule UPCGDynMeshPlanarCutSettings::MakeCutRule()
{
	// Exactly one side is cap (a cap face's corners all lie on the plane), or an open edge of a face marked open-cut:
	// the same edges as the PlanarCutOutline category.
	return FPCGUtilsDynMeshLayerRule()
		.AddInterface({ PCGUtilsDynMeshPlanarCutLayerValues::Cap }, {})
		.AddOpenEdges({ PCGUtilsDynMeshPlanarCutLayerValues::OpenCutFace });
}

FPCGUtilsDynMeshLayerRule UPCGDynMeshPlanarCutSettings::MakeFillRule()
{
	return FPCGUtilsDynMeshLayerRule().AddFaces({ PCGUtilsDynMeshPlanarCutLayerValues::Cap });
}

void UPCGDynMeshPlanarCutSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	auto Add = [&OutOutputs](const TCHAR* Id, const TCHAR* Label, FText Tooltip, const FPCGUtilsDynMeshSelectorOutputSettings& Settings,
		FPCGUtilsDynMeshLayerRule Rule, bool bAvailable)
	{
		FPCGUtilsDynMeshSelectorOutputDeclaration& Output = OutOutputs.AddDefaulted_GetRef();
		Output.Id = Id;
		Output.PinLabel = Label;
		Output.Tooltip = MoveTemp(Tooltip);
		Output.Settings = &Settings;
		Output.Rule = MoveTemp(Rule);
		Output.bAvailable = bAvailable;
	};
	Add(TEXT("Cut"), TEXT("Cut"), LOCTEXT("CutOut", "Bound Selector: the cross-section outline the plane left. Edges natively; vertices are their ends; faces those either side."),
		CutOutput, MakeCutRule(), true);
	Add(TEXT("Fill"), TEXT("Fill"), LOCTEXT("FillOut", "Bound Selector: the cap faces filling the cut (Fill Holes)."),
		FillOutput, MakeFillRule(), Options.bFillHoles);
	Add(TEXT("KeptFaces"), TEXT("Kept Faces"), LOCTEXT("KeptOut", "Bound Selector: every face that is not cap: the side the cut kept."),
		KeptFacesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 0, PCGUtilsDynMeshPlanarCutLayerValues::OpenCutFace }), true);
}

#if WITH_EDITOR
void UPCGDynMeshPlanarCutSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshPlanarCutSettings, bOutputSelectors) && !bOutputSelectors)
	{
		// Leaving the legacy combined pin: the categories it carried become named outputs with the same tags.
		if (bCutSelector)
		{
			CutOutput.bEnabled = true;
			CutOutput.Tag = CutSelectorTag;
		}
		if (bFillSelector && Options.bFillHoles)
		{
			FillOutput.bEnabled = true;
			FillOutput.Tag = FillSelectorTag;
		}
		bLegacySnapshotSelectors = false;
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

void UPCGDynMeshPlanarCutSettings::EmitAdditionalOutputs(FPCGContext* Context) const
{
	if (!bOutputSelectors)
	{
		return;
	}
	if (bLegacySnapshotSelectors)
	{
		// The snapshot Selectors the concrete inputs produced; Builder outputs get layer-backed ones below.
		UPCGDynMeshBooleanSelectionFactoryData::BundleByCategory(Context);
	}
	const FName LayerName = GetSelectionLayerName();
	const bool bFill = bFillSelector && Options.bFillHoles;
	PCGUtilsDynMeshRegionLayers::EmitSelectors(Context, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin,
		LayerName, /*bOnlyBuilderTargets=*/bLegacySnapshotSelectors, {
			{ bCutSelector, EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline, CutSelectorTag, false },
			{ bFill, EPCGUtilsDynMeshRegionLayerCategory::PlanarCutCap, FillSelectorTag, false } });
}

void UPCGDynMeshPlanarCutSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	Super::AddProcessOperationToCrc(Ar);
	uint8 LocalMode = static_cast<uint8>(TransformMode);
	Ar << LocalMode;
	if (TransformMode == EPCGUtilsPlaneTransformMode::Explicit)
	{
		FTransform LocalTransform = PlaneTransform;
		Ar << LocalTransform;
	}
	else
	{
		BoundsPlacement.AddToCrc(Ar);
	}
	FGeometryScriptMeshPlaneCutOptions LocalOptions = Options;
	Ar << LocalOptions.bFillHoles << LocalOptions.HoleFillMaterialID << LocalOptions.bFillSpans
		<< LocalOptions.bFlipCutSide << LocalOptions.UVWorldDimension;
	if (bOutputSelectors && !HasEnabledSelectorOutputs())
	{
		// The automatic name comes from the node's path, which Serialize does not see: two nodes write different layers.
		FName LayerName = GetSelectionLayerName();
		Ar << LayerName;
	}
}

#undef LOCTEXT_NAMESPACE
