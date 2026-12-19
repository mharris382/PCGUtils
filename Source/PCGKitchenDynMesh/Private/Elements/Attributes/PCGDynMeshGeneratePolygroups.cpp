// Copyright Max Harris

#include "Elements/Attributes/PCGDynMeshGeneratePolygroups.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicSubmesh3.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "PCGContext.h"
#include "PCGUtilsSettingsBase.h"
#include "Polygroups/PolygroupSet.h"
#include "Polygroups/PolygroupsGenerator.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshGeneratePolygroups"

namespace PCGDynMeshGeneratePolygroupsPrivate
{
	static FText GeneratePolygroupsModeTitle(EPCGUtilsDynMeshGeneratePolygroupsMode Mode)
	{
		switch (Mode)
		{
		case EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection: return LOCTEXT("TitlePolygons", "DynMesh | PolyGroups From Polygon Detection");
		case EPCGUtilsDynMeshGeneratePolygroupsMode::UVIslands: return LOCTEXT("TitleUVIslands", "DynMesh | UV Islands To PolyGroups");
		case EPCGUtilsDynMeshGeneratePolygroupsMode::ConnectedIslands: return LOCTEXT("TitleConnected", "DynMesh | Connected Islands To PolyGroups");
		case EPCGUtilsDynMeshGeneratePolygroupsMode::CopyLayer: return LOCTEXT("TitleCopyLayer", "DynMesh | Copy PolyGroups Layer");
		default: return LOCTEXT("TitleAngle", "DynMesh | PolyGroups From Angle Threshold");
		}
	}

	/** "the default layer" or "extended layer N", for messages. */
	static FText GeneratePolygroupsLayerText(const FGeometryScriptGroupLayer& Layer)
	{
		return Layer.bDefaultLayer
			? LOCTEXT("DefaultLayerText", "the default layer")
			: FText::Format(LOCTEXT("ExtendedLayerText", "extended layer {0}"), Layer.ExtendedLayerIndex);
	}

	/** Creates Layer on Mesh if it is missing. The caller has checked that an extended index is 0 or more. */
	static void GeneratePolygroupsEnsureLayer(UE::Geometry::FDynamicMesh3& Mesh, const FGeometryScriptGroupLayer& Layer)
	{
		if (Layer.bDefaultLayer)
		{
			if (!Mesh.HasTriangleGroups())
			{
				Mesh.EnableTriangleGroups(0);
			}
			return;
		}
		if (!Mesh.HasAttributes())
		{
			Mesh.EnableAttributes();
		}
		const int32 RequiredLayers = Layer.ExtendedLayerIndex + 1;
		if (Mesh.Attributes()->NumPolygroupLayers() < RequiredLayers)
		{
			Mesh.Attributes()->SetNumPolygroupLayers(RequiredLayers);
		}
	}

	/** Runs the generator function of Operation's mode on Generator's mesh. The caller has validated the UV layer. */
	static void GeneratePolygroupsFind(const FPCGUtilsDynMeshGeneratePolygroupsOperation& Operation, UE::Geometry::FPolygroupsGenerator& Generator)
	{
		Generator.bCopyToMesh = false;
		switch (Operation.Mode)
		{
		case EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold:
		{
			Generator.bApplyPostProcessing = Operation.MinGroupSize > 1;
			Generator.MinGroupSize = Operation.MinGroupSize;
			const double DotTolerance = 1.0 - FMathd::Cos(static_cast<double>(Operation.CreaseAngle) * FMathd::DegToRad);
			Generator.FindPolygroupsFromFaceNormals(DotTolerance);
			break;
		}
		case EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection:
			Generator.bApplyPostProcessing = false;
			Generator.FindSourceMeshPolygonPolygroups(Operation.bRespectUVSeams, Operation.bRespectHardNormals,
				Operation.QuadAdjacencyWeight, Operation.QuadMetricClamp, Operation.MaxSearchRounds);
			break;
		case EPCGUtilsDynMeshGeneratePolygroupsMode::UVIslands:
			Generator.bApplyPostProcessing = false;
			Generator.FindPolygroupsFromUVIslands(Operation.UVLayer);
			break;
		case EPCGUtilsDynMeshGeneratePolygroupsMode::ConnectedIslands:
			Generator.bApplyPostProcessing = false;
			Generator.FindPolygroupsFromConnectedTris();
			break;
		default:
			break;
		}
	}
}

