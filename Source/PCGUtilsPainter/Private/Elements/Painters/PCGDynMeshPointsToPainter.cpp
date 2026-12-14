// Copyright Max Harris

#include "Elements/Painters/PCGDynMeshPointsToPainter.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Points/PCGUtilsElementReferences.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/ArchiveCrc32.h"
#include "Serialization/CustomVersion.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Points/PCGUtilsPointGrid.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshPointsToPainter"

namespace
{
	const FName PointsPinName = TEXT("Points");
	const FGuid VertexIDMappingVersion(0x925AF375, 0xD20347A1, 0xAB84F3BE, 0x108FDB52);
	FCustomVersionRegistration RegisterVertexIDMappingVersion(VertexIDMappingVersion, 1, TEXT("PCGUtilsPainterVertexIDMapping"));

	class FPointsToPainterOperation final : public FPCGUtilsDynMeshPainterOperation
	{
	public:
		explicit FPointsToPainterOperation(const UPCGDynMeshPointsToPainterFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) override
		{
			if (!FPCGUtilsDynMeshPainterOperation::Initialize(InPainterContext) || !Factory)
			{
				return false;
			}
			if (!InPainterContext.Mesh)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("NoCanonicalMesh", "Painter by Vertex ID has no canonical mesh to bind its point datasets to."),
					Context);
				return false;
			}
			if (!InPainterContext.bIsNativeDynMeshTarget)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("RequiresDynMesh", "Painter by Vertex ID requires a native DynMesh target. This target is a Static Mesh Component or point data, which DynMesh vertex IDs do not identify; no spatial projection is performed."),
					Context);
				return false;
			}
			if (Factory->bUseVertexIDs)
			{
				return InitializeByID(InPainterContext);
			}

			// Legacy point-order mode: one dataset per mesh, one point per vertex.
			if (InPainterContext.DataSetCount <= 0 ||
				Factory->PointDataSets.Num() != InPainterContext.DataSetCount)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("DataSetCountMismatch", "Painter by Vertex ID received {0} point datasets for {1} DynMesh inputs. The datasets must be paired one-to-one in matching order."),
					FText::AsNumber(Factory->PointDataSets.Num()),
					FText::AsNumber(InPainterContext.DataSetCount)), Context);
				return false;
			}
			if (!Factory->PointDataSets.IsValidIndex(InPainterContext.DataSetIndex))
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("InvalidDataSetIndex", "Painter by Vertex ID could not resolve the point dataset matching this DynMesh input."),
					Context);
				return false;
			}

			const UPCGBasePointData* PointData = Factory->PointDataSets[InPainterContext.DataSetIndex];
			if (!PointData || PointData->GetNumPoints() != InPainterContext.Mesh->VertexCount())
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("PointCountMismatch", "Painter by Vertex ID legacy point-order mode requires one point per DynMesh vertex. DynMesh input {0} has {1} vertices but its matching point dataset has {2} points."),
					FText::AsNumber(InPainterContext.DataSetIndex),
					FText::AsNumber(InPainterContext.Mesh->VertexCount()),
					FText::AsNumber(PointData ? PointData->GetNumPoints() : 0)), Context);
				return false;
			}
			if (!AddSource(PointData, InPainterContext.DataSetIndex))
			{
				return false;
			}

			bVertexIDsArePointIndices = InPainterContext.Mesh->IsCompactV();
			if (!bVertexIDsArePointIndices)
			{
				VertexToPointIndex.Init(INDEX_NONE, InPainterContext.Mesh->MaxVertexID());
				int32 PointIndex = 0;
				for (const int32 VertexID : InPainterContext.Mesh->VertexIndicesItr())
				{
					VertexToPointIndex[VertexID] = PointIndex++;
				}
			}
			return true;
		}

		virtual EPCGUtilsDynMeshPainterValueType GetOutputType() const override
		{
			return Factory && Factory->Mode == EPCGUtilsDynMeshPointsToPainterMode::Color
				? EPCGUtilsDynMeshPainterValueType::Color
				: EPCGUtilsDynMeshPainterValueType::Scalar;
		}

		virtual FPCGUtilsDynMeshPainterValue Evaluate(
			const FPCGUtilsDynMeshPainterSample& Sample) const override
		{
			const int32 PointIndex = bVertexIDsArePointIndices
				? Sample.VertexID
				: (VertexToPointIndex.IsValidIndex(Sample.VertexID)
					? VertexToPointIndex[Sample.VertexID] : INDEX_NONE);
			if (PointIndex == INDEX_NONE)
			{
				return GetOutputType() == EPCGUtilsDynMeshPainterValueType::Color
					? FPCGUtilsDynMeshPainterValue::MakeColor(
						FVector4f::Zero(), EPCGUtilsDynMeshPainterColorChannel::None)
					: FPCGUtilsDynMeshPainterValue::MakeScalar(0.0f);
			}
			const FSource& Source = Sources[VertexToSource.IsValidIndex(Sample.VertexID) ? VertexToSource[Sample.VertexID] : 0];

			if (GetOutputType() == EPCGUtilsDynMeshPainterValueType::Color)
			{
				FVector4 Value = FVector4::Zero();
				if (!Source.Accessor->Get<FVector4>(Value, PointIndex, *Source.Keys,
					EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
				{
					return FPCGUtilsDynMeshPainterValue::MakeColor(
						FVector4f::Zero(), EPCGUtilsDynMeshPainterColorChannel::None);
				}
				return FPCGUtilsDynMeshPainterValue::MakeColor(FVector4f(Value));
			}

			float Value = 0.0f;
			Source.Accessor->Get<float>(Value, PointIndex, *Source.Keys,
				EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
			return FPCGUtilsDynMeshPainterValue::MakeScalar(Value);
		}

	private:
		/** One point dataset this mesh reads values from. */
		struct FSource
		{
			TObjectPtr<const UPCGBasePointData> Data;
			int32 DataSetIndex = 0;
			TUniquePtr<const IPCGAttributeAccessor> Accessor;
			TUniquePtr<const IPCGAttributeAccessorKeys> Keys;
		};

		/** Adds PointData as a value source; false (logged) when the value selector cannot be read from it. */
		bool AddSource(const UPCGBasePointData* PointData, int32 DataSetIndex)
		{
			const FPCGAttributePropertyInputSelector FixedSelector = Factory->ValueSelector.CopyAndFixLast(PointData);
			FSource Source;
			Source.Data = PointData;
			Source.DataSetIndex = DataSetIndex;
			Source.Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(PointData, FixedSelector);
			Source.Keys = PCGAttributeAccessorHelpers::CreateConstKeys(PointData, FixedSelector);
			if (!Source.Accessor || !Source.Keys)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("InvalidValueSelector", "Painter by Vertex ID could not read selector '{0}' from point dataset {1}."),
					FText::FromString(Factory->ValueSelector.ToString()),
					FText::AsNumber(DataSetIndex)), Context);
				return false;
			}
			Sources.Add(MoveTemp(Source));
			return true;
		}

		/** ID modes: picks this mesh's points (by Mesh ID, or its dataset in order) and maps vertices to them. */
		bool InitializeByID(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext)
		{
			const UE::Geometry::FDynamicMesh3& Mesh = *InPainterContext.Mesh;
			const FText Node = LOCTEXT("NodeFromPoints", "Painter | From Points");

			// ---- Which datasets carry a Mesh ID ----
			const bool bCanRoute = !Factory->MeshIDAttribute.IsNone() && InPainterContext.MeshData != nullptr;
			const int64 MeshID = bCanRoute ? PCGUtilsDynMeshIdentity::GetMeshID(*InPainterContext.MeshData, Factory->MeshIDAttribute) : 0;
			FPCGUtilsElementReferenceRouter Router;
			Router.InitializeIds(MakeArrayView(&MeshID, 1), bCanRoute ? Factory->MeshIDAttribute : FName(), LOCTEXT("Producer", "DynMesh | To Points"));
			TArray<FPCGUtilsElementReferenceRouter::FPointDataIdentity> Identities;
			Identities.SetNum(Factory->PointDataSets.Num());
			int32 FirstWith = INDEX_NONE;
			int32 FirstWithout = INDEX_NONE;
			for (int32 Index = 0; Index < Factory->PointDataSets.Num(); ++Index)
			{
				const UPCGBasePointData* PointData = Factory->PointDataSets[Index];
				if (!PointData)
				{
					continue;
				}
				FText Error;
				if (!Router.ResolveIdentity(*PointData, Index, Node, Identities[Index], Error))
				{
					PCGLog::LogErrorOnGraph(Error, Context);
					return false;
				}
				int32& First = Identities[Index].HasIdentity() ? FirstWith : FirstWithout;
				First = First == INDEX_NONE ? Index : First;
			}
			if (FirstWith != INDEX_NONE && FirstWithout != INDEX_NONE)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MixedIdentity",
					"{0}: point dataset {1} carries '{2}' (Mesh ID Attribute) and point dataset {3} does not. Either every dataset "
					"carries it (points are then matched to meshes by ID) or none does (datasets are then paired with meshes in order)."),
					Node, FText::AsNumber(FirstWith), FText::FromName(Factory->MeshIDAttribute), FText::AsNumber(FirstWithout)), Context);
				return false;
			}
			const bool bRouted = FirstWith != INDEX_NONE;

			// ---- The datasets this mesh reads ----
			TArray<int32> DataSets;
			if (bRouted)
			{
				for (int32 Index = 0; Index < Factory->PointDataSets.Num(); ++Index)
				{
					if (Factory->PointDataSets[Index])
					{
						DataSets.Add(Index);
					}
				}
			}
			else
			{
				if (InPainterContext.DataSetCount <= 0 ||
					Factory->PointDataSets.Num() != InPainterContext.DataSetCount)
				{
					PCGLog::LogErrorOnGraph(FText::Format(
						LOCTEXT("DataSetCountMismatch", "Painter by Vertex ID received {0} point datasets for {1} DynMesh inputs. The datasets must be paired one-to-one in matching order."),
						FText::AsNumber(Factory->PointDataSets.Num()),
						FText::AsNumber(InPainterContext.DataSetCount)), Context);
					return false;
				}
				if (!Factory->PointDataSets.IsValidIndex(InPainterContext.DataSetIndex) || !Factory->PointDataSets[InPainterContext.DataSetIndex])
				{
					PCGLog::LogErrorOnGraph(
						LOCTEXT("InvalidDataSetIndex", "Painter by Vertex ID could not resolve the point dataset matching this DynMesh input."),
						Context);
					return false;
				}
				DataSets.Add(InPainterContext.DataSetIndex);
			}

			// ---- The PolyGroup layer ----
			const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = nullptr;
			if (!Factory->PolyGroupLayerName.IsNone())
			{
				if (const UE::Geometry::FDynamicMeshAttributeSet* Attributes = Mesh.Attributes())
				{
					for (int32 LayerIndex = 0; LayerIndex < Attributes->NumPolygroupLayers(); ++LayerIndex)
					{
						if (Attributes->GetPolygroupLayer(LayerIndex)->GetName() == Factory->PolyGroupLayerName)
						{
							Layer = Attributes->GetPolygroupLayer(LayerIndex);
							break;
						}
					}
				}
			}

			// ---- How the points find what they paint ----
			EPCGUtilsDynMeshPointsToPainterIDType Type = Factory->IDType;
			if (Type == EPCGUtilsDynMeshPointsToPainterIDType::Automatic)
			{
				// Every dataset this mesh reads must carry the attribute for it to be used.
				auto AllCarry = [this, &DataSets](FName Attribute)
				{
					if (Attribute.IsNone() || DataSets.IsEmpty())
					{
						return false;
					}
					for (const int32 DataSet : DataSets)
					{
						const UPCGMetadata* Metadata = Factory->PointDataSets[DataSet]->ConstMetadata();
						const FPCGMetadataDomain* Elements = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
						if (!Elements || !Elements->HasAttribute(Attribute))
						{
							return false;
						}
					}
					return true;
				};
				const bool bMeshHasGroups = Factory->PolyGroupLayerName.IsNone() ? Mesh.HasTriangleGroups() : Layer != nullptr;
				Type = AllCarry(Factory->VertexIDAttribute) ? EPCGUtilsDynMeshPointsToPainterIDType::VertexIDs
					: (bMeshHasGroups && AllCarry(Factory->PolyGroupIDAttribute)) ? EPCGUtilsDynMeshPointsToPainterIDType::PolyGroupIDs
					: EPCGUtilsDynMeshPointsToPainterIDType::NearestPoint;
			}
			const bool bGroups = Type == EPCGUtilsDynMeshPointsToPainterIDType::PolyGroupIDs;

			VertexToPointIndex.Init(INDEX_NONE, Mesh.MaxVertexID());
			VertexToSource.Init(0, Mesh.MaxVertexID());
			bVertexIDsArePointIndices = false;

			if (Type == EPCGUtilsDynMeshPointsToPainterIDType::NearestPoint)
			{
				// Each vertex takes the value of the nearest of this mesh's points, in world space.
				TArray<FVector> Positions;
				TArray<TPair<int32, int32>> Owners;
				int32 NumSeen = 0;
				for (const int32 DataSet : DataSets)
				{
					const UPCGBasePointData* PointData = Factory->PointDataSets[DataSet];
					const FPCGUtilsElementReferenceRouter::FPointDataIdentity& Identity = Identities[DataSet];
					NumSeen += PointData->GetNumPoints();
					if (PointData->GetNumPoints() == 0 || (bRouted && !Identity.PerPoint && Identity.DataLevel != MeshID))
					{
						continue;
					}
					if (!AddSource(PointData, DataSet))
					{
						return false;
					}
					const TConstPCGValueRange<int64> Entries = PointData->GetConstMetadataEntryValueRange();
					const TConstPCGValueRange<FTransform> Transforms = PointData->GetConstTransformValueRange();
					for (int32 PointIndex = 0; PointIndex < PointData->GetNumPoints(); ++PointIndex)
					{
						if (!bRouted || Identity.GetId(Entries[PointIndex]) == MeshID)
						{
							Positions.Add(Transforms[PointIndex].GetLocation());
							Owners.Emplace(Sources.Num() - 1, PointIndex);
						}
					}
				}
				if (Positions.IsEmpty())
				{
					if (bRouted && NumSeen > 0)
					{
						PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoPointsForMeshNearest",
							"{0}: none of its {1} point(s) carry the Mesh ID of DynMesh input {2} ({3}) in '{4}' (Mesh ID Attribute), so that "
							"mesh is not painted. Set Mesh ID Attribute to None to use every point on every mesh."),
							Node, FText::AsNumber(NumSeen), FText::AsNumber(InPainterContext.DataSetIndex), FText::AsNumber(MeshID),
							FText::FromName(Factory->MeshIDAttribute)), Context);
					}
					return true;
				}
				FPCGUtilsPointGrid Grid;
				Grid.Build(Positions);
				for (const int32 VertexID : Mesh.VertexIndicesItr())
				{
					double Distance = 0.0;
					const int32 Nearest = Grid.FindNearest(InPainterContext.LocalToWorld.TransformPosition(FVector(Mesh.GetVertex(VertexID))), 0.0, Distance);
					if (Nearest != INDEX_NONE)
					{
						VertexToSource[VertexID] = Owners[Nearest].Key;
						VertexToPointIndex[VertexID] = Owners[Nearest].Value;
					}
				}
				return true;
			}

			if (bGroups && !Factory->PolyGroupLayerName.IsNone())
			{
				if (!Layer)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingLayer",
						"{0}: DynMesh input {1} has no PolyGroup layer named '{2}' (PolyGroup Layer Name). GC | To DynMesh writes "
						"'GC_Bone' when Set Polygroup Per Bone is on; set the name to None to use the mesh's default PolyGroups."),
						Node, FText::AsNumber(InPainterContext.DataSetIndex), FText::FromName(Factory->PolyGroupLayerName)), Context);
					return false;
				}
			}
			else if (bGroups && !Mesh.HasTriangleGroups())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoDefaultGroups",
					"{0}: PolyGroup Layer Name is None, but DynMesh input {1} has no default PolyGroups."),
					Node, FText::AsNumber(InPainterContext.DataSetIndex)), Context);
				return false;
			}

			// ---- Points to elements ----
			const FName IDAttribute = bGroups ? Factory->PolyGroupIDAttribute : Factory->VertexIDAttribute;
			if (IDAttribute.IsNone())
			{
				PCGLog::LogErrorOnGraph(bGroups
					? FText::Format(LOCTEXT("NoGroupIDName", "{0}: PolyGroup ID Attribute is None; it must name an integer point attribute."), Node)
					: LOCTEXT("MissingVertexIDs", "Painter by Vertex ID requires its configured integer Vertex ID attribute."), Context);
				return false;
			}
			TMap<int32, TPair<int32, int32>> GroupToPoint;
			int32 NumPointsSeen = 0;
			int32 NumPointsForThisMesh = 0;

			for (const int32 DataSet : DataSets)
			{
				const UPCGBasePointData* PointData = Factory->PointDataSets[DataSet];
				const FPCGUtilsElementReferenceRouter::FPointDataIdentity& Identity = Identities[DataSet];
				// A dataset stamped once on @Data for another mesh has nothing for this one.
				if (bRouted && !Identity.PerPoint && Identity.DataLevel != MeshID)
				{
					NumPointsSeen += PointData->GetNumPoints();
					continue;
				}
				FPCGAttributePropertyInputSelector IDSelector;
				IDSelector.SetAttributeName(IDAttribute);
				const TUniquePtr<const IPCGAttributeAccessor> IDAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(PointData, IDSelector);
				const TUniquePtr<const IPCGAttributeAccessorKeys> IDKeys = PCGAttributeAccessorHelpers::CreateConstKeys(PointData, IDSelector);
				if (!IDAccessor || !IDKeys)
				{
					PCGLog::LogErrorOnGraph(bGroups
						? FText::Format(LOCTEXT("MissingGroupIDs",
							"{0}: point dataset {1} has no attribute '{2}' (PolyGroup ID Attribute). GC | Bones To Points writes 'GC_BoneIndex'."),
							Node, FText::AsNumber(DataSet), FText::FromName(IDAttribute))
						: LOCTEXT("MissingVertexIDs", "Painter by Vertex ID requires its configured integer Vertex ID attribute."), Context);
					return false;
				}
				if (!AddSource(PointData, DataSet))
				{
					return false;
				}
				const int32 SourceIndex = Sources.Num() - 1;
				const TConstPCGValueRange<int64> Entries = PointData->GetConstMetadataEntryValueRange();

				for (int32 PointIndex = 0; PointIndex < PointData->GetNumPoints(); ++PointIndex)
				{
					++NumPointsSeen;
					if (bRouted && Identity.GetId(Entries[PointIndex]) != MeshID)
					{
						continue;
					}
					++NumPointsForThisMesh;
					int32 ID = INDEX_NONE;
					const bool bRead = IDAccessor->Get<int32>(ID, PointIndex, *IDKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
					if (bGroups)
					{
						if (!bRead)
						{
							PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("GroupIDType",
								"{0}: attribute '{1}' (PolyGroup ID Attribute) on point {2} of point dataset {3} cannot be read as an integer."),
								Node, FText::FromName(IDAttribute), FText::AsNumber(PointIndex), FText::AsNumber(DataSet)), Context);
							return false;
						}
						if (const TPair<int32, int32>* Existing = GroupToPoint.Find(ID))
						{
							PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DuplicateGroupID",
								"{0}: PolyGroup ID {1} is given twice for DynMesh input {2}: by point {3} of point dataset {4} and by point {5} "
								"of point dataset {6}. Each PolyGroup takes its value from one point."),
								Node, FText::AsNumber(ID), FText::AsNumber(InPainterContext.DataSetIndex), FText::AsNumber(Existing->Value),
								FText::AsNumber(Sources[Existing->Key].DataSetIndex), FText::AsNumber(PointIndex), FText::AsNumber(DataSet)), Context);
							return false;
						}
						GroupToPoint.Add(ID, TPair<int32, int32>(SourceIndex, PointIndex));
						continue;
					}
					if (!bRead || !Mesh.IsVertex(ID) || VertexToPointIndex[ID] != INDEX_NONE)
					{
						PCGLog::LogErrorOnGraph(LOCTEXT("InvalidVertexIDs", "Painter by Vertex ID requires unique, valid integer IDs belonging to the target DynMesh."), Context);
						return false;
					}
					VertexToPointIndex[ID] = PointIndex;
					VertexToSource[ID] = SourceIndex;
				}
			}

			if (bRouted && NumPointsForThisMesh == 0 && NumPointsSeen > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoPointsForMesh",
					"{0}: none of its {1} point(s) carry the Mesh ID of DynMesh input {2} ({3}) in '{4}' (Mesh ID Attribute), so that "
					"mesh is not painted. The points were made from another mesh, or the mesh got a new ID after the points were made "
					"(it passed a node that does not keep '{4}'). Set Mesh ID Attribute to None to pair datasets with meshes in order."),
					Node, FText::AsNumber(NumPointsSeen), FText::AsNumber(InPainterContext.DataSetIndex), FText::AsNumber(MeshID),
					FText::FromName(Factory->MeshIDAttribute)), Context);
			}

			if (bGroups)
			{
				// A vertex shared by triangles of several groups takes the value of its lowest triangle ID that has a point.
				for (const int32 VertexID : Mesh.VertexIndicesItr())
				{
					int32 BestTriangle = INDEX_NONE;
					const TPair<int32, int32>* Best = nullptr;
					for (const int32 TriangleID : Mesh.VtxTrianglesItr(VertexID))
					{
						if (BestTriangle != INDEX_NONE && TriangleID > BestTriangle)
						{
							continue;
						}
						const int32 Group = Layer ? Layer->GetValue(TriangleID) : Mesh.GetTriangleGroup(TriangleID);
						if (const TPair<int32, int32>* Found = GroupToPoint.Find(Group))
						{
							BestTriangle = TriangleID;
							Best = Found;
						}
					}
					if (Best)
					{
						VertexToSource[VertexID] = Best->Key;
						VertexToPointIndex[VertexID] = Best->Value;
					}
				}
			}
			return true;
		}

		TObjectPtr<const UPCGDynMeshPointsToPainterFactoryData> Factory;
		TArray<FSource> Sources;
		bool bVertexIDsArePointIndices = true;
		TArray<int32> VertexToPointIndex;
		/** Per vertex, the index in Sources its point belongs to. Empty in legacy point-order mode (one source). */
		TArray<int32> VertexToSource;
	};
}

