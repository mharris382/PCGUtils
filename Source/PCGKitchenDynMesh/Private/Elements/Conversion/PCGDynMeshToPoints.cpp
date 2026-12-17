#include "Elements/Conversion/PCGDynMeshToPoints.h"

#include "PCGPin.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointData.h"
#include "Data/PCGPointArrayData.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Utils/PCGLogErrors.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshToPointsElement"

using namespace UE::Geometry;

void UPCGDynMeshToPointsSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bOutputToWorldSpace, /*bOldDefault=*/true);
}

TArray<FPCGPinProperties> UPCGDynMeshToPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Props;
	// DynMesh or Builder: a Builder is realised as authored (Builder Space) and converted exactly as that mesh would be.
	FPCGDataTypeIdentifier InputTypes(EPCGDataType::DynamicMesh);
	InputTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	Props.Emplace_GetRef(PCGDynMeshToPointsConstants::InDynamicMeshLabel, InputTypes, true, false).SetRequiredPin();
	return Props;
}

TArray<FPCGPinProperties> UPCGDynMeshToPointsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Props;
	Props.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, false);
	return Props;
}

FPCGElementPtr UPCGDynMeshToPointsSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshToPointsElement>();
}

FPCGContext* FPCGDynMeshToPointsElement::CreateContext()
{
	return new FPCGDynMeshToPointsContext();
}

namespace
{
	template<typename OverlayType, typename ValueType>
	ValueType DynMeshToPointsGetFirstVertexOverlayElement(
		const FDynamicMesh3* Mesh,
		const OverlayType* Overlay,
		const int32 VID,
		const ValueType& DefaultValue,
		FIndex2i* OutTriangleCorner = nullptr)
	{
		if (!Mesh || !Overlay)
		{
			return DefaultValue;
		}

		ValueType Result = DefaultValue;
		bool bFound = false;

		Mesh->EnumerateVertexTriangles(VID, [&](int32 TID)
		{
			if (bFound || !Overlay->IsSetTriangle(TID))
			{
				return;
			}

			const FIndex3i TriVerts = Mesh->GetTriangle(TID);
			const FIndex3i TriElems = Overlay->GetTriangle(TID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (TriVerts[Corner] == VID && Overlay->IsElement(TriElems[Corner]))
				{
					Result = Overlay->GetElement(TriElems[Corner]);
					if (OutTriangleCorner)
					{
						*OutTriangleCorner = FIndex2i(TID, Corner);
					}
					bFound = true;
					break;
				}
			}
		});

		return Result;
	}
}

bool FPCGDynMeshToPointsElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshToPointsElement::ExecuteInternal);

	check(InContext);
	const UPCGDynMeshToPointsSettings* Settings =
		InContext->GetInputSettings<UPCGDynMeshToPointsSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> MeshInputs =
		InContext->InputData.GetInputsByPin(PCGDynMeshToPointsConstants::InDynamicMeshLabel);

	if (MeshInputs.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingInput", "DynMeshToPoints: missing Dynamic Mesh input."), InContext);
		return true;
	}

	for (const FPCGTaggedData& Input : MeshInputs)
	{
		const UPCGDynamicMeshData* InMeshData = Cast<const UPCGDynamicMeshData>(Input.Data);
		// A Builder is realised here exactly as Copy Builders (No Seeds) realises it alone: the same build context, and
		// the realised mesh used as built, so the vertex IDs, order and attributes below are the ones that node emits.
		FPCGUtilsDynMeshBuildResult BuilderResult;
		if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<const UPCGUtilsDynMeshBuilderFactoryData>(Input.Data))
		{
			if (!PCGUtilsDynMeshBuilderRealization::BuildAuthored(InContext, *Builder, Settings->BuilderSpace,
				LOCTEXT("NodeName", "DynMesh | To Points"), BuilderResult))
			{
				continue;
			}
			InMeshData = BuilderResult.MeshData;
		}
		if (!InMeshData)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("BadInput", "DynMesh | To Points: input is neither DynMesh data nor a Builder, skipping."), InContext);
			continue;
		}

		const FDynamicMesh3* Mesh = InMeshData->GetDynamicMesh()
			? InMeshData->GetDynamicMesh()->GetMeshPtr()
			: nullptr;

		if (!Mesh)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("NullMesh", "DynMeshToPoints: source mesh is null, skipping."), InContext);
			continue;
		}

		const FTransform MeshToOutput = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
			InContext, InMeshData, Settings->bConvertWorldToLocal);

		const FDynamicMeshNormalOverlay* NormalOverlay = nullptr;
		const FDynamicMeshNormalOverlay* TangentOverlay = nullptr;
		const FDynamicMeshColorOverlay* ColorOverlay = nullptr;

		if (Mesh->HasAttributes())
		{
			const FDynamicMeshAttributeSet* Attributes = Mesh->Attributes();
			NormalOverlay = Attributes ? Attributes->PrimaryNormals() : nullptr;
			TangentOverlay = Attributes ? Attributes->PrimaryTangents() : nullptr;
			ColorOverlay = Attributes ? Attributes->PrimaryColors() : nullptr;
		}

		const bool bTriangles = Settings->Mode == EPCGDynMeshToPointsMode::Triangles;
		const int32 NumElements = bTriangles ? Mesh->TriangleCount() : Mesh->VertexCount();

		UPCGPointData* PointData = NewObject<UPCGPointData>();
		TArray<FPCGPoint>& Points = PointData->GetMutablePoints();
		Points.Reserve(NumElements);
		// The mesh element each point was made from, for the ID attribute.
		TArray<int32> ElementIDs;
		ElementIDs.Reserve(NumElements);
		UPCGPointArrayData* PointArrayData = NewObject<UPCGPointArrayData>();
		PointArrayData->SetNumPoints(NumElements);

		auto AddPoint = [&Points, &ElementIDs, &MeshToOutput](int32 ElementID, const FVector3d& Position, FVector3f Normal, const FVector3f& Tangent, const FVector4f& Color)
		{
			if (Normal.ContainsNaN() || !Normal.Normalize())
			{
				Normal = FVector3f::UnitZ();
			}
			FPCGPoint& Point = Points.Emplace_GetRef();
			Point.Transform = PCGUtilsDynMeshSpaceHelpers::TransformSurfaceFrameToWorld(
				MeshToOutput, FVector(Position), FVector(Normal), FVector(Tangent));
			Point.Color = FVector4(Color.X, Color.Y, Color.Z, Color.W);
			Point.SetExtents(FVector::ZeroVector);
			Point.Density = 1.0f;
			ElementIDs.Add(ElementID);
		};

		if (bTriangles)
		{
			for (const int32 TID : Mesh->TriangleIndicesItr())
			{
				// The face's own normal: corner normals belong to the vertices and differ across a smooth face.
				const FVector3f Normal = FVector3f(Mesh->GetTriNormal(TID));

				FVector3f Tangent = FVector3f::ZeroVector;
				if (TangentOverlay && TangentOverlay->IsSetTriangle(TID))
				{
					const FIndex3i Elements = TangentOverlay->GetTriangle(TID);
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						if (TangentOverlay->IsElement(Elements[Corner]))
						{
							Tangent += TangentOverlay->GetElement(Elements[Corner]);
						}
					}
				}

				FVector4f Color(1.0f, 1.0f, 1.0f, 1.0f);
				if (ColorOverlay && ColorOverlay->IsSetTriangle(TID))
				{
					const FIndex3i Elements = ColorOverlay->GetTriangle(TID);
					Color = (ColorOverlay->GetElement(Elements.A) + ColorOverlay->GetElement(Elements.B) + ColorOverlay->GetElement(Elements.C)) / 3.0f;
				}
				else if (!ColorOverlay && Mesh->HasVertexColors())
				{
					const FIndex3i Vertices = Mesh->GetTriangle(TID);
					const FVector3f Average = (Mesh->GetVertexColor(Vertices.A) + Mesh->GetVertexColor(Vertices.B) + Mesh->GetVertexColor(Vertices.C)) / 3.0f;
					Color = FVector4f(Average.X, Average.Y, Average.Z, 1.0f);
				}

				AddPoint(TID, Mesh->GetTriCentroid(TID), Normal, Tangent, Color);
			}
		}
		else
		{
			for (const int32 VID : Mesh->VertexIndicesItr())
			{
				FIndex2i NormalCorner(INDEX_NONE, INDEX_NONE);
				const FVector3f Normal = NormalOverlay
					? DynMeshToPointsGetFirstVertexOverlayElement(Mesh, NormalOverlay, VID, FVector3f::UnitZ(), &NormalCorner)
					: (Mesh->HasVertexNormals() ? Mesh->GetVertexNormal(VID) : FVector3f::UnitZ());

				FVector3f Tangent = FVector3f::ZeroVector;
				if (TangentOverlay)
				{
					// One point represents a vertex, including at seams. Keep its frame on the same face corner.
					if (NormalCorner.A != INDEX_NONE)
					{
						if (TangentOverlay->IsSetTriangle(NormalCorner.A))
						{
							const int32 ElementID = TangentOverlay->GetTriangle(NormalCorner.A)[NormalCorner.B];
							if (TangentOverlay->IsElement(ElementID))
							{
								Tangent = TangentOverlay->GetElement(ElementID);
							}
						}
					}
					else
					{
						Tangent = DynMeshToPointsGetFirstVertexOverlayElement(Mesh, TangentOverlay, VID, FVector3f::ZeroVector);
					}
				}

				const FVector3f VertexColor = Mesh->HasVertexColors() ? Mesh->GetVertexColor(VID) : FVector3f::One();
				const FVector4f Color = ColorOverlay
					? DynMeshToPointsGetFirstVertexOverlayElement(Mesh, ColorOverlay, VID, FVector4f(1.0f, 1.0f, 1.0f, 1.0f))
					: FVector4f(VertexColor.X, VertexColor.Y, VertexColor.Z, 1.0f);

				AddPoint(VID, Mesh->GetVertex(VID), Normal, Tangent, Color);
			}
		}

		TArray<int> PointIndices;
		PointIndices.Reserve(Points.Num());
		for (int i = 0; i < Points.Num(); ++i)
		{
			PointIndices.Add(i);
		}
		PointArrayData->SetPointsFrom(PointData, PointIndices);

		UPCGMetadata* Metadata = PointArrayData->MutableMetadata();
		FPCGMetadataDomain* ElementsDomain = Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;

		// Writes one point attribute, a value per point from the mesh element (vertex or triangle) the point stands for.
		auto WriteAttribute = [&](const FText& SettingName, FName Name, auto DefaultValue, auto&& GetValue)
		{
			using ValueType = decltype(DefaultValue);
			if (!ElementsDomain)
			{
				return;
			}
			if (Name.IsNone())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("AttributeNameNone",
					"DynMesh | To Points: {0} is None while its switch is on; that attribute was not written."), SettingName), InContext);
				return;
			}
			FPCGMetadataAttribute<ValueType>* Attribute = ElementsDomain->FindOrCreateAttribute<ValueType>(Name, DefaultValue, false, true);
			if (!Attribute)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("AttributeNotCreated",
					"DynMesh | To Points: could not create point attribute '{1}' ({0}): the name is not a valid attribute name, or another setting of this node already writes it with a different type."),
					SettingName, FText::FromName(Name)), InContext);
				return;
			}
			auto MetadataEntries = PointArrayData->GetMetadataEntryValueRange();
			for (int32 PointIndex = 0; PointIndex < ElementIDs.Num(); ++PointIndex)
			{
				ElementsDomain->InitializeOnSet(MetadataEntries[PointIndex]);
				Attribute->SetValue(MetadataEntries[PointIndex], GetValue(ElementIDs[PointIndex]));
			}
		};

		// The triangle a point's material and UVs come from: itself, or a vertex's lowest-ID triangle.
		auto ElementTriangle = [Mesh, bTriangles](int32 ElementID)
		{
			if (bTriangles)
			{
				return ElementID;
			}
			int32 Lowest = INDEX_NONE;
			Mesh->EnumerateVertexTriangles(ElementID, [&Lowest](int32 TID)
			{
				Lowest = Lowest == INDEX_NONE ? TID : FMath::Min(Lowest, TID);
			});
			return Lowest;
		};

		if (bTriangles ? Settings->bOutputTriangleId : Settings->bOutputVertexIndex)
		{
			WriteAttribute(bTriangles ? LOCTEXT("TriangleIdSetting", "Triangle Id Attribute") : LOCTEXT("VertexIndexSetting", "Vertex Index Attribute"),
				bTriangles ? Settings->TriangleIdAttribute : Settings->VertexIndexAttribute, int32(INDEX_NONE),
				[](int32 ElementID) { return ElementID; });
		}

		const bool bMeshIsClosed = PCGUtilsDynMeshProperties::IsClosed(*Mesh);
		if (Settings->bWriteIsBoundary && (Settings->bAlwaysWriteIsBoundary || !bMeshIsClosed))
		{
			WriteAttribute(LOCTEXT("IsBoundarySetting", "Is Boundary Attribute"), Settings->IsBoundaryAttribute, false,
				[Mesh, bTriangles](int32 ElementID)
				{
					if (!bTriangles)
					{
						return Mesh->IsBoundaryVertex(ElementID);
					}
					const FIndex3i Edges = Mesh->GetTriEdges(ElementID);
					return Mesh->IsBoundaryEdge(Edges.A) || Mesh->IsBoundaryEdge(Edges.B) || Mesh->IsBoundaryEdge(Edges.C);
				});
		}

		const FDynamicMeshAttributeSet* MeshAttributes = Mesh->HasAttributes() ? Mesh->Attributes() : nullptr;
		if (Settings->bWriteMaterialAttribute && (Settings->bWriteMaterialID || Settings->bWriteMaterialAssignments))
		{
			const FDynamicMeshMaterialAttribute* MaterialIDs = MeshAttributes && MeshAttributes->HasMaterialID() ? MeshAttributes->GetMaterialID() : nullptr;
			// A mesh without material IDs has every triangle on material 0.
			auto MaterialIDOf = [&ElementTriangle, MaterialIDs](int32 ElementID)
			{
				const int32 TID = ElementTriangle(ElementID);
				return TID == INDEX_NONE ? int32(INDEX_NONE) : (MaterialIDs ? MaterialIDs->GetValue(TID) : 0);
			};
			if (Settings->bWriteMaterialID)
			{
				WriteAttribute(LOCTEXT("MaterialIDSetting", "Material ID Attribute"), Settings->MaterialIDAttribute, int32(INDEX_NONE), MaterialIDOf);
			}
			if (Settings->bWriteMaterialAssignments)
			{
				const TArray<TObjectPtr<UMaterialInterface>>& Materials = InMeshData->GetMaterials();
				WriteAttribute(LOCTEXT("MaterialAssignmentSetting", "Material Assignment Attribute"), Settings->MaterialAssignmentAttribute, FSoftObjectPath(),
					[&MaterialIDOf, &Materials](int32 ElementID)
					{
						const int32 MaterialID = MaterialIDOf(ElementID);
						return Materials.IsValidIndex(MaterialID) ? FSoftObjectPath(Materials[MaterialID].Get()) : FSoftObjectPath();
					});
			}
		}

		if (Settings->bWriteUVChannelAttributes)
		{
			const int32 NumUVLayers = MeshAttributes ? MeshAttributes->NumUVLayers() : 0;
			for (int32 EntryIndex = 0; EntryIndex < Settings->UVChannelAttributes.Num(); ++EntryIndex)
			{
				const FPCGDynMeshToPointsUVChannel& Entry = Settings->UVChannelAttributes[EntryIndex];
				if (Entry.AttributeName.IsNone())
				{
					continue;
				}
				if (Entry.Channel < 0 || Entry.Channel >= NumUVLayers)
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MissingUVChannel",
						"DynMesh | To Points: UV Channel Attributes[{0}] asks for UV channel {1}, but the mesh has {2} UV channels; attribute '{3}' was not written."),
						FText::AsNumber(EntryIndex), FText::AsNumber(Entry.Channel), FText::AsNumber(NumUVLayers), FText::FromName(Entry.AttributeName)), InContext);
					continue;
				}
				const FDynamicMeshUVOverlay* UVOverlay = MeshAttributes->GetUVLayer(Entry.Channel);
				WriteAttribute(FText::Format(LOCTEXT("UVSetting", "UV Channel Attributes[{0}]"), FText::AsNumber(EntryIndex)), Entry.AttributeName, FVector2D::ZeroVector,
					[Mesh, UVOverlay, bTriangles, &ElementTriangle](int32 ElementID)
					{
						const int32 TID = ElementTriangle(ElementID);
						if (TID == INDEX_NONE || !UVOverlay->IsSetTriangle(TID))
						{
							return FVector2D::ZeroVector;
						}
						const FIndex3i Elements = UVOverlay->GetTriangle(TID);
						if (bTriangles)
						{
							return FVector2D((UVOverlay->GetElement(Elements.A) + UVOverlay->GetElement(Elements.B) + UVOverlay->GetElement(Elements.C)) / 3.0f);
						}
						const FIndex3i Vertices = Mesh->GetTriangle(TID);
						const int32 Corner = Vertices.A == ElementID ? 0 : (Vertices.B == ElementID ? 1 : 2);
						return FVector2D(UVOverlay->GetElement(Elements[Corner]));
					});
			}
		}

		// The points are made from the mesh: carry what is known about it, then say which mesh it was.
		if (Settings->bCopyDataAttributes && Metadata)
		{
			if (FPCGMetadataDomain* DataDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Data))
			{
				PCGUtilsDataDomain::CopyDataAttributes(InMeshData, *DataDomain);
			}
		}
		if (Settings->bWriteMeshID)
		{
			PCGUtilsDynMeshIdentity::Stamp(*PointArrayData, *InMeshData, Settings->Identity, /*bTopologyChanged=*/false);
		}

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = PointArrayData;
		if (Settings->bTagIsClosed && Settings->TagIsClosed.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("EmptyClosedTag", "DynMesh | To Points: Tag Is Closed is empty while its switch is on; no closed tag was written."), InContext);
		}
		if (Settings->bTagIsOpen && Settings->TagIsOpen.IsEmpty())
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("EmptyOpenTag", "DynMesh | To Points: Tag Is Open is empty while its switch is on; no open tag was written."), InContext);
		}
		PCGUtilsDynMeshProperties::ApplyClosedTags(Output.Tags, bMeshIsClosed, Settings->bTagIsClosed, Settings->TagIsClosed, Settings->bTagIsOpen, Settings->TagIsOpen);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
