// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshMergeByDistance.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/PCGUtilsMeshWeld.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsDynMesh.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshMergeByDistance"

namespace PCGDynMeshMergePrivate
{
	static FText MergeModeTitle(EPCGDynMeshMergeMode Mode)
	{
		switch (Mode)
		{
		case EPCGDynMeshMergeMode::AtFirst: return LOCTEXT("TitleFirst", "DynMesh | Merge at First");
		case EPCGDynMeshMergeMode::AtLast: return LOCTEXT("TitleLast", "DynMesh | Merge at Last");
		case EPCGDynMeshMergeMode::AtCenter: return LOCTEXT("TitleCenter", "DynMesh | Merge at Center");
		default: return LOCTEXT("Title", "DynMesh | Merge by Distance");
		}
	}

	/** The mesh an input on the main pin stands for: itself, or a selection's source. Null for a Builder. */
	static const UPCGDynamicMeshData* MergeInputMesh(const UPCGData* Data)
	{
		if (const UPCGDynamicMeshSelectionData* Selection = Cast<const UPCGDynamicMeshSelectionData>(Data))
		{
			return Selection->GetSourceMeshData();
		}
		return Cast<const UPCGDynamicMeshData>(Data);
	}
}

#if WITH_EDITOR
FText UPCGDynMeshMergeByDistanceSettings::GetDefaultNodeTitle() const
{
	return PCGDynMeshMergePrivate::MergeModeTitle(Mode);
}

FText UPCGDynMeshMergeByDistanceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Welds vertices, like Blender's Merge. By Distance welds vertices within the mesh-local distance. At First, At "
		"Last and At Center weld each group on the Groups pin into one vertex: a group is one point data whose points "
		"name mesh vertices by vertex ID, in selection order. A DynMesh Selection or Selector restricts which vertices "
		"may be welded. UVs, normals, colors and IDs are kept, and a weld the mesh cannot hold leaves the vertices "
		"separate at the same position instead of opening a hole.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshMergeByDistanceSettings::GetPreconfiguredInfo() const
{
	return {
		{static_cast<int32>(EPCGDynMeshMergeMode::ByDistance), PCGDynMeshMergePrivate::MergeModeTitle(EPCGDynMeshMergeMode::ByDistance),
			LOCTEXT("ByDistanceTip", "Welds vertices closer than a distance.")},
		{static_cast<int32>(EPCGDynMeshMergeMode::AtFirst), PCGDynMeshMergePrivate::MergeModeTitle(EPCGDynMeshMergeMode::AtFirst),
			LOCTEXT("AtFirstTip", "Welds each group of vertices (one point data per group, on the Groups pin) into one vertex at the group's first vertex.")},
		{static_cast<int32>(EPCGDynMeshMergeMode::AtLast), PCGDynMeshMergePrivate::MergeModeTitle(EPCGDynMeshMergeMode::AtLast),
			LOCTEXT("AtLastTip", "Welds each group of vertices (one point data per group, on the Groups pin) into one vertex at the group's last vertex.")},
		{static_cast<int32>(EPCGDynMeshMergeMode::AtCenter), PCGDynMeshMergePrivate::MergeModeTitle(EPCGDynMeshMergeMode::AtCenter),
			LOCTEXT("AtCenterTip", "Welds each group of vertices (one point data per group, on the Groups pin) into one vertex at the group's average position.")},
	};
}

EPCGChangeType UPCGDynMeshMergeByDistanceSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshMergeByDistanceSettings, Mode))
	{
		// Adds or removes the Groups pin, and changes the node title.
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}
#endif

void UPCGDynMeshMergeByDistanceSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
	if (Index >= static_cast<int32>(EPCGDynMeshMergeMode::ByDistance) && Index <= static_cast<int32>(EPCGDynMeshMergeMode::AtCenter))
	{
		Mode = static_cast<EPCGDynMeshMergeMode>(Index);
	}
}

FText UPCGDynMeshMergeByDistanceSettings::GetBuilderInputRejectionReason() const
{
	return Mode == EPCGDynMeshMergeMode::ByDistance ? FText::GetEmpty() : LOCTEXT("BuilderRejected",
		"Merge at First / Last / Center matches the Groups pin to meshes by their @Data mesh ID, which a Builder does "
		"not have. Realize the Builder first.");
}

TArray<FPCGPinProperties> UPCGDynMeshMergeByDistanceSettings::InputPinProperties() const
{
	// Mutated data first (In), then the required Groups, then the optional Selector.
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	if (Mode != EPCGDynMeshMergeMode::ByDistance)
	{
		FPCGPinProperties Groups(PCGDynMeshMergeConstants::GroupsPin, EPCGDataType::Point, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true);
		Groups.SetRequiredPin();
#if WITH_EDITOR
		Groups.Tooltip = LOCTEXT("GroupsTooltip",
			"One point data per group of vertices to weld. Each point names a mesh vertex through Vertex Index Attribute; "
			"point order is selection order (first / last). With more than one mesh on In, each group's @Data mesh ID "
			"says which mesh it belongs to (DynMesh | To Points writes it).");
#endif
		Pins.Insert(MoveTemp(Groups), FMath::Min(1, Pins.Num()));
	}
	return Pins;
}

