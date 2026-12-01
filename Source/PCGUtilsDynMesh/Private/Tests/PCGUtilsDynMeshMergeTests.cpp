// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Conversion/PCGDynMeshToPoints.h"
#include "Elements/Topology/PCGDynMeshMergeByDistance.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "OrientedBoxTypes.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshMergeTests
{
	constexpr EAutomationTestFlags MergeTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A 100 cm box, 8 vertices and 12 triangles, with normals and one UV layer. */
	UE::Geometry::FDynamicMesh3 MakeMergeBoxMesh()
	{
		UE::Geometry::FGridBoxMeshGenerator Generator;
		Generator.Box = UE::Geometry::FOrientedBox3d(FVector3d::Zero(), FVector3d(50.0));
		Generator.EdgeVertices = UE::Geometry::FIndex3i(2, 2, 2);
		return UE::Geometry::FDynamicMesh3(&Generator.Generate());
	}

	/** The same box as six unconnected faces: 24 vertices, every face edge an open boundary. UVs and normals carried. */
	UE::Geometry::FDynamicMesh3 MakeMergeSplitBoxMesh()
	{
		using namespace UE::Geometry;
		const FDynamicMesh3 Welded = MakeMergeBoxMesh();
		FDynamicMesh3 Mesh;
		Mesh.EnableAttributes();
		FDynamicMeshUVOverlay* UVs = Mesh.Attributes()->PrimaryUV();
		TMap<TPair<FIntVector, int32>, int32> NewIDs;
		for (const int32 TriangleID : Welded.TriangleIndicesItr())
		{
			const FVector3d Normal = Welded.GetTriNormal(TriangleID);
			const FIntVector Face(FMath::RoundToInt(Normal.X), FMath::RoundToInt(Normal.Y), FMath::RoundToInt(Normal.Z));
			const FIndex3i Triangle = Welded.GetTriangle(TriangleID);
			FIndex3i NewTriangle;
			FIndex3i NewElements;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const TPair<FIntVector, int32> Key(Face, Triangle[Corner]);
				const int32* Found = NewIDs.Find(Key);
				NewTriangle[Corner] = Found ? *Found : NewIDs.Add(Key, Mesh.AppendVertex(Welded.GetVertex(Triangle[Corner])));
				const FVector3d Position = Welded.GetVertex(Triangle[Corner]);
				NewElements[Corner] = UVs->AppendElement(FVector2f(float(Position.X + Position.Z), float(Position.Y + Position.Z)) / 100.0f);
			}
			const int32 NewTriangleID = Mesh.AppendTriangle(NewTriangle);
			UVs->SetTriangle(NewTriangleID, NewElements);
		}
		return Mesh;
	}

	UPCGDynamicMeshData* MakeMergeData(UE::Geometry::FDynamicMesh3&& Mesh)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(MoveTemp(Mesh));
		return Data;
	}

	const UE::Geometry::FDynamicMesh3& MergeMeshOf(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	/** One group for the Groups pin: point data whose VertexIndex attribute lists Vertices in order. */
	UPCGPointArrayData* MakeMergeGroup(TConstArrayView<int32> Vertices, FName AttributeName = TEXT("VertexIndex"))
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Vertices.Num());
		FPCGMetadataDomain* Domain = Points->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int32>* Attribute = Domain->FindOrCreateAttribute<int32>(AttributeName, INDEX_NONE, false, true);
		auto Entries = Points->GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
		{
			Entries[Index] = PCGInvalidEntryKey;
			Domain->InitializeOnSet(Entries[Index]);
			Attribute->SetValue(Entries[Index], Vertices[Index]);
		}
		return Points;
	}

	FPCGDataCollection RunMergeNode(UPCGSettings* Settings, TConstArrayView<const UPCGData*> Meshes,
		TConstArrayView<const UPCGData*> Groups = {}, FName MeshPin = TEXT("In"))
	{
		FPCGDataCollection Collection;
		for (const UPCGData* Mesh : Meshes)
		{
			FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
			Tagged.Data = Mesh;
			Tagged.Pin = MeshPin;
		}
		for (const UPCGData* Group : Groups)
		{
			FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
			Tagged.Data = Group;
			Tagged.Pin = PCGDynMeshMergeConstants::GroupsPin;
		}
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	TArray<const UPCGDynamicMeshData*> MergeOutputs(const FPCGDataCollection& Output)
	{
		TArray<const UPCGDynamicMeshData*> Result;
		for (const FPCGTaggedData& Tagged : Output.GetInputsByPin(TEXT("Out")))
		{
			Result.Add(Cast<UPCGDynamicMeshData>(Tagged.Data));
		}
		return Result;
	}

	template <typename T>
	bool ReadMergeDataAttribute(const UPCGData* Data, FName Name, T& OutValue)
	{
		const FPCGMetadataDomain* Domain = Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data);
		const FPCGMetadataAttribute<T>* Attribute = Domain ? Domain->GetConstTypedAttribute<T>(Name) : nullptr;
		if (!Attribute) { return false; }
		OutValue = Attribute->GetValueFromItemKey(PCGFirstEntryKey);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshMergeByDistanceNoHolesTest, "PCGUtils.DynMesh.Merge.ByDistanceKeepsSurface", PCGUtilsDynMeshMergeTests::MergeTestFlags)