TSharedPtr<FPCGUtilsDynMeshPainterOperation>
UPCGDynMeshPointsToPainterFactoryData::CreateOperationInternal() const
{
	return MakeShared<FPointsToPainterOperation>(this);
}

void UPCGDynMeshPointsToPainterFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}

	uint8 ModeValue = static_cast<uint8>(Mode);
	Ar << ModeValue;
	ValueSelector.AddToCrc(Ar);
	bool bUseIDs = bUseVertexIDs;
	FName IDAttribute = VertexIDAttribute;
	Ar << bUseIDs;
	Ar << IDAttribute;
	uint8 IDTypeValue = static_cast<uint8>(IDType);
	FName GroupAttribute = PolyGroupIDAttribute;
	FName GroupLayer = PolyGroupLayerName;
	FName MeshAttribute = MeshIDAttribute;
	Ar << IDTypeValue;
	Ar << GroupAttribute;
	Ar << GroupLayer;
	Ar << MeshAttribute;
	TArray<uint32> OrderedDataCrcs;
	OrderedDataCrcs.Reserve(PointDataSets.Num());
	for (const UPCGBasePointData* PointData : PointDataSets)
	{
		OrderedDataCrcs.Add(PointData ? PointData->GetOrComputeCrc(true).GetValue() : 0);
	}
	Ar << OrderedDataCrcs;
}