bool UPCGDynMeshMergeByDistanceSettings::GetRequiredSelectionDomain(
	UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Vertex;
	return true;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation>
UPCGDynMeshMergeByDistanceSettings::CreateProcessOperation(FPCGContext* Context) const
{
	TSharedPtr<FPCGUtilsDynMeshMergeByDistanceOperation> Operation =
		MakeShared<FPCGUtilsDynMeshMergeByDistanceOperation>();
	Operation->Mode = Mode;
	Operation->MergeDistance = MergeDistance;
	Operation->bAveragePosition = bAveragePosition;
	Operation->bAverageColors = bAverageColors;
	Operation->bWarnOnStaleGroups = bWarnOnStaleGroups;
	Operation->Identity = Identity;
	if (Mode == EPCGDynMeshMergeMode::ByDistance || !Context)
	{
		return Operation;
	}

	// The meshes on In, so groups can be checked against them here, once, rather than from each mesh's own run.
	TSet<int64> MeshIDs;
	int32 MeshCount = 0;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(GetMainInputPinLabel()))
	{
		if (const UPCGDynamicMeshData* MeshData = PCGDynMeshMergePrivate::MergeInputMesh(Input.Data))
		{
			MeshIDs.Add(PCGUtilsDynMeshIdentity::GetMeshID(*MeshData, Identity.MeshIDAttributeName));
			++MeshCount;
		}
	}

	if (VertexIndexAttribute.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoVertexIndexAttribute",
			"Vertex Index Attribute is None; expected the name of the integer point attribute holding each point's mesh vertex ID. No group was welded."), Context);
		return Operation;
	}
	FPCGAttributePropertyInputSelector Selector;
	Selector.SetAttributeName(VertexIndexAttribute);

	const TArray<FPCGTaggedData> GroupInputs = Context->InputData.GetInputsByPin(PCGDynMeshMergeConstants::GroupsPin);
	for (int32 DataIndex = 0; DataIndex < GroupInputs.Num(); ++DataIndex)
	{
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(GroupInputs[DataIndex].Data);
		if (!Points)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GroupNotPoints",
				"Groups input {0} is not point data; it was skipped."), FText::AsNumber(DataIndex)), Context);
			continue;
		}
		const int32 NumPoints = Points->GetNumPoints();
		if (NumPoints == 0)
		{
			continue;
		}
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Points, Selector);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Points, Selector);
		if (!Accessor || !Keys)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GroupMissingAttribute",
				"Groups input {0} has no point attribute '{1}' (Vertex Index Attribute); it was skipped."),
				FText::AsNumber(DataIndex), FText::FromName(VertexIndexAttribute)), Context);
			continue;
		}
		FPCGUtilsDynMeshMergeGroup Group;
		Group.DataIndex = DataIndex;
		Group.Vertices.SetNumUninitialized(NumPoints);
		if (!Accessor->GetRange<int32>(Group.Vertices, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GroupAttributeNotInteger",
				"Groups input {0}: point attribute '{1}' (Vertex Index Attribute) cannot be read as an integer; it was skipped."),
				FText::AsNumber(DataIndex), FText::FromName(VertexIndexAttribute)), Context);
			continue;
		}
		Group.bHasMeshID = PCGUtilsDynMeshIdentity::FindMeshID(*Points, Identity.MeshIDAttributeName, Group.MeshID);
		Group.OperationCount = PCGUtilsDynMeshIdentity::GetOperationCount(*Points, Identity.OperationCountAttributeName);

		if (!Group.bHasMeshID && MeshCount > 1)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GroupNeedsMeshID",
				"Groups input {0} has no @Data attribute '{1}' (Mesh ID Attribute Name) and there are {2} meshes on In, so it cannot be matched to one; it was skipped. Make the groups with DynMesh | To Points or Selection To Points, which write it."),
				FText::AsNumber(DataIndex), FText::FromName(Identity.MeshIDAttributeName), FText::AsNumber(MeshCount)), Context);
			continue;
		}
		if (Group.bHasMeshID && !MeshIDs.Contains(Group.MeshID))
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("GroupMatchesNoMesh",
				"Groups input {0} has mesh ID {1} ('{2}'), which none of the {3} meshes on In has; it was not used."),
				FText::AsNumber(DataIndex), FText::FromString(LexToString(Group.MeshID)), FText::FromName(Identity.MeshIDAttributeName),
				FText::AsNumber(MeshCount)), Context);
			continue;
		}
		Operation->Groups.Add(MoveTemp(Group));
	}
	return Operation;
}

FPCGElementPtr UPCGDynMeshMergeByDistanceSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshMergeByDistanceElement>();
}