bool FPCGUtilsDynMeshMergeByDistanceNoHolesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMergeTests;
	UE::Geometry::FDynamicMesh3 Split = MakeMergeSplitBoxMesh();
	TestEqual(TEXT("Fixture: split box has 24 vertices"), Split.VertexCount(), 24);
	TestFalse(TEXT("Fixture: split box is open"), PCGUtilsDynMeshProperties::IsClosed(Split));
	const bool bHadUVs = Split.HasAttributes() && Split.Attributes()->NumUVLayers() > 0;
	TestTrue(TEXT("Fixture: split box has a UV layer"), bHadUVs);

	UPCGDynMeshMergeByDistanceSettings* Settings = NewObject<UPCGDynMeshMergeByDistanceSettings>();
	Settings->MergeDistance = 0.01f;
	const UPCGData* Input = MakeMergeData(MoveTemp(Split));
	const TArray<const UPCGDynamicMeshData*> Outputs = MergeOutputs(RunMergeNode(Settings, {Input}));
	if (!TestEqual(TEXT("One output"), Outputs.Num(), 1) || !TestNotNull(TEXT("Output is a DynMesh"), Outputs[0])) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = MergeMeshOf(Outputs[0]);
	TestEqual(TEXT("Welded to the 8 corners"), Mesh.VertexCount(), 8);
	TestEqual(TEXT("No triangle was lost"), Mesh.TriangleCount(), 12);
	TestTrue(TEXT("The welded box is closed: no hole"), PCGUtilsDynMeshProperties::IsClosed(Mesh));
	if (TestTrue(TEXT("UV layer survives the weld"), Mesh.HasAttributes() && Mesh.Attributes()->NumUVLayers() > 0))
	{
		int32 SetTriangles = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			SetTriangles += Mesh.Attributes()->GetUVLayer(0)->IsSetTriangle(TriangleID) ? 1 : 0;
		}
		TestEqual(TEXT("Every triangle still has UVs"), SetTriangles, 12);
	}

	int32 OperationCount = -1;
	TestTrue(TEXT("Operation count written"), ReadMergeDataAttribute<int32>(Outputs[0], TEXT("DynMeshOpCount"), OperationCount));
	TestEqual(TEXT("A topology node raises the count to 1"), OperationCount, 1);
	int64 MeshID = 0;
	TestTrue(TEXT("Mesh ID written"), ReadMergeDataAttribute<int64>(Outputs[0], TEXT("DynMeshID"), MeshID));
	TestEqual(TEXT("Output answers to its input's ID"), MeshID, static_cast<int64>(Input->UID));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshMergeGroupsTest, "PCGUtils.DynMesh.Merge.GroupModes", PCGUtilsDynMeshMergeTests::MergeTestFlags)
bool FPCGUtilsDynMeshMergeGroupsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMergeTests;
	const UE::Geometry::FDynamicMesh3 Box = MakeMergeBoxMesh();
	const UE::Geometry::FIndex2i Edge = Box.GetEdgeV(0);
	const FVector3d First = Box.GetVertex(Edge.A);
	const FVector3d Last = Box.GetVertex(Edge.B);

	struct FCase { EPCGDynMeshMergeMode Mode; int32 Kept; int32 Removed; FVector3d Position; const TCHAR* Name; };
	const FCase Cases[] = {
		{EPCGDynMeshMergeMode::AtFirst, Edge.A, Edge.B, First, TEXT("At First")},
		{EPCGDynMeshMergeMode::AtLast, Edge.B, Edge.A, Last, TEXT("At Last")},
		{EPCGDynMeshMergeMode::AtCenter, Edge.A, Edge.B, (First + Last) * 0.5, TEXT("At Center")},
	};
	for (const FCase& Case : Cases)
	{
		UPCGDynMeshMergeByDistanceSettings* Settings = NewObject<UPCGDynMeshMergeByDistanceSettings>();
		Settings->Mode = Case.Mode;
		const UPCGData* Input = MakeMergeData(UE::Geometry::FDynamicMesh3(Box));
		const UPCGData* Group = MakeMergeGroup({Edge.A, Edge.B});
		const TArray<const UPCGDynamicMeshData*> Outputs = MergeOutputs(RunMergeNode(Settings, {Input}, {Group}));
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), Case.Name), Outputs.Num(), 1) || !Outputs[0]) { return false; }
		const UE::Geometry::FDynamicMesh3& Mesh = MergeMeshOf(Outputs[0]);
		TestEqual(FString::Printf(TEXT("%s: one vertex welded away"), Case.Name), Mesh.VertexCount(), 7);
		TestTrue(FString::Printf(TEXT("%s: still closed"), Case.Name), PCGUtilsDynMeshProperties::IsClosed(Mesh));
		TestFalse(FString::Printf(TEXT("%s: the other vertex is gone"), Case.Name), Mesh.IsVertex(Case.Removed));
		if (TestTrue(FString::Printf(TEXT("%s: the expected vertex survives"), Case.Name), Mesh.IsVertex(Case.Kept)))
		{
			TestTrue(FString::Printf(TEXT("%s: it sits at the mode's position"), Case.Name), Mesh.GetVertex(Case.Kept).Equals(Case.Position, 1e-6));
		}
	}

	// Two meshes: a group stamped with one mesh's identity welds only that mesh.
	UPCGDynMeshMergeByDistanceSettings* Settings = NewObject<UPCGDynMeshMergeByDistanceSettings>();
	Settings->Mode = EPCGDynMeshMergeMode::AtFirst;
	const UPCGData* MeshA = MakeMergeData(UE::Geometry::FDynamicMesh3(Box));
	const UPCGData* MeshB = MakeMergeData(UE::Geometry::FDynamicMesh3(Box));
	UPCGPointArrayData* Group = MakeMergeGroup({Edge.A, Edge.B});
	PCGUtilsDynMeshIdentity::Stamp(*Group, *MeshB, FPCGUtilsDynMeshIdentityNames(), false);
	const TArray<const UPCGDynamicMeshData*> Outputs = MergeOutputs(RunMergeNode(Settings, {MeshA, MeshB}, {Group}));
	if (!TestEqual(TEXT("Two meshes: two outputs"), Outputs.Num(), 2) || !Outputs[0] || !Outputs[1]) { return false; }
	TestEqual(TEXT("Two meshes: the mesh the group does not name is untouched"), MergeMeshOf(Outputs[0]).VertexCount(), 8);
	TestEqual(TEXT("Two meshes: the mesh the group names is welded"), MergeMeshOf(Outputs[1]).VertexCount(), 7);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshClosedTagsTest, "PCGUtils.DynMesh.Properties.IsClosedTags", PCGUtilsDynMeshMergeTests::MergeTestFlags)
bool FPCGUtilsDynMeshClosedTagsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMergeTests;
	FPCGUtilsDynMeshComputedProperties Properties;
	Properties.bOutputIsClosed = true;
	Properties.IsClosedOutputMode = EPCGUtilsDynMeshBoolOutputMode::Tag;

	UPCGDynamicMeshData* Closed = MakeMergeData(MakeMergeBoxMesh());
	TSet<FString> Tags = {TEXT("IsOpen"), TEXT("Mine")};
	PCGUtilsDynMeshProperties::Write(*Closed, Properties, &Tags);
	TestTrue(TEXT("Closed mesh gets IsClosed"), Tags.Contains(TEXT("IsClosed")));
	TestFalse(TEXT("A stale IsOpen is removed"), Tags.Contains(TEXT("IsOpen")));
	TestTrue(TEXT("Other tags are kept"), Tags.Contains(TEXT("Mine")));
	bool bValue = false;
	TestFalse(TEXT("Tag mode writes no attribute"), ReadMergeDataAttribute<bool>(Closed, TEXT("IsClosed"), bValue));

	UPCGDynamicMeshData* Open = MakeMergeData(MakeMergeSplitBoxMesh());
	Tags = {TEXT("IsClosed")};
	PCGUtilsDynMeshProperties::Write(*Open, Properties, &Tags);
	TestTrue(TEXT("Open mesh gets IsOpen"), Tags.Contains(TEXT("IsOpen")));
	TestFalse(TEXT("A stale IsClosed is removed"), Tags.Contains(TEXT("IsClosed")));

	Properties.bTagIsOpen = false;
	Tags.Reset();
	PCGUtilsDynMeshProperties::Write(*Open, Properties, &Tags);
	TestEqual(TEXT("Tag Is Open off: an open mesh gets no tag"), Tags.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshToPointsPropertiesTest, "PCGUtils.DynMesh.ToPoints.ElementProperties", PCGUtilsDynMeshMergeTests::MergeTestFlags)
bool FPCGUtilsDynMeshToPointsPropertiesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMergeTests;
	auto RunToPoints = [](UPCGDynMeshToPointsSettings* Settings, const UPCGData* Input) -> FPCGTaggedData
	{
		const FPCGDataCollection Output = RunMergeNode(Settings, {Input}, {}, PCGDynMeshToPointsConstants::InDynamicMeshLabel);
		return Output.TaggedData.Num() == 1 ? Output.TaggedData[0] : FPCGTaggedData();
	};
	auto HasPointAttribute = [](const UPCGData* Data, FName Name)
	{
		const FPCGMetadataDomain* Domain = Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
		return Domain && Domain->HasAttribute(Name);
	};

	UPCGDynMeshToPointsSettings* Settings = NewObject<UPCGDynMeshToPointsSettings>();
	Settings->bWriteIsBoundary = true;
	Settings->bWriteMaterialAttribute = true;
	Settings->bWriteMaterialID = true;
	Settings->bWriteUVChannelAttributes = true;
	Settings->bTagIsClosed = true;
	Settings->bTagIsOpen = true;

	const UPCGData* Closed = MakeMergeData(MakeMergeBoxMesh());
	const FPCGTaggedData ClosedOut = RunToPoints(Settings, Closed);
	if (!TestNotNull(TEXT("Closed: output"), ClosedOut.Data.Get())) { return false; }
	TestTrue(TEXT("Vertex IDs are written by default"), HasPointAttribute(ClosedOut.Data, TEXT("VertexIndex")));
	TestFalse(TEXT("Closed mesh: no IsBoundary attribute unless Always"), HasPointAttribute(ClosedOut.Data, TEXT("IsBoundary")));
	TestTrue(TEXT("Material ID written"), HasPointAttribute(ClosedOut.Data, TEXT("MaterialID")));
	TestTrue(TEXT("UV0 written"), HasPointAttribute(ClosedOut.Data, TEXT("UV0")));
	TestTrue(TEXT("Closed mesh points are tagged IsClosed"), ClosedOut.Tags.Contains(TEXT("IsClosed")));
	int64 MeshID = 0;
	TestTrue(TEXT("Points carry the mesh ID"), ReadMergeDataAttribute<int64>(ClosedOut.Data, TEXT("DynMeshID"), MeshID));
	TestEqual(TEXT("It is the mesh's ID"), MeshID, static_cast<int64>(Closed->UID));

	const FPCGTaggedData OpenOut = RunToPoints(Settings, MakeMergeData(MakeMergeSplitBoxMesh()));
	if (!TestNotNull(TEXT("Open: output"), OpenOut.Data.Get())) { return false; }
	TestTrue(TEXT("Open mesh: IsBoundary attribute written"), HasPointAttribute(OpenOut.Data, TEXT("IsBoundary")));
	TestTrue(TEXT("Open mesh points are tagged IsOpen"), OpenOut.Tags.Contains(TEXT("IsOpen")));
	return true;
}

#endif