#if WITH_EDITOR
FText UPCGDynMeshGeneratePolygroupsSettings::GetDefaultNodeTitle() const
{
	return PCGDynMeshGeneratePolygroupsPrivate::GeneratePolygroupsModeTitle(Mode);
}

FText UPCGDynMeshGeneratePolygroupsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Generates PolyGroups with Geometry Script's functions: from an angle threshold between faces, from detected "
		"quads, from UV islands, from connected islands, or by copying another PolyGroup layer. The layer written is "
		"created if the mesh does not have it. With a DynMesh Selection or Selector only the selected triangles are "
		"regrouped: they are grouped as if they were the whole mesh and get IDs above every ID already in the layer, and "
		"the other triangles keep their groups. A selection that selects nothing changes nothing.");
}

EPCGChangeType UPCGDynMeshGeneratePolygroupsSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshGeneratePolygroupsSettings, Mode))
	{
		// Changes the node title.
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshGeneratePolygroupsSettings::GetPreconfiguredInfo() const
{
	using namespace PCGDynMeshGeneratePolygroupsPrivate;
	using EMode = EPCGUtilsDynMeshGeneratePolygroupsMode;
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{static_cast<int32>(EMode::AngleThreshold), GeneratePolygroupsModeTitle(EMode::AngleThreshold),
			LOCTEXT("AngleTip", "Groups neighbouring triangles until the surface turns by more than a crease angle."),
			LOCTEXT("AngleHints", "DynMesh mesh selection selector polygroup poly group groups generate create crease opening angle normal faces Compute PolyGroups From Angle Threshold")},
		{static_cast<int32>(EMode::PolygonDetection), GeneratePolygroupsModeTitle(EMode::PolygonDetection),
			LOCTEXT("PolygonTip", "Groups pairs of triangles that form quads; triangles left over get a group each."),
			LOCTEXT("PolygonHints", "DynMesh mesh selection selector polygroup poly group groups generate create quad quads polygons Compute PolyGroups From Polygon Detection")},
		{static_cast<int32>(EMode::UVIslands), GeneratePolygroupsModeTitle(EMode::UVIslands),
			LOCTEXT("UVIslandsTip", "Makes one PolyGroup per UV island of a UV layer."),
			LOCTEXT("UVIslandsHints", "DynMesh mesh selection selector polygroup poly group groups generate create UV UVs island seams charts Convert UV Islands To PolyGroups")},
		{static_cast<int32>(EMode::ConnectedIslands), GeneratePolygroupsModeTitle(EMode::ConnectedIslands),
			LOCTEXT("ConnectedTip", "Makes one PolyGroup per connected part of the mesh."),
			LOCTEXT("ConnectedHints", "DynMesh mesh selection selector polygroup poly group groups generate create components shells parts Convert Components To PolyGroups Convert Connected Islands To PolyGroups")},
		{static_cast<int32>(EMode::CopyLayer), GeneratePolygroupsModeTitle(EMode::CopyLayer),
			LOCTEXT("CopyLayerTip", "Copies every triangle's PolyGroup from one layer to another."),
			LOCTEXT("CopyLayerHints", "DynMesh mesh selection selector polygroup poly group groups duplicate extended Copy PolyGroups Layer Enable PolyGroups Set Num Extended PolyGroup Layers")},
	});
}
#endif

void UPCGDynMeshGeneratePolygroupsSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
	if (Index >= static_cast<int32>(EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold) &&
		Index <= static_cast<int32>(EPCGUtilsDynMeshGeneratePolygroupsMode::CopyLayer))
	{
		Mode = static_cast<EPCGUtilsDynMeshGeneratePolygroupsMode>(Index);
	}
}

