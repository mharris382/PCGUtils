// Copyright Max Harris

// Inspect (A) / Debug (D) for DynMesh Selection data, Selectors and Builders (slice 1, "see selections and Builders").
// These check what the visualisation computes: registration, the display mesh and its highlight, the tables, the
// Builder preview against Realize Builders, and failure messages. What the editor draws from it is not testable here.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DataVisualizations/PCGUtilsDynMeshDataVisualizations.h"
#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshBindSelection.h"
#include "Elements/Selections/PCGDynMeshSelectionFactoryGroup.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "PCGSettings.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshVisualizationTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UPCGPrimitiveBuilderFactoryData* BoxBuilder()
	{
		auto* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->DimensionX = Box->DimensionY = Box->DimensionZ = 100;
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		auto* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Box;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	UPCGDynMeshNormalSelectionFactoryData* ByNormal(const FVector& Direction, double Dot)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = Dot;
		return Factory;
	}

	FPCGDataCollection Run(UPCGSettings* Settings, const UPCGData* Input, FName InputPin, const UPCGData* Selector, FName SelectorPin)
	{
		FPCGDataCollection Collection;
		Collection.TaggedData.Emplace_GetRef().Data = Input;
		Collection.TaggedData.Last().Pin = InputPin;
		if (Selector)
		{
			Collection.TaggedData.Emplace_GetRef().Data = Selector;
			Collection.TaggedData.Last().Pin = SelectorPin;
		}
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	/** Box -> Realize Selection [up]: a Builder whose realised box has its top face as the active selection. */
	const UPCGUtilsDynMeshBuilderFactoryData* BoxTopSelectedBuilder()
	{
		UPCGBuildDynMeshSelectionSettings* Realize = NewObject<UPCGBuildDynMeshSelectionSettings>();
		const FPCGDataCollection Output = Run(Realize, BoxBuilder(), PCGDynamicMeshSelectionConstants::MeshInputPin,
			ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
		const TArray<FPCGTaggedData> Out = Output.GetInputsByPin(PCGDynamicMeshSelectionConstants::SelectionOutputPin);
		return Out.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshBuilderFactoryData>(Out[0].Data);
	}

	/** Realize Builders exactly as the node runs it on one seed at the preview seed (no target actor, Per Seed). */
	const UPCGDynamicMeshData* RealizeAtPreviewSeed(const UPCGUtilsDynMeshBuilderFactoryData* Builder)
	{
		UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
		Seeds->SetNumPoints(1, /*bInitializeValues=*/false);
		Seeds->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPointValueRanges Ranges(Seeds, false);
		FPCGPoint Point{};
		Point.SetLocalBounds(PCGUtilsDynMeshDisplay::GetPreviewSeedBounds());
		Ranges.SetFromPoint(0, Point);

		FPCGContext Context;
		FPCGTaggedData& SeedInput = Context.InputData.TaggedData.Emplace_GetRef();
		SeedInput.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
		SeedInput.Data = Seeds;
		FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
		BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
		BuilderInput.Data = Builder;
		PCGUtilsDynMeshBuilderRealization::Realize(&Context, /*bConvertSeedsToLocalSpace=*/false,
			EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Visualization test")));
		return Context.OutputData.TaggedData.IsEmpty() ? nullptr : Cast<UPCGDynamicMeshData>(Context.OutputData.TaggedData[0].Data);
	}

	int32 CountTrianglesColoured(const FDynamicMesh3& Mesh, const FLinearColor& Color)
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

	FString SummaryValue(const PCGUtilsDynMeshDisplay::FDisplay& Display, const FString& Column)
	{
		for (const TPair<FString, FString>& Row : Display.Summary) { if (Row.Key == Column) { return Row.Value; } }
		return TEXT("<missing>");
	}

	/** The box's top face (two up-facing triangles) as DynMesh Selection data, by triangle ID. */
	const UPCGDynamicMeshSelectionData* BoxTopFaceSelection(const UPCGDynamicMeshData* Box, EGeometryElementType ElementType = EGeometryElementType::Face)
	{
		const FDynamicMesh3& Mesh = Box->GetDynamicMesh()->GetMeshRef();
		FGeometrySelection Selection;
		Selection.InitializeTypes(ElementType, EGeometryTopologyType::Triangle);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriNormal(TriangleID).Z <= 0.9) { continue; }
			if (ElementType == EGeometryElementType::Face)
			{
				Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
			}
			else if (ElementType == EGeometryElementType::Edge)
			{
				for (int32 Index = 0; Index < 3; ++Index) { Selection.Selection.Add(FGeoSelectionID(FMeshTriEdgeID(TriangleID, Index).Encoded(), 0).Encoded()); }
			}
			else
			{
				const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
				for (int32 Index = 0; Index < 3; ++Index) { Selection.Selection.Add(FGeoSelectionID::MeshVertex(Tri[Index]).Encoded()); }
			}
		}
		UPCGDynamicMeshSelectionData* Data = NewObject<UPCGDynamicMeshSelectionData>();
		Data->Initialize(Box, MoveTemp(Selection));
		return Data;
	}
}

