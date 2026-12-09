// Copyright Max Harris

// Inspect (A) / Debug (D) for PCGUtilsFracture data (2026-12-08): registration, the GC preview against GC | To DynMesh,
// counts in the display and the Summary, selection highlighting, rule displays and empty/failed collections. What the
// editor draws from the display is not testable here.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "DataVisualizations/PCGUtilsGeometryCollectionDataVisualizations.h"
#include "DataVisualizations/PCGUtilsGeometryCollectionDisplay.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Conversion/PCGDynMeshToGeometryCollection.h"
#include "Elements/Conversion/PCGGeometryCollectionToDynMesh.h"
#include "Elements/Fracture/PCGFractureGeometryCollection.h"
#include "Elements/Fracture/PCGPlanarFracture.h"
#include "Elements/Selections/PCGGeometryCollectionSelectBones.h"
#include "Elements/Selections/PCGGeometryCollectionSelectionHierarchy.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "Factories/PCGUtilsFractureProvider.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "PCGSettings.h"
#include "UDynamicMesh.h"

namespace PCGUtilsGeometryCollectionVisualizationTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A 100 cm closed box of 12 triangles, built from GeometryCore as the Fracture tests build theirs. */
	UPCGDynamicMeshData* GCTestBox()
	{
		FGridBoxMeshGenerator Generator;
		Generator.Box = FOrientedBox3d(FVector3d::Zero(), FVector3d(50.0));
		Generator.EdgeVertices = FIndex3i(1, 1, 1);
		Generator.Generate();
		FDynamicMesh3 Mesh(&Generator);
		Mesh.EnableAttributes();
		Mesh.Attributes()->EnableMaterialID();
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(MoveTemp(Mesh));
		return Data;
	}

	TArray<FPCGTaggedData> RunGCElement(UPCGSettings* Settings, TArray<TPair<FName, const UPCGData*>> Inputs)
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Pair : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = Pair.Key;
			Tagged.Data = Pair.Value;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 32; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData.TaggedData; }
		}
		return {};
	}

	template<typename T>
	const T* FirstOf(const TArray<FPCGTaggedData>& Outputs)
	{
		for (const FPCGTaggedData& Tagged : Outputs) { if (const T* Typed = Cast<const T>(Tagged.Data)) { return Typed; } }
		return nullptr;
	}

	/** Fracture | Slice with one plane per axis: the box in 2 x 2 x 2 = 8 pieces. */
	const UPCGUtilsFractureFactoryData* SliceOperation()
	{
		UPCGSliceFractureSettings* Slice = NewObject<UPCGSliceFractureSettings>();
		Slice->SlicesX = Slice->SlicesY = Slice->SlicesZ = 1;
		return FirstOf<UPCGUtilsFractureFactoryData>(RunGCElement(Slice, {}));
	}

	/** Box -> GC | From DynMesh -> GC | Fracture (Slice 1/1/1): root cluster, the box's bone (now a cluster), 8 pieces. */
	const UPCGGeometryCollectionData* SlicedBox()
	{
		const UPCGGeometryCollectionData* Collection = FirstOf<UPCGGeometryCollectionData>(RunGCElement(
			NewObject<UPCGDynMeshToGeometryCollectionSettings>(), {{PCGDynMeshToGeometryCollectionConstants::MeshInputPin, GCTestBox()}}));
		const UPCGUtilsFractureFactoryData* Operation = SliceOperation();
		if (!Collection || !Operation) { return nullptr; }
		return FirstOf<UPCGGeometryCollectionData>(RunGCElement(NewObject<UPCGFractureGeometryCollectionSettings>(), {
			{PCGFractureGeometryCollectionConstants::CollectionInputPin, Collection},
			{PCGUtilsFractureFactoryConstants::FracturesInputPin, Operation}}));
	}

	FString GCSummaryValue(const PCGUtilsGeometryCollectionDisplay::FDisplay& Display, const FString& Column)
	{
		for (const TPair<FString, FString>& Row : Display.Summary) { if (Row.Key == Column) { return Row.Value; } }
		return TEXT("<missing>");
	}

	int32 CountColoured(const FDynamicMesh3& Mesh, const FLinearColor& Color)
	{
		const FDynamicMeshColorOverlay* Colors = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;
		if (!Colors) { return -1; }
		int32 Count = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const FVector4f Value = Colors->GetElement(Colors->GetTriangle(TriangleID).A);
			Count += FLinearColor(Value.X, Value.Y, Value.Z, Value.W).Equals(Color, 1e-3f) ? 1 : 0;
		}
		return Count;
	}

	/** Visible faces on one bone's own geometry: what GC | To DynMesh draws for a piece with hidden faces skipped. */
	int32 VisibleFacesOf(const FGeometryCollection& Collection, int32 Bone)
	{
		const int32 Geometry = Collection.TransformToGeometryIndex[Bone];
		int32 Count = 0;
		for (int32 Face = Collection.FaceStart[Geometry]; Face < Collection.FaceStart[Geometry] + Collection.FaceCount[Geometry]; ++Face)
		{
			Count += Collection.Visible[Face] ? 1 : 0;
		}
		return Count;
	}

	/** Visible faces on every piece. */
	int32 VisiblePieceFaces(const FGeometryCollection& Collection)
	{
		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
		int32 Count = 0;
		for (const int32 Bone : Pieces) { Count += VisibleFacesOf(Collection, Bone); }
		return Count;
	}
}

class FPCGUtilsGCVisualizationFailureTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsGCVisualizationFailureTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationRegisteredTest,
	"PCGUtils.Fracture.Visualization.Registered", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationRegisteredTest::RunTest(const FString&)
{
	const FPCGDataVisualizationRegistry& Registry = FPCGModule::GetConstPCGDataVisualizationRegistry();
	auto IsOurs = [&](UClass* Class)
	{
		const IPCGDataVisualization* Visualization = Registry.GetDataVisualization(Class);
		return Visualization && Visualization->GetDomainDisplayNameForInspection(GetDefault<UPCGData>(Class), PCGMetadataDomainID::Elements) == TEXT("Bones")
			&& Visualization->GetDomainDisplayNameForInspection(GetDefault<UPCGData>(Class), PCGMetadataDomainID::Data) == TEXT("Summary");
	};
	for (UClass* Class : FPCGUtilsGeometryCollectionDataVisualization::GetVisualizedClasses())
	{
		TestTrue(FString::Printf(TEXT("%s has the GC visualization"), *Class->GetName()), IsOurs(Class));
	}
	// Subclasses inherit it through the registry's class walk.
	TestTrue(TEXT("Select Bones Selector"), IsOurs(UPCGGeometryCollectionSelectBonesFactoryData::StaticClass()));
	TestTrue(TEXT("Hierarchy decorator Selector"), IsOurs(UPCGGeometryCollectionSelectionHierarchyFactoryData::StaticClass()));
	TestTrue(TEXT("Fracture Result Selector"), IsOurs(UPCGUtilsFractureResultSelectionFactoryData::StaticClass()));
	TestTrue(TEXT("Slice operation"), IsOurs(UPCGSliceFractureFactoryData::StaticClass()));
	TestTrue(TEXT("Planar operation"), IsOurs(UPCGPlanarFractureFactoryData::StaticClass()));
	// Unrelated types keep the engine's (or the DynMesh) visualization.
	TestFalse(TEXT("Plain DynMesh keeps the engine's visualization"), IsOurs(UPCGDynamicMeshData::StaticClass()));
	TestFalse(TEXT("Plain attribute sets keep the engine's visualization"), IsOurs(UPCGParamData::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationCollectionTest,
	"PCGUtils.Fracture.Visualization.Collection", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationCollectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	using namespace PCGUtilsGeometryCollectionDisplay;
	const UPCGGeometryCollectionData* Sliced = SlicedBox();
	if (!TestNotNull(TEXT("The sliced box exists"), Sliced)) { return false; }
	const FGeometryCollection& Collection = Sliced->GetCollection();

	const FDisplay Display = BuildDisplay(Sliced);
	TestEqual(TEXT("Kind"), Display.Kind, FString(TEXT("GC")));
	TestTrue(TEXT("There is a mesh to draw"), Display.bHasMesh);
	TestEqual(TEXT("8 pieces shown"), Display.ShownPieces, 8);
	TestEqual(TEXT("8 pieces in total"), Display.TotalPieces, 8);
	TestEqual(TEXT("Summary: Bones"), GCSummaryValue(Display, TEXT("Bones")), FString(TEXT("10")));
	TestEqual(TEXT("Summary: Pieces"), GCSummaryValue(Display, TEXT("Pieces")), FString(TEXT("8")));
	TestEqual(TEXT("Summary: Clusters"), GCSummaryValue(Display, TEXT("Clusters")), FString(TEXT("2")));
	TestEqual(TEXT("Summary: Hierarchy Depth"), GCSummaryValue(Display, TEXT("Hierarchy Depth")), FString(TEXT("3")));
	TestEqual(TEXT("Summary: Pieces Per Level"), GCSummaryValue(Display, TEXT("Pieces Per Level")), FString(TEXT("2: 8")));
	TestEqual(TEXT("Summary: Bones Per Level"), GCSummaryValue(Display, TEXT("Bones Per Level")), FString(TEXT("0: 1, 1: 1, 2: 8")));
	TestEqual(TEXT("Summary: Triangles = the collection's face count"), GCSummaryValue(Display, TEXT("Triangles")),
		FString::FromInt(Collection.NumElements(FGeometryCollection::FacesGroup)));
	TestEqual(TEXT("Summary: Shown Pieces"), GCSummaryValue(Display, TEXT("Shown Pieces")), FString(TEXT("8 of 8")));
	TestTrue(TEXT("Summary lists the Transform group"), GCSummaryValue(Display, TEXT("Group Transform")).StartsWith(TEXT("10 elements;")));
	TestTrue(TEXT("Summary has bounds"), GCSummaryValue(Display, TEXT("Bounds")).Contains(TEXT("size")));
	TestEqual(TEXT("Shown triangles = visible piece faces"), Display.ShownTriangles, VisiblePieceFaces(Collection));
	// Each piece is a box, but PlanarCut triangulates cut faces as polygons, so a piece has 12 or more triangles.
	TestTrue(TEXT("At least 8 boxes of 12 triangles"), Display.ShownTriangles >= 96);
	AddInfo(FString::Printf(TEXT("Status: %s"), *Display.StatusLine));

	// One colour per piece, deterministic per bone index.
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
	int32 Coloured = 0;
	for (const int32 Bone : Pieces) { Coloured += CountColoured(Display.DisplayMesh, GetPieceColor(Bone)); }
	TestEqual(TEXT("Every triangle carries its piece's colour"), Coloured, Display.ShownTriangles);
	TestTrue(TEXT("Piece colours are stable"), GetPieceColor(7).Equals(GetPieceColor(7)));
	TestFalse(TEXT("Neighbouring bones get different colours"), GetPieceColor(2).Equals(GetPieceColor(3), 1e-2f));

	// Bones table: one row per bone, with hierarchy and geometry facts.
	TestEqual(TEXT("10 bone rows"), Display.Bones.Num(), 10);
	if (Display.Bones.Num() == 10)
	{
		TestEqual(TEXT("Bone 0 is the root cluster"), Display.Bones[0].Type, FString(TEXT("Root Cluster")));
		TestEqual(TEXT("Bone 0 has no parent"), Display.Bones[0].Parent, INDEX_NONE);
		const FBoneRow* PieceRow = Display.Bones.FindByPredicate([&](const FBoneRow& Row) { return Row.Bone == Pieces[0]; });
		if (TestNotNull(TEXT("A piece row"), PieceRow))
		{
			TestEqual(TEXT("Piece row type"), PieceRow->Type, FString(TEXT("Piece")));
			TestEqual(TEXT("Piece row level"), PieceRow->Level, 2);
			TestTrue(TEXT("Piece row has triangles"), PieceRow->Triangles > 0);
			TestTrue(TEXT("Piece bounds are half the box"), PieceRow->BoundsSize.Equals(FVector(50.0), 1e-2));
		}
	}
	UPCGParamData* Table = MakeTable(Display);
	TestEqual(TEXT("Bones table has 10 rows"), static_cast<int32>(Table->ConstMetadata()->GetItemCountForChild()), 10);
	const FPCGMetadataDomain* DataDomain = Table->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data);
	const FPCGMetadataAttribute<FString>* PiecesColumn = DataDomain ? DataDomain->GetConstTypedAttribute<FString>(TEXT("Pieces")) : nullptr;
	if (TestNotNull(TEXT("Summary table has a Pieces column"), PiecesColumn))
	{
		TestEqual(TEXT("Summary table: Pieces = 8"), PiecesColumn->GetValueFromItemKey(PCGFirstEntryKey), FString(TEXT("8")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationBoneAttributesTest,
	"PCGUtils.Fracture.Visualization.BoneAttributes", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationBoneAttributesTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	using namespace PCGUtilsGeometryCollectionDisplay;
	const UPCGGeometryCollectionData* Sliced = SlicedBox();
	if (!TestNotNull(TEXT("The sliced box exists"), Sliced)) { return false; }

	// A Bones attribute, as Create Attribute + Attribute Math would leave it: one value per bone.
	UPCGGeometryCollectionData* Annotated = CastChecked<UPCGGeometryCollectionData>(Sliced->DuplicateData(nullptr, true));
	FPCGMetadataDomain* Bones = Annotated->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
	FPCGMetadataAttribute<double>* Hardness = Bones->CreateAttribute<double>(TEXT("Hardness"), 0.0, true, true);
	for (int32 Bone = 0; Bone < Annotated->NumTransforms(); ++Bone) { Hardness->SetValue(Bone, Bone * 1.5); }

	const FDisplay Display = BuildDisplay(Annotated);
	TestTrue(TEXT("Summary lists the Bones attribute and its type"), GCSummaryValue(Display, TEXT("Bone Attributes")).Contains(TEXT("Hardness (Double)")));
	TestTrue(TEXT("Summary lists the order guard"), GCSummaryValue(Display, TEXT("Bone Attributes")).Contains(TEXT("GC_BoneId")));
	TestEqual(TEXT("Summary: no @Data attributes"), GCSummaryValue(Display, TEXT("Data Attributes")), FString(TEXT("none")));

	UPCGParamData* Table = MakeTable(Display);
	const FPCGMetadataDomain* Rows = Table->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
	const FPCGMetadataAttribute<double>* Column = Rows ? Rows->GetConstTypedAttribute<double>(TEXT("Hardness")) : nullptr;
	const FPCGMetadataAttribute<int32>* BoneColumn = Rows ? Rows->GetConstTypedAttribute<int32>(TEXT("Bone")) : nullptr;
	if (TestNotNull(TEXT("The Bones tab has a Hardness column"), Column) && TestNotNull(TEXT("and a Bone column"), BoneColumn))
	{
		bool bAllMatch = Rows->GetItemCountForChild() == Annotated->NumTransforms();
		for (int64 Row = 0; Row < Rows->GetItemCountForChild(); ++Row)
		{
			bAllMatch &= FMath::IsNearlyEqual(Column->GetValueFromItemKey(Row), BoneColumn->GetValueFromItemKey(Row) * 1.5);
		}
		TestTrue(TEXT("Each row shows its own bone's value"), bAllMatch);
	}
	TestNotNull(TEXT("The Bones tab shows the order guard"), Rows ? Rows->GetConstTypedAttribute<int64>(TEXT("GC_BoneId")) : nullptr);

	// A collection nobody annotated: only the guard.
	const FDisplay Plain = BuildDisplay(Sliced);
	TestFalse(TEXT("No user columns on a plain collection"), GCSummaryValue(Plain, TEXT("Bone Attributes")).Contains(TEXT("Hardness")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationMatchesToDynMeshTest,
	"PCGUtils.Fracture.Visualization.PreviewEqualsToDynMesh", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationMatchesToDynMeshTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	const UPCGGeometryCollectionData* Sliced = SlicedBox();
	if (!TestNotNull(TEXT("The sliced box exists"), Sliced)) { return false; }
	const PCGUtilsGeometryCollectionDisplay::FDisplay Display = PCGUtilsGeometryCollectionDisplay::BuildDisplay(Sliced);
	const UPCGDynamicMeshData* Converted = FirstOf<UPCGDynamicMeshData>(RunGCElement(
		NewObject<UPCGGeometryCollectionToDynMeshSettings>(), {{PCGGeometryCollectionToDynMeshConstants::CollectionInputPin, Sliced}}));
	if (!TestNotNull(TEXT("GC | To DynMesh converts it"), Converted)) { return false; }

	const FDynamicMesh3& A = Display.DisplayMesh;
	const FDynamicMesh3& B = Converted->GetDynamicMesh()->GetMeshRef();
	TestEqual(TEXT("Preview = node: vertex count"), A.VertexCount(), B.VertexCount());
	TestEqual(TEXT("Preview = node: triangle count"), A.TriangleCount(), B.TriangleCount());
	TestTrue(TEXT("Preview = node: same vertex positions in order"), [&]
	{
		if (A.MaxVertexID() != B.MaxVertexID()) { return false; }
		for (const int32 VertexID : A.VertexIndicesItr()) { if (!B.IsVertex(VertexID) || !A.GetVertex(VertexID).Equals(B.GetVertex(VertexID), 1e-4)) { return false; } }
		return true;
	}());
	TestTrue(TEXT("Preview = node: same triangles in order"), [&]
	{
		if (A.MaxTriangleID() != B.MaxTriangleID()) { return false; }
		for (const int32 TriangleID : A.TriangleIndicesItr()) { if (!B.IsTriangle(TriangleID) || A.GetTriangle(TriangleID) != B.GetTriangle(TriangleID)) { return false; } }
		return true;
	}());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationSelectionTest,
	"PCGUtils.Fracture.Visualization.SelectionHighlight", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	using namespace PCGUtilsGeometryCollectionDisplay;
	const UPCGGeometryCollectionData* Sliced = SlicedBox();
	if (!TestNotNull(TEXT("The sliced box exists"), Sliced)) { return false; }
	const FGeometryCollection& Collection = Sliced->GetCollection();
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);
	if (!TestEqual(TEXT("8 pieces"), Pieces.Num(), 8)) { return false; }

	const FLinearColor Orange(1.0f, 0.35f, 0.02f, 1.0f);
	const FLinearColor Grey(0.55f, 0.55f, 0.55f, 1.0f);

	// Two pieces selected: those two orange, six grey, two bone rows.
	const FDisplay Two = BuildSelectionDisplay(Sliced, { Pieces[0], Pieces[3] });
	TestEqual(TEXT("Kind"), Two.Kind, FString(TEXT("GC Selection")));
	TestEqual(TEXT("2 bones selected"), Two.SelectedBones, 2);
	TestEqual(TEXT("2 pieces highlighted"), Two.HighlightedPieces, 2);
	TestEqual(TEXT("Highlighted triangles are orange"), CountColoured(Two.DisplayMesh, Orange), Two.HighlightedTriangles);
	TestEqual(TEXT("The rest are grey"), CountColoured(Two.DisplayMesh, Grey), Two.ShownTriangles - Two.HighlightedTriangles);
	TestEqual(TEXT("Highlighted triangles = the two pieces' visible faces"), Two.HighlightedTriangles,
		VisibleFacesOf(Collection, Pieces[0]) + VisibleFacesOf(Collection, Pieces[3]));
	TestEqual(TEXT("Summary: Selected Pieces"), GCSummaryValue(Two, TEXT("Selected Pieces")), FString(TEXT("2 of 8")));
	TestEqual(TEXT("Two bone rows, both selected"), Two.Bones.Num(), 2);
	TestTrue(TEXT("Rows are flagged selected"), Two.Bones.Num() == 2 && Two.Bones[0].bSelected && Two.Bones[1].bSelected);

	// The box's own bone (a cluster) selected: every piece under it is highlighted.
	const int32 Cluster = PCGUtilsGeometryCollectionHierarchy::GetParent(Collection, Pieces[0]);
	const FDisplay Whole = BuildSelectionDisplay(Sliced, { Cluster });
	TestEqual(TEXT("Cluster: 1 bone selected"), Whole.SelectedBones, 1);
	TestEqual(TEXT("Cluster: all 8 pieces highlighted"), Whole.HighlightedPieces, 8);
	TestEqual(TEXT("Cluster: Selected Clusters"), GCSummaryValue(Whole, TEXT("Selected Clusters")), FString(TEXT("1")));
	TestEqual(TEXT("Cluster: no grey left"), CountColoured(Whole.DisplayMesh, Grey), 0);

	// A real selector resolved against the collection, as a consuming node would: Select Bones (Pieces) = every piece.
	UPCGGeometryCollectionSelectBonesFactoryData* SelectPieces = NewObject<UPCGGeometryCollectionSelectBonesFactoryData>();
	SelectPieces->Mode = EPCGGeometryCollectionBoneSelectionMode::Pieces;
	FDataflowTransformSelection Selection;
	FPCGContext Context;
	if (TestTrue(TEXT("Select Bones evaluates"), SelectPieces->Evaluate(FPCGUtilsGeometryCollectionSelectionEvaluationContext(*Sliced, Collection), &Context, Selection)))
	{
		const FDisplay FromSelector = BuildSelectionDisplay(Sliced, Selection.AsArrayValidated(Collection));
		TestEqual(TEXT("Select Bones (Pieces): 8 bones"), FromSelector.SelectedBones, 8);
		TestEqual(TEXT("Select Bones (Pieces): 8 highlighted"), FromSelector.HighlightedPieces, 8);
	}

	// Nothing selected: all grey, status still says so.
	const FDisplay None = BuildSelectionDisplay(Sliced, {});
	TestEqual(TEXT("None: nothing highlighted"), None.HighlightedPieces, 0);
	TestEqual(TEXT("None: all grey"), CountColoured(None.DisplayMesh, Grey), None.ShownTriangles);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationRulesTest,
	"PCGUtils.Fracture.Visualization.Rules", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationRulesTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	using namespace PCGUtilsGeometryCollectionDisplay;

	UPCGGeometryCollectionSelectBonesFactoryData* AtLevel = NewObject<UPCGGeometryCollectionSelectBonesFactoryData>();
	AtLevel->Mode = EPCGGeometryCollectionBoneSelectionMode::AtLevel;
	const FDisplay Rule = BuildDisplay(AtLevel);
	TestEqual(TEXT("Selector: kind"), Rule.Kind, FString(TEXT("GC Selector (Rule)")));
	TestFalse(TEXT("Selector: nothing drawn"), Rule.bHasMesh);
	TestEqual(TEXT("Selector: named"), GCSummaryValue(Rule, TEXT("Rule")), FString(TEXT("Select Bones")));
	TestTrue(TEXT("Selector: its mode is listed"), GCSummaryValue(Rule, TEXT("Mode")) != TEXT("<missing>"));
	TestTrue(TEXT("Selector: its invert flag is listed"), GCSummaryValue(Rule, TEXT("Invert Selection")) != TEXT("<missing>"));
	TestEqual(TEXT("Selector: no bone rows"), static_cast<int32>(MakeTable(Rule)->ConstMetadata()->GetItemCountForChild()), 0);

	const UPCGUtilsFractureFactoryData* Slice = SliceOperation();
	if (TestNotNull(TEXT("Slice authors an operation"), Slice))
	{
		const FDisplay Operation = BuildDisplay(Slice);
		TestEqual(TEXT("Operation: kind"), Operation.Kind, FString(TEXT("Fracture Operation")));
		TestEqual(TEXT("Operation: named"), GCSummaryValue(Operation, TEXT("Rule")), FString(TEXT("Slice")));
		TestFalse(TEXT("Operation: nothing drawn"), Operation.bHasMesh);
	}

	UPCGUtilsFractureResultSelectionFactoryData* Result = NewObject<UPCGUtilsFractureResultSelectionFactoryData>();
	Result->BoneIds = { FGuid::NewGuid(), FGuid::NewGuid() };
	const FDisplay ResultDisplay = BuildDisplay(Result);
	TestEqual(TEXT("Result: kind"), ResultDisplay.Kind, FString(TEXT("GC Selector (Fracture Result)")));
	TestEqual(TEXT("Result: created bones"), GCSummaryValue(ResultDisplay, TEXT("Created Bones")), FString(TEXT("2")));
	TestEqual(TEXT("Result: bone ids are counted, not dumped"), GCSummaryValue(ResultDisplay, TEXT("Bone Ids")), FString(TEXT("<missing>")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGCVisualizationEmptyTest, FPCGUtilsGCVisualizationFailureTestBase,
	"PCGUtils.Fracture.Visualization.EmptyAndFailed", PCGUtilsGeometryCollectionVisualizationTests::Flags)
bool FPCGUtilsGCVisualizationEmptyTest::RunTest(const FString&)
{
	using namespace PCGUtilsGeometryCollectionVisualizationTests;
	using namespace PCGUtilsGeometryCollectionDisplay;

	// No collection at all: what a failed node leaves behind.
	const FDisplay Failed = BuildDisplay(NewObject<UPCGGeometryCollectionData>());
	TestFalse(TEXT("Failed: nothing drawn"), Failed.bHasMesh);
	TestEqual(TEXT("Failed: status"), GCSummaryValue(Failed, TEXT("Status")), FString(TEXT("No collection")));
	TestTrue(TEXT("Failed: the viewport line says why"), Failed.StatusLine.Contains(TEXT("no collection")));
	TestFalse(TEXT("Failed selection: nothing drawn"), BuildSelectionDisplay(nullptr, { 0 }).bHasMesh);

	// An empty collection: no bones.
	UPCGGeometryCollectionData* Empty = NewObject<UPCGGeometryCollectionData>();
	Empty->Initialize(MakeShared<FGeometryCollection>(), {});
	const FDisplay EmptyDisplay = BuildDisplay(Empty);
	TestFalse(TEXT("Empty: nothing drawn"), EmptyDisplay.bHasMesh);
	TestEqual(TEXT("Empty: status"), GCSummaryValue(EmptyDisplay, TEXT("Status")), FString(TEXT("Empty")));
	TestTrue(TEXT("Empty: the viewport line says so"), EmptyDisplay.StatusLine.Contains(TEXT("empty")));

	// Unrelated data passed straight in: a status, no crash.
	const FDisplay Unrelated = BuildDisplay(NewObject<UPCGParamData>());
	TestFalse(TEXT("Unrelated: nothing drawn"), Unrelated.bHasMesh);
	TestTrue(TEXT("Unrelated: says nothing to show"), Unrelated.StatusLine.Contains(TEXT("Nothing to show")));
	return true;
}

#endif