bool UPCGDynMeshGeneratePolygroupsSettings::GetRequiredSelectionDomain(
	UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

FPCGElementPtr UPCGDynMeshGeneratePolygroupsSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshGeneratePolygroupsElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshGeneratePolygroupsSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshGeneratePolygroupsOperation> Operation =
		MakeShared<FPCGUtilsDynMeshGeneratePolygroupsOperation>();
	Operation->Mode = Mode;
	Operation->GroupLayer = GroupLayer;
	Operation->FromGroupLayer = FromGroupLayer;
	Operation->CreaseAngle = CreaseAngle;
	Operation->MinGroupSize = MinGroupSize;
	Operation->bRespectUVSeams = bRespectUVSeams;
	Operation->bRespectHardNormals = bRespectHardNormals;
	Operation->QuadAdjacencyWeight = QuadAdjacencyWeight;
	Operation->QuadMetricClamp = QuadMetricClamp;
	Operation->MaxSearchRounds = MaxSearchRounds;
	Operation->UVLayer = UVLayer;
	return Operation;
}

bool FPCGUtilsDynMeshGeneratePolygroupsOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGDynMeshGeneratePolygroupsPrivate;

	UDynamicMesh* TargetMesh = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!TargetMesh)
	{
		return false;
	}

	// Only the PolyGroup attribute changes; the triangulation is untouched.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	const FText ModeName = StaticEnum<EPCGUtilsDynMeshGeneratePolygroupsMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode));
	const bool bCopy = Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::CopyLayer;

	// Settings that are wrong for every input: each has its own message.
	if (!GroupLayer.bDefaultLayer && GroupLayer.ExtendedLayerIndex < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetIndexNegative",
			"PolyGroups ({0}): input {1}: Group Layer's Extended Layer Index ({2}) must be 0 or more."),
			ModeName, Invocation.InputIndex, GroupLayer.ExtendedLayerIndex), Invocation.Context);
		return false;
	}
	if (bCopy)
	{
		if (!FromGroupLayer.bDefaultLayer && FromGroupLayer.ExtendedLayerIndex < 0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("FromIndexNegative",
				"PolyGroups ({0}): input {1}: From Group Layer's Extended Layer Index ({2}) must be 0 or more."),
				ModeName, Invocation.InputIndex, FromGroupLayer.ExtendedLayerIndex), Invocation.Context);
			return false;
		}
		const FPolygroupLayer From{ FromGroupLayer.bDefaultLayer, FromGroupLayer.ExtendedLayerIndex };
		const FPolygroupLayer To{ GroupLayer.bDefaultLayer, GroupLayer.ExtendedLayerIndex };
		if (From == To)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CopyToItself",
				"PolyGroups ({0}): input {1}: From Group Layer and Group Layer are both {2}; a layer cannot be copied to itself."),
				ModeName, Invocation.InputIndex, GeneratePolygroupsLayerText(GroupLayer)), Invocation.Context);
			return false;
		}
	}
	if (Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::UVIslands && UVLayer < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UVLayerNegative",
			"PolyGroups ({0}): input {1}: UV Layer ({2}) must be 0 or more."),
			ModeName, Invocation.InputIndex, UVLayer), Invocation.Context);
		return false;
	}

	const bool bHasSelection = Invocation.SelectionData != nullptr;
	FGeometryScriptMeshSelection Selection;
	if (bHasSelection)
	{
		Selection.SetSelection(Invocation.SelectionData->GetSelection());
	}

	// What the mesh itself ruled out, reported after the edit.
	bool bMissingFromLayer = false;
	bool bMissingUVLayer = false;
	int32 MeshUVLayerCount = 0;

	TargetMesh->EditMesh([&](FDynamicMesh3& EditMesh)
	{
		// The mesh is checked before anything is written, so a refused input is left exactly as it came in.
		if (bCopy)
		{
			const FPolygroupLayer From{ FromGroupLayer.bDefaultLayer, FromGroupLayer.ExtendedLayerIndex };
			if (!From.CheckExists(&EditMesh))
			{
				bMissingFromLayer = true;
				return;
			}
		}
		if (Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::UVIslands)
		{
			MeshUVLayerCount = EditMesh.HasAttributes() ? EditMesh.Attributes()->NumUVLayers() : 0;
			if (UVLayer >= MeshUVLayerCount)
			{
				bMissingUVLayer = true;
				return;
			}
		}

		TArray<int32> SelectedTriangles;
		if (bHasSelection)
		{
			Selection.ProcessByTriangleID(EditMesh, [&SelectedTriangles](int32 TriangleID) { SelectedTriangles.Add(TriangleID); });
			if (SelectedTriangles.IsEmpty())
			{
				// An empty selection means no work, never the whole mesh.
				return;
			}
		}

		GeneratePolygroupsEnsureLayer(EditMesh, GroupLayer);
		const FPolygroupLayer TargetLayer{ GroupLayer.bDefaultLayer, GroupLayer.ExtendedLayerIndex };
		FPolygroupSet TargetGroups(&EditMesh, TargetLayer);

		if (bCopy)
		{
			const FPolygroupLayer From{ FromGroupLayer.bDefaultLayer, FromGroupLayer.ExtendedLayerIndex };
			const FPolygroupSet SourceGroups(&EditMesh, From);
			if (bHasSelection)
			{
				for (const int32 TriangleID : SelectedTriangles)
				{
					TargetGroups.SetGroup(TriangleID, SourceGroups.GetGroup(TriangleID), EditMesh);
				}
			}
			else
			{
				for (const int32 TriangleID : EditMesh.TriangleIndicesItr())
				{
					TargetGroups.SetGroup(TriangleID, SourceGroups.GetGroup(TriangleID), EditMesh);
				}
			}
			return;
		}

		if (!bHasSelection)
		{
			// Exactly the Geometry Script function: groups numbered from 1 over the whole mesh.
			FPolygroupsGenerator Generator(&EditMesh);
			GeneratePolygroupsFind(*this, Generator);
			Generator.CopyPolygroupsToPolygroupSet(TargetGroups, EditMesh);
			return;
		}

		// The selected triangles as their own mesh, with their UVs and normals, so no group reaches past the selection.
		FDynamicSubmesh3 Region(&EditMesh, SelectedTriangles);
		FPolygroupsGenerator Generator(&Region.GetSubmesh());
		GeneratePolygroupsFind(*this, Generator);

		// New IDs start above every ID in the layer (and above 0, which reads as "no group").
		TargetGroups.MaxGroupID = FMath::Max(TargetGroups.MaxGroupID, 1);
		for (const TArray<int>& Found : Generator.FoundPolygroups)
		{
			if (Found.IsEmpty())
			{
				continue;
			}
			const int32 NewGroupID = TargetGroups.AllocateNewGroupID();
			for (const int RegionTriangleID : Found)
			{
				const int32 TriangleID = Region.MapTriangleToBaseMesh(RegionTriangleID);
				if (EditMesh.IsTriangle(TriangleID))
				{
					TargetGroups.SetGroup(TriangleID, NewGroupID, EditMesh);
				}
			}
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, /*bDeferChangeNotifications=*/true);

	if (bMissingFromLayer)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingFromLayer",
			"PolyGroups ({0}): input {1}: From Group Layer is {2}, which this mesh does not have. That input was skipped."),
			ModeName, Invocation.InputIndex, GeneratePolygroupsLayerText(FromGroupLayer)), Invocation.Context);
		return false;
	}
	if (bMissingUVLayer)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingUVLayer",
			"PolyGroups ({0}): input {1}: UV Layer is {2}, but this mesh has {3} UV layer(s). That input was skipped."),
			ModeName, Invocation.InputIndex, UVLayer, MeshUVLayerCount), Invocation.Context);
		return false;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