bool FPCGUtilsDynMeshMergeByDistanceOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	check(Invocation.MeshData);
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;

	TSet<int32> CandidateVertices;
	const TSet<int32>* CandidateVerticesPtr = nullptr;
	if (Invocation.SelectionData)
	{
		for (const uint64 EncodedID : Invocation.SelectionData->GetSelection().Selection)
		{
			CandidateVertices.Add(static_cast<int32>(UE::Geometry::FGeoSelectionID(EncodedID).GeometryID));
		}
		CandidateVerticesPtr = &CandidateVertices;
	}

	// The identity is read from the untouched upstream data: the working copy is a new data object.
	const UPCGData& IdentitySource = Invocation.SourceMeshData
		? static_cast<const UPCGData&>(*Invocation.SourceMeshData) : static_cast<const UPCGData&>(*Invocation.MeshData);
	const int64 MeshID = PCGUtilsDynMeshIdentity::GetMeshID(IdentitySource, Identity.MeshIDAttributeName);
	const int32 MeshOperationCount = PCGUtilsDynMeshIdentity::GetOperationCount(IdentitySource, Identity.OperationCountAttributeName);

	PCGUtilsMeshWeld::FResult Result;
	int32 StaleGroups = 0;
	int32 StaleGroupCount = 0;
	Invocation.MeshData->GetMutableDynamicMesh()->EditMesh(
		[&](UE::Geometry::FDynamicMesh3& Mesh)
		{
			TArray<PCGUtilsMeshWeld::FCluster> Clusters;
			if (Mode == EPCGDynMeshMergeMode::ByDistance)
			{
				PCGUtilsMeshWeld::BuildDistanceClusters(Mesh, MergeDistance, CandidateVerticesPtr, bAveragePosition, Clusters);
			}
			else
			{
				for (const FPCGUtilsDynMeshMergeGroup& Group : Groups)
				{
					if (Group.bHasMeshID && Group.MeshID != MeshID)
					{
						continue;
					}
					if (Group.OperationCount != MeshOperationCount)
					{
						++StaleGroups;
						StaleGroupCount = Group.OperationCount;
					}

					PCGUtilsMeshWeld::FCluster Cluster;
					FVector3d Sum = FVector3d::Zero();
					int32 InvalidInGroup = 0;
					for (const int32 VertexID : Group.Vertices)
					{
						if (!Mesh.IsVertex(VertexID))
						{
							++InvalidInGroup;
						}
						else if (!CandidateVerticesPtr || CandidateVerticesPtr->Contains(VertexID))
						{
							Cluster.Vertices.Add(VertexID);
							Sum += Mesh.GetVertex(VertexID);
						}
					}
					Result.InvalidVertices += InvalidInGroup;
					if (Cluster.Vertices.Num() < 2)
					{
						continue;
					}
					Cluster.KeepVertex = Mode == EPCGDynMeshMergeMode::AtLast ? Cluster.Vertices.Last() : Cluster.Vertices[0];
					Cluster.Position = Mode == EPCGDynMeshMergeMode::AtCenter
						? Sum / static_cast<double>(Cluster.Vertices.Num()) : Mesh.GetVertex(Cluster.KeepVertex);
					Clusters.Add(MoveTemp(Cluster));
				}
			}

			PCGUtilsMeshWeld::FOptions Options;
			Options.bAverageColors = bAverageColors;
			const int32 InvalidBefore = Result.InvalidVertices;
			Result = PCGUtilsMeshWeld::MergeClusters(Mesh, Clusters, Options);
			Result.InvalidVertices += InvalidBefore;
		});

	const FText InputText = FText::AsNumber(Invocation.InputIndex);
	if (Mode != EPCGDynMeshMergeMode::ByDistance)
	{
		if (StaleGroups > 0 && bWarnOnStaleGroups)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("StaleGroups",
				"Merge: input {0} is at operation count {1} ('{2}'), but {3} of its groups were read at another count (one at {4}). A node between changed the mesh's topology, so their vertex IDs may name other vertices. The weld was still done."),
				InputText, FText::AsNumber(MeshOperationCount), FText::FromName(Identity.OperationCountAttributeName),
				FText::AsNumber(StaleGroups), FText::AsNumber(StaleGroupCount)), Invocation.Context);
		}
		if (Result.InvalidVertices > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidVertices",
				"Merge: {1} vertex IDs in the groups of input {0} are not vertices of that mesh; they were skipped."),
				InputText, FText::AsNumber(Result.InvalidVertices)), Invocation.Context);
		}
		if (Result.SharedVertices > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("SharedVertices",
				"Merge: {1} vertices of input {0} are in more than one group; each was welded with the first group that lists it."),
				InputText, FText::AsNumber(Result.SharedVertices)), Invocation.Context);
		}
		if (Result.UnmergedVertices > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnmergedVertices",
				"Merge: {1} vertices of input {0} were moved onto their group's position but left as separate vertices: welding them would put three triangles on one edge, or two triangles on the same vertices, which a DynMesh cannot hold."),
				InputText, FText::AsNumber(Result.UnmergedVertices)), Invocation.Context);
		}
	}
	UE_LOG(LogPCGUtilsDynMesh, Verbose, TEXT("DynMesh Merge: input %d, %d clusters, %d vertices welded, %d left coincident."),
		Invocation.InputIndex, Result.Clusters, Result.MergedVertices, Result.UnmergedVertices);
	return true;
}

#undef LOCTEXT_NAMESPACE