UPCGDynMeshPointsToPainterProviderSettings::UPCGDynMeshPointsToPainterProviderSettings()
{
	ScalarValueSelector.SetPointProperty(EPCGPointProperties::Density);
	ColorValueSelector.SetPointProperty(EPCGPointProperties::Color);
}

void UPCGDynMeshPointsToPainterProviderSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(VertexIDMappingVersion);
	Super::Serialize(Ar);
	if (Ar.IsLoading() && Ar.CustomVer(VertexIDMappingVersion) < 1)
	{
		bUseVertexIDs = false;
	}
	if (Ar.IsLoading() && Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::PointIDNodesMatchMeshID)
	{
		// Saved before matching by Mesh ID and Find By existed: keep pairing datasets with meshes in order, by vertex ID.
		MeshIDAttribute = NAME_None;
		IDType = EPCGUtilsDynMeshPointsToPainterIDType::VertexIDs;
	}
}

#if WITH_EDITOR
FText UPCGDynMeshPointsToPainterProviderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Painter | From Points");
}

FText UPCGDynMeshPointsToPainterProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Maps the values of points back onto the mesh they were made from. Automatic: by vertex ID when the points carry one (DynMesh | To Points), else by PolyGroup ID (the points of GC | Bones To Points paint each piece of a mesh from GC | To DynMesh), else each vertex takes the value of its nearest point. Points that carry a Mesh ID go to their own mesh; otherwise datasets pair one-to-one with the painted meshes in order. A vertex no point names gets zero scalar influence or undefined color channels.");
}