class FPCGUtilsDynMeshVisualizationFailureTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsDynMeshVisualizationFailureTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	// The broken Builders log why they failed; that is what is under test, so it must not fail the test.
	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationRegisteredTest,
	"PCGUtils.DynMesh.Visualization.Registered", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationRegisteredTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	const FPCGDataVisualizationRegistry& Registry = FPCGModule::GetConstPCGDataVisualizationRegistry();
	const FPCGMetadataDomainID Elements = PCGMetadataDomainID::Elements;
	auto IsOurs = [&](UClass* Class)
	{
		const IPCGDataVisualization* Visualization = Registry.GetDataVisualization(Class);
		return Visualization && Visualization->GetDomainDisplayNameForInspection(GetDefault<UPCGData>(Class), Elements) == TEXT("Elements")
			&& Visualization->GetDomainDisplayNameForInspection(GetDefault<UPCGData>(Class), PCGMetadataDomainID::Data) == TEXT("Summary");
	};
	for (UClass* Class : FPCGUtilsDynMeshDataVisualization::GetVisualizedClasses())
	{
		TestTrue(FString::Printf(TEXT("%s has the PCGUtils visualization"), *Class->GetName()), IsOurs(Class));
	}
	// Subclasses inherit it (the registry walks up the class hierarchy).
	TestTrue(TEXT("By Normal Selector"), IsOurs(UPCGDynMeshNormalSelectionFactoryData::StaticClass()));
	TestTrue(TEXT("Bound (Result) Selector"), IsOurs(UPCGDynMeshResultSelectionFactoryData::StaticClass()));
	TestTrue(TEXT("Box Builder"), IsOurs(UPCGPrimitiveBuilderFactoryData::StaticClass()));
	TestTrue(TEXT("Process Builder (decorator)"), IsOurs(UPCGUtilsDynMeshProcessBuilderFactoryData::StaticClass()));
	TestFalse(TEXT("Plain DynMesh keeps the engine's visualization"), IsOurs(UPCGDynamicMeshData::StaticClass()));
	TestFalse(TEXT("Plain attribute sets keep the engine's visualization"), IsOurs(UPCGParamData::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationSelectionTest,
	"PCGUtils.DynMesh.Visualization.SelectionHighlight", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	using namespace PCGUtilsDynMeshDisplay;
	const FBuilderPreview Box = BuildBuilderPreview(BoxBuilder());
	if (!TestTrue(TEXT("The box builds"), Box.bBuilt)) { return false; }
	TestEqual(TEXT("A box has 12 triangles"), Box.MeshData->GetDynamicMesh()->GetMeshRef().TriangleCount(), 12);

	// Box, top face selected: 2 of 12 triangles highlighted, no markers.
	const FDisplay Faces = BuildDisplay(BoxTopFaceSelection(Box.MeshData.Get()));
	TestEqual(TEXT("Kind"), Faces.Kind, FString(TEXT("DynMesh Selection")));
	TestTrue(TEXT("There is a mesh to draw"), Faces.bHasMesh);
	TestEqual(TEXT("All 12 triangles shown"), Faces.ShownTriangles, 12);
	TestEqual(TEXT("2 triangles highlighted"), Faces.HighlightedTriangles, 2);
	TestEqual(TEXT("The display mesh is the box only (no markers for a face selection)"), Faces.DisplayMesh.TriangleCount(), 12);
	TestEqual(TEXT("2 triangles carry the selected colour"), CountTrianglesColoured(Faces.DisplayMesh, GetSelectedFaceColor()), 2);
	TestEqual(TEXT("10 carry the base colour"), CountTrianglesColoured(Faces.DisplayMesh, GetBaseColor()), 10);
	TestEqual(TEXT("Summary: Selected"), SummaryValue(Faces, TEXT("Selected")), FString(TEXT("2")));
	TestEqual(TEXT("Summary: Total"), SummaryValue(Faces, TEXT("Total")), FString(TEXT("12")));
	TestEqual(TEXT("Summary: Element Type"), SummaryValue(Faces, TEXT("Element Type")), FString(TEXT("Triangles")));
	if (TestEqual(TEXT("2 element rows"), Faces.Elements.Num(), 2))
	{
		for (const FElementRow& Row : Faces.Elements) { TestTrue(TEXT("Each row's normal faces up"), Row.Normal.Z > 0.9); }
	}

	// The table: one Summary row in @Data, one Elements row per selected triangle.
	UPCGParamData* Table = MakeTable(Faces);
	TestEqual(TEXT("Elements table has 2 rows"), static_cast<int32>(Table->ConstMetadata()->GetItemCountForChild()), 2);
	const FPCGMetadataDomain* DataDomain = Table->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data);
	const FPCGMetadataAttribute<FString>* Selected = DataDomain ? DataDomain->GetConstTypedAttribute<FString>(TEXT("Selected")) : nullptr;
	if (TestNotNull(TEXT("Summary table has a Selected column"), Selected))
	{
		TestEqual(TEXT("Summary table: Selected = 2"), Selected->GetValueFromItemKey(PCGFirstEntryKey), FString(TEXT("2")));
	}

	// Edges: the top face's 5 edges (4 rim, 1 diagonal) each drawn once as a 12-triangle box.
	const FDisplay Edges = BuildDisplay(BoxTopFaceSelection(Box.MeshData.Get(), EGeometryElementType::Edge));
	TestEqual(TEXT("5 edges highlighted (each side of the diagonal counted once)"), Edges.HighlightedEdges, 5);
	TestEqual(TEXT("Edge markers: 12 triangles each"), Edges.DisplayMesh.TriangleCount(), 12 + 5 * 12);
	TestEqual(TEXT("No triangle tinted for an edge selection"), CountTrianglesColoured(Edges.DisplayMesh, GetSelectedFaceColor()), 0);

	// Vertices: the top face's 4 corners.
	const FDisplay Vertices = BuildDisplay(BoxTopFaceSelection(Box.MeshData.Get(), EGeometryElementType::Vertex));
	TestEqual(TEXT("4 vertices highlighted"), Vertices.HighlightedVertices, 4);
	TestEqual(TEXT("Vertex markers: 12 triangles each"), Vertices.DisplayMesh.TriangleCount(), 12 + 4 * 12);

	// The display data for the debug view is the display mesh with the vertex-colour material.
	const UPCGDynamicMeshData* DisplayData = MakeDisplayData(Faces);
	TestEqual(TEXT("Display data carries the display mesh"), DisplayData->GetDynamicMesh()->GetMeshRef().TriangleCount(), 12);
	TestTrue(TEXT("Display data uses the vertex-colour material"), DisplayData->GetMaterials().Num() == 1 && DisplayData->GetMaterials()[0] == GetDisplayMaterial());
	TestNotNull(TEXT("The vertex-colour material loads"), GetDisplayMaterial());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationBuilderPreviewTest,
	"PCGUtils.DynMesh.Visualization.BuilderPreview", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationBuilderPreviewTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	using namespace PCGUtilsDynMeshDisplay;
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = BoxTopSelectedBuilder();
	if (!TestNotNull(TEXT("Box -> Realize Selection gives a Builder"), Builder)) { return false; }
	const uint32 CrcBefore = Builder->GetOrComputeCrc(true).GetValue();

	const FBuilderPreview Preview = BuildBuilderPreview(Builder);
	if (!TestTrue(TEXT("The preview builds"), Preview.bBuilt)) { return false; }
	const UPCGDynamicMeshData* Realised = RealizeAtPreviewSeed(Builder);
	if (!TestNotNull(TEXT("Realize Builders builds the same Builder"), Realised)) { return false; }

	const FDynamicMesh3& A = Preview.MeshData->GetDynamicMesh()->GetMeshRef();
	const FDynamicMesh3& B = Realised->GetDynamicMesh()->GetMeshRef();
	TestEqual(TEXT("Preview = realised: vertex count"), A.VertexCount(), B.VertexCount());
	TestEqual(TEXT("Preview = realised: triangle count"), A.TriangleCount(), B.TriangleCount());
	TestTrue(TEXT("Preview = realised: bounds"), A.GetBounds(true).Min.Equals(B.GetBounds(true).Min, 1e-3) && A.GetBounds(true).Max.Equals(B.GetBounds(true).Max, 1e-3));
	TestTrue(TEXT("Preview = realised: same vertex positions in order"), [&]
	{
		if (A.MaxVertexID() != B.MaxVertexID()) { return false; }
		for (const int32 VertexID : A.VertexIndicesItr()) { if (!B.IsVertex(VertexID) || !A.GetVertex(VertexID).Equals(B.GetVertex(VertexID), 1e-3)) { return false; } }
		return true;
	}());

	// The preview keeps the active selection Realize Builders drops, and the display shows it.
	if (TestTrue(TEXT("The preview carries the active selection"), Preview.SelectionData.IsValid()))
	{
		TestEqual(TEXT("Active selection: the top face"), Preview.SelectionData->GetSelection().Selection.Num(), 2);
	}
	const FDisplay Display = BuildDisplay(Builder);
	TestEqual(TEXT("Kind"), Display.Kind, FString(TEXT("DynMesh Builder")));
	TestEqual(TEXT("Status"), SummaryValue(Display, TEXT("Status")), FString(TEXT("Built")));
	TestEqual(TEXT("Builder display: 2 triangles highlighted"), Display.HighlightedTriangles, 2);
	TestEqual(TEXT("Builder display: 12 triangles shown"), Display.ShownTriangles, 12);
	TestTrue(TEXT("Status line names the preview seed"), Display.StatusLine.Contains(TEXT("one seed at the origin")));
	TestTrue(TEXT("Chain is described"), SummaryValue(Display, TEXT("Chain")).Contains(TEXT("->")));

	// Display only: the Builder itself is unchanged.
	TestEqual(TEXT("The Builder's full CRC is unchanged by previewing"), Builder->GetOrComputeCrc(true).GetValue(), CrcBefore);
	const UPCGDynamicMeshData* RealisedAgain = RealizeAtPreviewSeed(Builder);
	TestTrue(TEXT("Realising after a preview gives the same mesh"), RealisedAgain && RealisedAgain->GetDynamicMesh()->GetMeshRef().TriangleCount() == B.TriangleCount());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationBuilderFailureTest, FPCGUtilsDynMeshVisualizationFailureTestBase,
	"PCGUtils.DynMesh.Visualization.BuilderFailure", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationBuilderFailureTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	using namespace PCGUtilsDynMeshDisplay;

	// A Box Builder with no primitive, and a process decorator with no child: both broken, neither may crash.
	UPCGPrimitiveBuilderFactoryData* NoPrimitive = NewObject<UPCGPrimitiveBuilderFactoryData>();
	UPCGUtilsDynMeshProcessBuilderFactoryData* NoChild = NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>();
	for (const UPCGUtilsDynMeshBuilderFactoryData* Broken : { static_cast<const UPCGUtilsDynMeshBuilderFactoryData*>(NoPrimitive), static_cast<const UPCGUtilsDynMeshBuilderFactoryData*>(NoChild) })
	{
		const FString Name = Broken->GetClass()->GetName();
		const FBuilderPreview Preview = BuildBuilderPreview(Broken);
		TestFalse(Name + TEXT(": preview reports failure"), Preview.bBuilt);
		TestTrue(Name + TEXT(": preview says why"), !Preview.Messages.IsEmpty() && !Preview.Messages[0].IsEmpty());
		const FDisplay Display = BuildDisplay(Broken);
		TestFalse(Name + TEXT(": nothing drawn"), Display.bHasMesh);
		TestEqual(Name + TEXT(": Status"), SummaryValue(Display, TEXT("Status")), FString(TEXT("Failed")));
		TestTrue(Name + TEXT(": Message column filled"), SummaryValue(Display, TEXT("Message")).Len() > 0 && SummaryValue(Display, TEXT("Message")) != TEXT("<missing>"));
		TestTrue(Name + TEXT(": the viewport line says why"), !Display.StatusLine.IsEmpty());
		AddInfo(Name + TEXT(": ") + Display.StatusLine + TEXT(" | ") + SummaryValue(Display, TEXT("Message")));
	}

	// A Builder that fails at the seed: Extrude needs a selection; with nothing selected the decorator either fails
	// or builds the box unchanged. Either way the preview must answer without crashing.
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	const FPCGDataCollection Output = Run(Extrude, BoxBuilder(), TEXT("In"), nullptr, NAME_None);
	const TArray<FPCGTaggedData> Out = Output.GetInputsByPin(TEXT("Out"));
	if (!Out.IsEmpty())
	{
		const FDisplay Display = BuildDisplay(Out[0].Data);
		TestTrue(TEXT("Extrude with no selection: the display answers"), !Display.StatusLine.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationSelectorTest,
	"PCGUtils.DynMesh.Visualization.Selectors", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationSelectorTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	using namespace PCGUtilsDynMeshDisplay;

	// A pure rule: no mesh, a summary of the rule.
	const FDisplay Rule = BuildDisplay(ByNormal(FVector::UpVector, 0.9));
	TestEqual(TEXT("Rule: kind"), Rule.Kind, FString(TEXT("DynMesh Selector (Rule)")));
	TestFalse(TEXT("Rule: nothing drawn"), Rule.bHasMesh);
	TestEqual(TEXT("Rule: named"), SummaryValue(Rule, TEXT("Rule")), FString(TEXT("Normal")));
	TestTrue(TEXT("Rule: its direction is listed"), SummaryValue(Rule, TEXT("Reference Direction")).Contains(TEXT("Z=1")));
	TestTrue(TEXT("Rule: its comparison is listed"), SummaryValue(Rule, TEXT("Comparison")) != TEXT("<missing>"));
	TestTrue(TEXT("Rule: its invert flag is listed"), SummaryValue(Rule, TEXT("Invert Selection")) != TEXT("<missing>"));
	TestTrue(TEXT("Rule: the viewport line says it is a rule"), Rule.StatusLine.Contains(TEXT("rule")));
	TestEqual(TEXT("Rule: the table has a summary and no element rows"), static_cast<int32>(MakeTable(Rule)->ConstMetadata()->GetItemCountForChild()), 0);

	// A bound Selector from a realised input: its region drawn on the node's output.
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	Extrude->bOutputResultSelector = true;
	const FBuilderPreview Box = BuildBuilderPreview(BoxBuilder());
	if (!TestTrue(TEXT("The box builds"), Box.bBuilt)) { return false; }
	const FPCGDataCollection Realised = Run(Extrude, Box.MeshData.Get(), TEXT("In"), ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	const TArray<FPCGTaggedData> Results = Realised.GetInputsByPin(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	if (TestEqual(TEXT("Realised: one Result"), Results.Num(), 1))
	{
		const FDisplay Bound = BuildDisplay(Results[0].Data);
		TestEqual(TEXT("Bound: kind"), Bound.Kind, FString(TEXT("DynMesh Selector (Bound)")));
		TestTrue(TEXT("Bound: drawn on the output mesh"), Bound.bHasMesh);
		TestTrue(TEXT("Bound: the extruded region is highlighted"), Bound.HighlightedTriangles > 0);
		TestTrue(TEXT("Bound: not every triangle is highlighted"), Bound.HighlightedTriangles < Bound.ShownTriangles);
		TestEqual(TEXT("Bound: one mesh"), SummaryValue(Bound, TEXT("Bound Meshes")), FString(TEXT("1")));
	}

	// A bound Selector from a Builder input: drawn on the Builder's preview.
	const FPCGDataCollection Deferred = Run(Extrude, BoxBuilder(), TEXT("In"), ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	const TArray<FPCGTaggedData> DeferredResults = Deferred.GetInputsByPin(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	if (TestEqual(TEXT("Builder: one Result"), DeferredResults.Num(), 1))
	{
		const FDisplay Bound = BuildDisplay(DeferredResults[0].Data);
		TestTrue(TEXT("Builder-bound: drawn on the preview"), Bound.bHasMesh);
		TestTrue(TEXT("Builder-bound: region highlighted"), Bound.HighlightedTriangles > 0);
		TestTrue(TEXT("Builder-bound: says it is a Builder preview"), Bound.StatusLine.Contains(TEXT("Builder preview")));
		if (Results.Num() == 1)
		{
			TestEqual(TEXT("Builder-bound highlights as many triangles as realised-bound"), Bound.HighlightedTriangles, BuildDisplay(Results[0].Data).HighlightedTriangles);
		}
	}
	return true;
}

// Select | Bind and a bound compositor (2026-12-07): solved on the bound mesh, the Summary names what it is bound to
// and how it was composed, and the counts equal what a consumer gets.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVisualizationBoundCompositorTest,
	"PCGUtils.DynMesh.Visualization.BoundCompositor", PCGUtilsDynMeshVisualizationTests::Flags)
bool FPCGUtilsDynMeshVisualizationBoundCompositorTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVisualizationTests;
	using namespace PCGUtilsDynMeshDisplay;
	const FBuilderPreview Box = BuildBuilderPreview(BoxBuilder());
	if (!TestTrue(TEXT("The box builds"), Box.bBuilt)) { return false; }
	const UPCGDynamicMeshData* Mesh = Box.MeshData.Get();

	auto Bind = [&](const UPCGData* Target, const UPCGUtilsDynMeshSelectionFactoryData* Rule) -> const UPCGUtilsDynMeshSelectionFactoryData*
	{
		const FPCGDataCollection Out = Run(NewObject<UPCGDynMeshBindSelectionSettings>(), Target, PCGDynMeshBindSelectionConstants::MeshPin,
			Rule, PCGDynMeshBindSelectionConstants::SelectorInputPin);
		return Out.TaggedData.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshSelectionFactoryData>(Out.TaggedData[0].Data);
	};
	// OR(bound up, rule down): top and bottom faces, 4 triangles of 12.
	const UPCGUtilsDynMeshSelectionFactoryData* BoundUp = Bind(Mesh, ByNormal(FVector::UpVector, 0.9));
	UPCGDynMeshSelectionFactoryGroupProviderSettings* Or = NewObject<UPCGDynMeshSelectionFactoryGroupProviderSettings>();
	Or->Mode = EPCGUtilsDynMeshSelectionFactoryGroupMode::Or;
	FPCGDataCollection Collection;
	for (const UPCGData* Input : { static_cast<const UPCGData*>(BoundUp), static_cast<const UPCGData*>(ByNormal(-FVector::UpVector, 0.9)) })
	{
		FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
		Tagged.Data = Input;
		Tagged.Pin = PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin;
	}
	Collection.TaggedData.Emplace_GetRef().Data = Or;
	const FPCGElementPtr Element = Or->GetElement();
	TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
	Context->AsyncState.bIsRunningOnMainThread = true;
	Context->AsyncState.NumAvailableTasks = 1;
	while (!Element->Execute(Context.Get())) {}
	const UPCGData* Composed = Context->OutputData.TaggedData.IsEmpty() ? nullptr : Context->OutputData.TaggedData[0].Data;
	if (!TestNotNull(TEXT("OR emits a Selector"), Composed)) { return false; }

	const FDisplay Display = BuildDisplay(Composed);
	TestEqual(TEXT("Kind"), Display.Kind, FString(TEXT("DynMesh Selector (Bound)")));
	TestTrue(TEXT("Drawn on the bound mesh"), Display.bHasMesh);
	TestEqual(TEXT("Top and bottom are highlighted (4 triangles)"), Display.HighlightedTriangles, 4);
	TestEqual(TEXT("Every triangle of the box is shown"), Display.ShownTriangles, Mesh->GetDynamicMesh()->GetMeshRef().TriangleCount());
	TestTrue(TEXT("Bound By names the OR node"), SummaryValue(Display, TEXT("Bound By")).Contains(TEXT("OR")));
	TestTrue(TEXT("Bound To names the mesh"), SummaryValue(Display, TEXT("Bound To")).StartsWith(TEXT("DynMesh")));
	const FString Composition = SummaryValue(Display, TEXT("Composition"));
	TestTrue(FString::Printf(TEXT("Composition shows OR over a bound input (%s)"), *Composition), Composition.StartsWith(TEXT("OR(")) && Composition.Contains(TEXT("[bound]")));
	TestTrue(TEXT("Triangle count as a consumer gets it"), SummaryValue(Display, TEXT("Selected Triangles")).StartsWith(TEXT("4 of ")));
	// Vertices and edges: the row must equal what a vertex or edge consumer gets from direct evaluation.
	for (const TPair<EGeometryElementType, const TCHAR*> Row : { TPair<EGeometryElementType, const TCHAR*>(EGeometryElementType::Vertex, TEXT("Selected Vertices")),
		TPair<EGeometryElementType, const TCHAR*>(EGeometryElementType::Edge, TEXT("Selected Edges")) })
	{
		FPCGContext EvalContext;
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Row.Key;
		const FDynamicMesh3& BoxMesh = Mesh->GetDynamicMesh()->GetMeshRef();
		FGeometrySelection Selection;
		int32 Expected = -1;
		if (PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Cast<UPCGUtilsDynMeshSelectionFactoryData>(Composed),
			FPCGUtilsDynMeshSelectionEvaluationContext(Mesh, BoxMesh, Domain), &EvalContext, Selection))
		{
			TArray<int32> IDs;
			if (!Selection.IsEmpty())
			{
				FGeometryScriptMeshSelection Script;
				Script.SetSelection(Selection);
				Script.ConvertToMeshIndexArray(BoxMesh, IDs, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Row.Key));
			}
			Expected = TSet<int32>(IDs).Num();
		}
		const FString Value = SummaryValue(Display, Row.Value);
		TestTrue(FString::Printf(TEXT("%s = direct evaluation (%s vs %d)"), Row.Value, *Value, Expected), Value.StartsWith(FString::Printf(TEXT("%d of "), Expected)));
	}
	TestTrue(TEXT("Status line says bound and by what"), Display.StatusLine.Contains(TEXT("Bound Selector (OR)")));

	// Bind on a Builder: drawn on the Builder's preview, the same highlight as on the realised box.
	const FDisplay OnBuilder = BuildDisplay(Bind(BoxBuilder(), ByNormal(FVector::UpVector, 0.9)));
	TestTrue(TEXT("Builder-bound: drawn"), OnBuilder.bHasMesh);
	TestEqual(TEXT("Builder-bound: top face highlighted"), OnBuilder.HighlightedTriangles, 2);
	TestTrue(TEXT("Builder-bound: says it is a Builder preview"), OnBuilder.StatusLine.Contains(TEXT("Builder preview")));
	TestEqual(TEXT("Bind on the realised box highlights the same"), BuildDisplay(BoundUp).HighlightedTriangles, 2);
	return true;
}

#endif