FString UPCGDynMeshPointsToPainterProviderSettings::GetAdditionalTitleInformation() const
{
	return Mode == EPCGUtilsDynMeshPointsToPainterMode::Color
		? ColorValueSelector.ToString() : ScalarValueSelector.ToString();
}
#endif

FName UPCGDynMeshPointsToPainterProviderSettings::GetMainOutputPin() const
{
	return PCGUtilsDynMeshPainterConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGDynMeshPointsToPainterProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGDynMeshPointsToPainterProviderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PointsPinName, EPCGDataType::Point, true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshPointsToPainterProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	TArray<TObjectPtr<const UPCGBasePointData>> PointDataSets;
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PointsPinName))
	{
		if (const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Input.Data))
		{
			PointDataSets.Add(PointData);
		}
	}
	if (PointDataSets.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("MissingPoints", "Painter by Vertex ID requires point data on its Points pin."), InContext);
		return nullptr;
	}

	UPCGDynMeshPointsToPainterFactoryData* Factory = InFactory
		? Cast<UPCGDynMeshPointsToPainterFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshPointsToPainterFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->bUseVertexIDs = bUseVertexIDs;
	Factory->VertexIDAttribute = VertexIDAttribute;
	Factory->IDType = IDType;
	Factory->PolyGroupIDAttribute = PolyGroupIDAttribute;
	Factory->PolyGroupLayerName = PolyGroupLayerName;
	Factory->MeshIDAttribute = MeshIDAttribute;
	Factory->PointDataSets = MoveTemp(PointDataSets);
	Factory->Mode = Mode;
	Factory->ValueSelector = Mode == EPCGUtilsDynMeshPointsToPainterMode::Color
		? ColorValueSelector : ScalarValueSelector;
	return Super::CreateFactory(InContext, Factory);
}

bool UPCGDynMeshPointsToPainterFactoryData::CanEvaluateDeferred(FText& OutReason) const
{
	OutReason = LOCTEXT("PairedByInput", "Painter | By Vertex ID pairs each point dataset with one DynMesh input of the painting node, in order, and a Builder chain paints each realised seed on its own, so the pairing does not exist there.");
	return false;
}

#undef LOCTEXT_NAMESPACE
