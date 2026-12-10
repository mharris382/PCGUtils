// Copyright Max Harris
//
// Iterations, the inline transform and the topology nodes' named Selection Outputs (2026-12-08). Builder parity and cache
// identity for these are in PCGUtils.DynMesh.BuilderParity.Iterations*.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Curves/CurveFloat.h"
#include "Curves/CurveVector.h"
#include "PCGParamData.h"
#include "Details/PCGUtilsFloatCurveInput.h"
#include "Metadata/PCGMetadata.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Tests/PCGUtilsDynMeshCurveInputTestTypes.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshInset.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "Types/PCGUtilsDynMeshInlineTransform.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace PCGUtilsDynMeshIterationsTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGDynamicMeshData* IterBox(double Size = 100.0)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, Size, Size, Size, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	/**
	 * A fresh Extrude as a node in a graph with nothing wired to its outputs. Settings with no node count every output as
	 * wired (unknown wiring does the work), so a test of what a default node leaves on the mesh needs a real node: there
	 * an unwired Result (on by default since 2026-12-09) writes no layer.
	 */
	UPCGDynMeshExtrudeSettings* IterUnwiredExtrude(const UPCGNode*& OutNode)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage());
		UPCGSettings* Settings = nullptr;
		OutNode = Graph->AddNodeOfType(UPCGDynMeshExtrudeSettings::StaticClass(), Settings);
		return Cast<UPCGDynMeshExtrudeSettings>(Settings);
	}

	FPCGDataCollection IterRun(UPCGSettings* Settings, const UPCGData* Data, const UPCGData* Selector = nullptr, FName MainPin = TEXT("In"),
		const UPCGNode* Node = nullptr)
	{
		FPCGDataCollection Input;
		FPCGTaggedData& Main = Input.TaggedData.Emplace_GetRef();
		Main.Data = Data;
		Main.Pin = MainPin;
		if (Selector)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = Selector;
			Tagged.Pin = TEXT("Selector");
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, Node)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 10; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	const UPCGData* IterOut(const FPCGDataCollection& Output, FName Pin = TEXT("Out"))
	{
		const TArray<FPCGTaggedData> Values = Output.GetInputsByPin(Pin);
		return Values.Num() == 1 ? Values[0].Data.Get() : nullptr;
	}

	const UPCGDynamicMeshData* IterMesh(const UPCGData* Data)
	{
		const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		return Selection ? Selection->GetSourceMeshData() : Cast<UPCGDynamicMeshData>(Data);
	}

	const FDynamicMesh3* IterMeshPtr(const UPCGData* Data)
	{
		const UPCGDynamicMeshData* Mesh = IterMesh(Data);
		return Mesh ? Mesh->GetDynamicMesh()->GetMeshPtr() : nullptr;
	}

	/** The triangles of the Result selection on the main output (Output Selection Data on). */
	TArray<int32> IterResultTriangles(const FPCGDataCollection& Output)
	{
		TArray<int32> Triangles;
		if (const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(IterOut(Output)))
		{
			for (const uint64 ID : Selection->GetSelection().Selection) { Triangles.Add(FGeoSelectionID(ID).GeometryID); }
		}
		Triangles.Sort();
		return Triangles;
	}

	double IterMeanZ(const FDynamicMesh3& Mesh, const TArray<int32>& Triangles)
	{
		double Sum = 0.0;
		for (const int32 TriangleID : Triangles) { Sum += Mesh.GetTriCentroid(TriangleID).Z; }
		return Triangles.IsEmpty() ? TNumericLimits<double>::Lowest() : Sum / Triangles.Num();
	}

	/** Same vertex positions at the same IDs, the same triangles, and the same PolyGroup partition (groups up to renumbering). */
	bool IterSameMesh(const FDynamicMesh3& A, const FDynamicMesh3& B, FString& OutWhy)
	{
		if (A.VertexCount() != B.VertexCount()) { OutWhy = FString::Printf(TEXT("vertex count %d vs %d"), A.VertexCount(), B.VertexCount()); return false; }
		if (A.TriangleCount() != B.TriangleCount()) { OutWhy = FString::Printf(TEXT("triangle count %d vs %d"), A.TriangleCount(), B.TriangleCount()); return false; }
		for (const int32 VertexID : A.VertexIndicesItr())
		{
			if (!B.IsVertex(VertexID) || !A.GetVertex(VertexID).Equals(B.GetVertex(VertexID), 1.e-3))
			{
				OutWhy = FString::Printf(TEXT("vertex %d differs"), VertexID);
				return false;
			}
		}
		TMap<int32, int32> AToB, BToA;
		for (const int32 TriangleID : A.TriangleIndicesItr())
		{
			if (!B.IsTriangle(TriangleID) || A.GetTriangle(TriangleID) != B.GetTriangle(TriangleID))
			{
				OutWhy = FString::Printf(TEXT("triangle %d differs"), TriangleID);
				return false;
			}
			const int32 GA = A.GetTriangleGroup(TriangleID), GB = B.GetTriangleGroup(TriangleID);
			if (AToB.FindOrAdd(GA, GB) != GB || BToA.FindOrAdd(GB, GA) != GA)
			{
				OutWhy = FString::Printf(TEXT("PolyGroup partition differs at triangle %d"), TriangleID);
				return false;
			}
		}
		return true;
	}

	TSet<int32> IterSelect(const UPCGData* SelectorData, const UPCGDynamicMeshData* Data, EGeometryElementType Type)
	{
		TSet<int32> IDs;
		const auto* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(SelectorData);
		if (!Selector || !Data) { return IDs; }
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		const FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, *Data->GetDynamicMesh()->GetMeshPtr(), Domain);
		FGeometrySelection Selection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Evaluation, nullptr, Selection) || Selection.IsEmpty()) { return IDs; }
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> Array;
		Script.ConvertToMeshIndexArray(*Data->GetDynamicMesh()->GetMeshPtr(), Array, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		IDs.Append(Array);
		return IDs;
	}

	const FDynamicMeshPolygroupAttribute* IterLayer(const FDynamicMesh3& Mesh, FName Name)
	{
		if (!Mesh.HasAttributes()) { return nullptr; }
		for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName() == Name) { return Mesh.Attributes()->GetPolygroupLayer(Index); }
		}
		return nullptr;
	}

	/** Two separate 10 x 10 quads in the XY plane: A at x 0..10, B at x 20..30. Vertices 0-3 and 4-7. */
	FDynamicMesh3 IterTwoQuads()
	{
		FDynamicMesh3 Mesh;
		for (const double X0 : { 0.0, 20.0 })
		{
			const int32 V0 = Mesh.AppendVertex(FVector3d(X0, 0, 0));
			const int32 V1 = Mesh.AppendVertex(FVector3d(X0 + 10, 0, 0));
			const int32 V2 = Mesh.AppendVertex(FVector3d(X0 + 10, 10, 0));
			const int32 V3 = Mesh.AppendVertex(FVector3d(X0, 10, 0));
			Mesh.AppendTriangle(V0, V2, V1);
			Mesh.AppendTriangle(V0, V3, V2);
		}
		return Mesh;
	}

	FPCGUtilsDynMeshTransformTarget IterAllFaces(const FDynamicMesh3& Mesh)
	{
		FPCGUtilsDynMeshTransformTarget Target;
		for (const int32 VertexID : Mesh.VertexIndicesItr()) { Target.Vertices.Add(VertexID); }
		for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Target.Triangles.Add(TriangleID); }
		return Target;
	}

	FPCGUtilsDynMeshInlineTransform IterEnabled()
	{
		FPCGUtilsDynMeshInlineTransform Transform;
		Transform.bEnabled = true;
		return Transform;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationsMatchChainTest, "PCGUtils.DynMesh.Iterations.MatchChainedNodes", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationsMatchChainTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	auto Check = [&](const TCHAR* Name, TFunction<UPCGUtilsDynMeshTopologyProcessBaseSettings*()> Make)
	{
		UPCGDynamicMeshData* Box = IterBox();
		UPCGUtilsDynMeshTopologyProcessBaseSettings* Iterated = Make();
		Iterated->Iterations = 4;
		const FDynamicMesh3* IteratedMesh = IterMeshPtr(IterOut(IterRun(Iterated, Box, Up)));

		const UPCGData* Current = Box;
		const UPCGData* Selector = Up;
		for (int32 Step = 0; Step < 4; ++Step)
		{
			UPCGUtilsDynMeshTopologyProcessBaseSettings* Node = Make();
			Node->bOutputResultSelector = true;
			Node->ResultPolygroupName = FName(*FString::Printf(TEXT("Chain%d"), Step));
			const FPCGDataCollection Output = IterRun(Node, Current, Selector);
			Current = IterOut(Output);
			Selector = IterOut(Output, TEXT("Result"));
		}
		const FDynamicMesh3* ChainMesh = IterMeshPtr(Current);
		if (!TestNotNull(FString::Printf(TEXT("%s: iterated node produced a mesh"), Name), IteratedMesh) ||
			!TestNotNull(FString::Printf(TEXT("%s: chain produced a mesh"), Name), ChainMesh)) { return; }
		FString Why;
		TestTrue(FString::Printf(TEXT("%s x4 equals four chained nodes wired Result to Selector (%s)"), Name, *Why), IterSameMesh(*IteratedMesh, *ChainMesh, Why));
		if (!Why.IsEmpty()) { AddInfo(Why); }
	};
	Check(TEXT("Inset"), [] { auto* Node = NewObject<UPCGDynMeshInsetSettings>(); Node->Distance.Constant = 8; return Node; });
	Check(TEXT("Extrude"), [] { auto* Node = NewObject<UPCGDynMeshExtrudeSettings>(); Node->Distance.Constant = 15; return Node; });
	Check(TEXT("Extrude along face normals"), [] { auto* Node = NewObject<UPCGDynMeshExtrudeSettings>(); Node->Distance.Constant = 15; Node->ExtrudeDirection = EPCGUtilsDynMeshExtrudeDirection::FaceNormals; return Node; });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationsAmountTest, "PCGUtils.DynMesh.Iterations.AmountAndVariation", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationsAmountTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	// The box top is at 50: the cap's height after the passes is 50 plus the distance they moved together.
	auto CapHeight = [&](double Distance, int32 Iterations, EPCGUtilsDynMeshIterationAmount Amount, EPCGUtilsDynMeshIterationVariation Variation,
		TFunction<void(UPCGDynMeshExtrudeSettings*)> Extra = nullptr)
	{
		auto* Node = NewObject<UPCGDynMeshExtrudeSettings>();
		Node->Distance.Constant = Distance;
		Node->Iterations = Iterations;
		Node->IterationAmount = Amount;
		Node->IterationVariation = Variation;
		Node->bOutputSelectionData = true;
		if (Extra) { Extra(Node); }
		const FPCGDataCollection Output = IterRun(Node, IterBox(), Up);
		const FDynamicMesh3* Mesh = IterMeshPtr(IterOut(Output));
		return Mesh ? IterMeanZ(*Mesh, IterResultTriangles(Output)) : -1.0;
	};
	using EAmount = EPCGUtilsDynMeshIterationAmount;
	using EVar = EPCGUtilsDynMeshIterationVariation;
	TestEqual(TEXT("One pass is the node as before"), CapHeight(20, 1, EAmount::PerIteration, EVar::Constant), 70.0, 1.e-3);
	TestEqual(TEXT("Per Iteration: 4 x 10 = 40"), CapHeight(10, 4, EAmount::PerIteration, EVar::Constant), 90.0, 1.e-3);
	TestEqual(TEXT("Total: 40 shared by 4 passes = 40"), CapHeight(40, 4, EAmount::Total, EVar::Constant), 90.0, 1.e-3);
	auto Half = [](UPCGDynMeshExtrudeSettings* Node) { Node->IterationMultiplier = 0.5; };
	TestEqual(TEXT("Multiplier 0.5, Per Iteration: 8 + 4 + 2 + 1 = 15"), CapHeight(8, 4, EAmount::PerIteration, EVar::Multiplier, Half), 65.0, 1.e-3);
	TestEqual(TEXT("Multiplier 0.5, Total: the passes sum to the amount (30)"), CapHeight(30, 4, EAmount::Total, EVar::Multiplier, Half), 80.0, 1.e-3);
	auto Ramp = [](UPCGDynMeshExtrudeSettings* Node)
	{
		FRichCurve* Curve = Node->IterationCurve.LocalCurve.GetRichCurve();
		Curve->Reset();
		Curve->AddKey(0.f, 1.f);
		Curve->AddKey(1.f, 3.f);
	};
	// Three passes read the curve at 0, 0.5 and 1: weights 1, 2, 3 (the default key interpolation is cubic; a two-key
	// curve with auto tangents is still the straight line here).
	TestEqual(TEXT("Curve 1..3, Per Iteration: 5 x (1 + 2 + 3) = 30"), CapHeight(5, 3, EAmount::PerIteration, EVar::Curve, Ramp), 80.0, 0.05);
	TestEqual(TEXT("Curve 1..3, Total: the passes sum to the amount (60)"), CapHeight(60, 3, EAmount::Total, EVar::Curve, Ramp), 110.0, 1.e-3);
	TestEqual(TEXT("The default curve is the flat line at 1"), CapHeight(10, 3, EAmount::PerIteration, EVar::Curve), 80.0, 1.e-3);
	auto NoKeys = [](UPCGDynMeshExtrudeSettings* Node) { Node->IterationCurve.LocalCurve.GetRichCurve()->Reset(); };
	TestEqual(TEXT("An empty curve is the flat line at 1"), CapHeight(10, 3, EAmount::PerIteration, EVar::Curve, NoKeys), 80.0, 1.e-3);

	// The weights a node computes.
	auto* Node = NewObject<UPCGDynMeshInsetSettings>();
	Node->Iterations = 3;
	Node->IterationVariation = EVar::Multiplier;
	Node->IterationMultiplier = 2.0;
	const TArray<double> Weights = Node->ComputePassWeights();
	TestTrue(TEXT("Multiplier 2 weighs 1, 2, 4"), Weights.Num() == 3 && Weights[0] == 1.0 && Weights[1] == 2.0 && Weights[2] == 4.0);
	auto* Bevel = NewObject<UPCGBevelEdgesSettings>();
	Bevel->Iterations = 3;
	TestEqual(TEXT("Bevel does not iterate: one pass whatever Iterations says"), Bevel->GetEffectiveIterations(), 1);
	TestFalse(TEXT("Bevel hides the Iterations settings"), Bevel->CanIterate());

	// Weights summing to zero cannot share a total: a precise error, the node fails.
	AddExpectedMessagePlain(TEXT("Amount Is Total: the weights of the 2 passes sum to 0"), ELogVerbosity::Error);
	auto* Zero = NewObject<UPCGDynMeshExtrudeSettings>();
	Zero->Distance.Constant = 10;
	Zero->Iterations = 2;
	Zero->IterationAmount = EAmount::Total;
	Zero->IterationVariation = EVar::Multiplier;
	Zero->IterationMultiplier = -1.0;
	IterRun(Zero, IterBox(), Up);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationsStopTest, "PCGUtils.DynMesh.Iterations.StopsWhenNothingLeft", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationsStopTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	// The 100 x 100 top insets by 20 per pass: 60 wide, then 20 wide; a third 20 inset would cross the middle (10 away).
	AddExpectedMessagePlain(TEXT("stopped before pass 3 of 5"), ELogVerbosity::Warning);
	auto* Inset = NewObject<UPCGDynMeshInsetSettings>();
	Inset->Distance.Constant = 20;
	Inset->Iterations = 5;
	Inset->bOutputSelectionData = true;
	const FPCGDataCollection Output = IterRun(Inset, IterBox(), Up);
	const FDynamicMesh3* Mesh = IterMeshPtr(IterOut(Output));
	if (!TestNotNull(TEXT("The node still emits the mesh of the last good pass"), Mesh)) { return false; }
	TestEqual(TEXT("Two passes ran: 12 + 2 x 8 triangles"), Mesh->TriangleCount(), 28);
	double MaxX = 0.0;
	for (const int32 TriangleID : IterResultTriangles(Output))
	{
		const FIndex3i T = Mesh->GetTriangle(TriangleID);
		for (int32 Corner = 0; Corner < 3; ++Corner) { MaxX = FMath::Max(MaxX, Mesh->GetVertex(T[Corner]).X); }
	}
	TestEqual(TEXT("The result is pass 2's inner faces, 10 from the middle"), MaxX, 10.0, 1.e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationsPassLayerTest, "PCGUtils.DynMesh.Iterations.PassLayerAndGroups", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationsPassLayerTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	auto* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	Extrude->Distance.Constant = 10;
	Extrude->Iterations = 3;
	Extrude->bWritePassLayer = true;
	Extrude->PassLayerName = TEXT("Pass");
	const FDynamicMesh3* Mesh = IterMeshPtr(IterOut(IterRun(Extrude, IterBox(), Up)));
	if (!TestNotNull(TEXT("Mesh produced"), Mesh)) { return false; }
	const FDynamicMeshPolygroupAttribute* Layer = IterLayer(*Mesh, TEXT("Pass"));
	if (!TestNotNull(TEXT("Pass layer written under its name"), Layer)) { return false; }
	TMap<int32, int32> Counts;
	TMap<int32, TSet<int32>> GroupsByPass;
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		const int32 Pass = Layer->GetValue(TriangleID);
		++Counts.FindOrAdd(Pass);
		GroupsByPass.FindOrAdd(Pass).Add(Mesh->GetTriangleGroup(TriangleID));
	}
	TestEqual(TEXT("Untouched faces: 0 (the box's other 10 triangles)"), Counts.FindRef(0), 10);
	TestEqual(TEXT("Pass 1: its 8 side triangles"), Counts.FindRef(1), 8);
	TestEqual(TEXT("Pass 2: its 8 side triangles"), Counts.FindRef(2), 8);
	TestEqual(TEXT("Pass 3: its sides and the cap it moved last"), Counts.FindRef(3), 10);
	const TSet<int32> One = GroupsByPass.FindRef(1), Two = GroupsByPass.FindRef(2);
	TestTrue(TEXT("New faces' default PolyGroups stay distinct per pass"), !One.IsEmpty() && One.Intersect(Two).IsEmpty());

	// Off by default: no layer. A fresh node in a graph, outputs unwired (an unwired Result writes no layer either).
	const UPCGNode* PlainNode = nullptr;
	auto* Plain = IterUnwiredExtrude(PlainNode);
	Plain->Iterations = 3;
	const FDynamicMesh3* PlainMesh = IterMeshPtr(IterOut(IterRun(Plain, IterBox(), Up, TEXT("In"), PlainNode)));
	TestTrue(TEXT("No pass layer unless asked"), PlainMesh && (!PlainMesh->HasAttributes() || PlainMesh->Attributes()->NumPolygroupLayers() == 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTopologyNamedOutputsTest, "PCGUtils.DynMesh.SelectorOutputs.ExtrudeInsetBevel", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsTopologyNamedOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	auto CheckCounts = [&](const TCHAR* Node, UPCGSettings* Settings, const UPCGData* Selector,
		TArray<TTuple<const TCHAR*, EGeometryElementType, int32>> Expected)
	{
		const FPCGDataCollection Output = IterRun(Settings, IterBox(), Selector);
		const UPCGDynamicMeshData* Mesh = IterMesh(IterOut(Output));
		if (!TestNotNull(FString::Printf(TEXT("%s: mesh produced"), Node), Mesh)) { return; }
		for (const auto& [Pin, Type, Count] : Expected)
		{
			const UPCGData* Selected = IterOut(Output, Pin);
			if (!TestNotNull(FString::Printf(TEXT("%s: %s pin emits a Selector"), Node, Pin), Selected)) { continue; }
			TestEqual(FString::Printf(TEXT("%s: %s selects %d"), Node, Pin, Count), IterSelect(Selected, Mesh, Type).Num(), Count);
		}
	};
	auto* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	Extrude->Distance.Constant = 20;
	Extrude->CapOutput.bEnabled = Extrude->SidesOutput.bEnabled = Extrude->CapRimOutput.bEnabled = Extrude->BaseRimOutput.bEnabled = true;
	CheckCounts(TEXT("Extrude"), Extrude, Up, {
		{ TEXT("Cap"), EGeometryElementType::Face, 2 }, { TEXT("Sides"), EGeometryElementType::Face, 8 },
		{ TEXT("Cap Rim"), EGeometryElementType::Edge, 4 }, { TEXT("Base Rim"), EGeometryElementType::Edge, 4 } });
	auto* Inset = NewObject<UPCGDynMeshInsetSettings>();
	Inset->Distance.Constant = 20;
	Inset->InnerOutput.bEnabled = Inset->RingOutput.bEnabled = Inset->InnerLoopOutput.bEnabled = Inset->OuterLoopOutput.bEnabled = true;
	CheckCounts(TEXT("Inset"), Inset, Up, {
		{ TEXT("Inner"), EGeometryElementType::Face, 2 }, { TEXT("Ring"), EGeometryElementType::Face, 8 },
		{ TEXT("Inner Loop"), EGeometryElementType::Edge, 4 }, { TEXT("Outer Loop"), EGeometryElementType::Edge, 4 } });
	// Inner Loop at the inset border: every end 30 from the middle on X or Y.
	{
		const FPCGDataCollection Output = IterRun(Inset, IterBox(), Up);
		const UPCGDynamicMeshData* Mesh = IterMesh(IterOut(Output));
		bool bAllAtBorder = Mesh != nullptr;
		for (const int32 VertexID : IterSelect(IterOut(Output, TEXT("Inner Loop")), Mesh, EGeometryElementType::Vertex))
		{
			const FVector3d P = Mesh->GetDynamicMesh()->GetMeshPtr()->GetVertex(VertexID);
			bAllAtBorder &= FMath::IsNearlyEqual(FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)), 30.0, 1.e-3);
		}
		TestTrue(TEXT("Inset: Inner Loop is the inset border"), bAllAtBorder);
	}

	// Bevel every edge of the box: Bevel Faces are the result faces; each Bevel Border edge has a bevel face on one side only.
	auto* Bevel = NewObject<UPCGBevelEdgesSettings>();
	Bevel->BevelFacesOutput.bEnabled = Bevel->BevelBorderOutput.bEnabled = true;
	Bevel->bOutputSelectionData = true;
	const FPCGDataCollection Output = IterRun(Bevel, IterBox(), nullptr, TEXT("Mesh"));
	const UPCGDynamicMeshData* Beveled = IterMesh(IterOut(Output));
	if (TestNotNull(TEXT("Bevel: mesh produced"), Beveled))
	{
		const TSet<int32> Faces = IterSelect(IterOut(Output, TEXT("Bevel Faces")), Beveled, EGeometryElementType::Face);
		TestEqual(TEXT("Bevel Faces are the Result faces"), Faces.Num(), IterResultTriangles(Output).Num());
		TestTrue(TEXT("Bevel made faces"), Faces.Num() > 0);
		const TSet<int32> Border = IterSelect(IterOut(Output, TEXT("Bevel Border")), Beveled, EGeometryElementType::Edge);
		TestTrue(TEXT("Bevel Border selects edges"), Border.Num() > 0);
		const FDynamicMesh3& Mesh = *Beveled->GetDynamicMesh()->GetMeshPtr();
		int32 NotBorder = 0;
		for (const int32 EdgeID : Border)
		{
			const FIndex2i T = Mesh.GetEdgeT(EdgeID);
			const bool bA = Faces.Contains(T.A), bB = T.B != FDynamicMesh3::InvalidID && Faces.Contains(T.B);
			NotBorder += (bA != bB) ? 0 : 1;
		}
		TestEqual(TEXT("Every Bevel Border edge has a bevel face on exactly one side"), NotBorder, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsInlineTransformNodeTest, "PCGUtils.DynMesh.InlineTransform.MatchesTransformNode", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsInlineTransformNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	// Extrude, then Transform on its Cap output (DynMesh Local: about the mesh bounds centre, mesh axes) ...
	auto* Plain = NewObject<UPCGDynMeshExtrudeSettings>();
	Plain->Distance.Constant = 20;
	Plain->CapOutput.bEnabled = true;
	const FPCGDataCollection Extruded = IterRun(Plain, IterBox(), Up);
	auto* Transform = NewObject<UPCGTransformDynMeshSettings>();
	Transform->Space = EPCGUtilsDynMeshTransformSpace::DynMeshLocal;
	Transform->Transform = FTransform(FRotator(0.0, 30.0, 0.0), FVector(5.0, -3.0, 10.0), FVector(1.5, 0.75, 1.0));
	const FDynamicMesh3* Expected = IterMeshPtr(IterOut(IterRun(Transform, IterOut(Extruded), IterOut(Extruded, TEXT("Cap")))));
	// ... equals Extrude with the same transform inline on Cap, pivot DynMesh Bounds centre, Actor Local axes, no pin enabled.
	// A fresh node in a graph with its outputs unwired, so nothing but the target's own region layer could be written.
	const UPCGNode* InlineNode = nullptr;
	auto* Inline = IterUnwiredExtrude(InlineNode);
	Inline->Distance.Constant = 20;
	Inline->InlineTransform.bEnabled = true;
	Inline->InlineTransform.Offset = FVector(5.0, -3.0, 10.0);
	Inline->InlineTransform.Rotation = FRotator(0.0, 30.0, 0.0);
	Inline->InlineTransform.Scale = FVector(1.5, 0.75, 1.0);
	Inline->InlineTransform.Pivot = EPCGUtilsDynMeshTransformPivot::MeshBounds;
	Inline->InlineTransformTarget = TEXT("Cap");
	const FDynamicMesh3* Actual = IterMeshPtr(IterOut(IterRun(Inline, IterBox(), Up, TEXT("In"), InlineNode)));
	if (!TestNotNull(TEXT("Transform chain produced"), Expected) || !TestNotNull(TEXT("Inline produced"), Actual)) { return false; }
	FString Why;
	TestTrue(TEXT("Inline transform on Cap equals Extrude then Transform on the Cap output"), IterSameMesh(*Actual, *Expected, Why));
	if (!Why.IsEmpty()) { AddInfo(Why); }
	TestTrue(TEXT("The region layer written for the target is not left on the result"), !Actual->HasAttributes() || Actual->Attributes()->NumPolygroupLayers() == 0);

	// Target Result (default) is the same here: the result faces are the cap.
	Inline->InlineTransformTarget = TEXT("Result");
	const FDynamicMesh3* OnResult = IterMeshPtr(IterOut(IterRun(Inline, IterBox(), Up)));
	TestTrue(TEXT("Target Result moves the result faces"), OnResult && IterSameMesh(*OnResult, *Expected, Why));

	// Target Cap Rim (edges) moves the rim's ends, which are the cap's corners: same mesh again.
	Inline->InlineTransformTarget = TEXT("Cap Rim");
	const FDynamicMesh3* OnRim = IterMeshPtr(IterOut(IterRun(Inline, IterBox(), Up)));
	TestTrue(TEXT("Target Cap Rim (edges) moves their vertices"), OnRim && IterSameMesh(*OnRim, *Expected, Why));

	// An unknown target is a precise error naming the choices.
	AddExpectedMessagePlain(TEXT("Inline Transform Target is 'Nope'"), ELogVerbosity::Error);
	Inline->InlineTransformTarget = TEXT("Nope");
	IterRun(Inline, IterBox(), Up);

	// Per-iteration transform: a stepped pyramid, each Inset pass followed by a 10 cm lift of its inner faces.
	auto* Stepped = NewObject<UPCGDynMeshInsetSettings>();
	Stepped->Distance.Constant = 10;
	Stepped->Iterations = 3;
	Stepped->PassTransform.bEnabled = true;
	Stepped->PassTransform.Offset = FVector(0, 0, 10);
	Stepped->PassTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::Normal;
	Stepped->bOutputSelectionData = true;
	const FPCGDataCollection SteppedOut = IterRun(Stepped, IterBox(), Up);
	const FDynamicMesh3* SteppedMesh = IterMeshPtr(IterOut(SteppedOut));
	if (TestNotNull(TEXT("Stepped dome produced"), SteppedMesh))
	{
		TestEqual(TEXT("The top is three lifts up (50 + 30)"), IterMeanZ(*SteppedMesh, IterResultTriangles(SteppedOut)), 80.0, 1.e-3);
	}
	Stepped->IterationVariation = EPCGUtilsDynMeshIterationVariation::Multiplier;
	Stepped->IterationMultiplier = 0.5;
	const FPCGDataCollection Falloff = IterRun(Stepped, IterBox(), Up);
	const FDynamicMesh3* FalloffMesh = IterMeshPtr(IterOut(Falloff));
	if (TestNotNull(TEXT("Falloff dome produced"), FalloffMesh))
	{
		TestEqual(TEXT("Multiplier scales the per-pass transform too: 10 + 5 + 2.5"), IterMeanZ(*FalloffMesh, IterResultTriangles(Falloff)), 67.5, 1.e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsInlineTransformApplyTest, "PCGUtils.DynMesh.InlineTransform.PivotsOrientationsAxes", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsInlineTransformApplyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationsTests;
	const FPCGUtilsDynMeshTransformFrames NoFrames;
	auto Run = [&](const FPCGUtilsDynMeshInlineTransform& Transform, const FPCGUtilsDynMeshTransformFrames& Frames = FPCGUtilsDynMeshTransformFrames(), double Strength = 1.0)
	{
		FDynamicMesh3 Mesh = IterTwoQuads();
		PCGUtilsDynMeshInlineTransforms::Apply(Mesh, IterAllFaces(Mesh), Transform, Frames, Strength);
		return Mesh;
	};
	auto Near = [this](const TCHAR* What, const FVector3d& Actual, const FVector3d& Expected)
	{
		TestTrue(FString::Printf(TEXT("%s: expected %s, got %s"), What, *Expected.ToString(), *Actual.ToString()), Actual.Equals(Expected, 1.e-6));
	};
	FPCGUtilsDynMeshInlineTransform Scale2 = IterEnabled();
	Scale2.Scale = FVector(2.0);

	Scale2.Pivot = EPCGUtilsDynMeshTransformPivot::SelectionMedian;
	Near(TEXT("Median Point: about (15, 5, 0)"), Run(Scale2).GetVertex(0), FVector3d(-15, -5, 0));
	Scale2.Pivot = EPCGUtilsDynMeshTransformPivot::SelectionBounds;
	Near(TEXT("Selection Bounds centre: about (15, 5, 0)"), Run(Scale2).GetVertex(0), FVector3d(-15, -5, 0));
	Scale2.PivotAnchor = FVector::ZeroVector;
	Near(TEXT("Selection Bounds anchor 0: about the minimum corner"), Run(Scale2).GetVertex(6), FVector3d(60, 20, 0));
	Scale2.PivotAnchor = FVector(0.5);
	Scale2.Pivot = EPCGUtilsDynMeshTransformPivot::IndividualOrigins;
	{
		const FDynamicMesh3 Mesh = Run(Scale2);
		Near(TEXT("Individual Origins: quad A about its own centre (5, 5)"), Mesh.GetVertex(0), FVector3d(-5, -5, 0));
		Near(TEXT("Individual Origins: quad B about its own centre (25, 5)"), Mesh.GetVertex(4), FVector3d(15, -5, 0));
	}
	Scale2.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	Near(TEXT("Actor Local Origin"), Run(Scale2).GetVertex(6), FVector3d(60, 20, 0));
	Scale2.Pivot = EPCGUtilsDynMeshTransformPivot::BuilderOrigin;
	Near(TEXT("Builder Local Origin without a Builder frame: the mesh bounds centre"), Run(Scale2).GetVertex(0), FVector3d(-15, -5, 0));
	{
		FPCGUtilsDynMeshTransformFrames Builder;
		Builder.bHasBuilderFrame = true;
		Builder.BuilderFrame = FTransform(FVector(100, 0, 0));
		Near(TEXT("Builder Local Origin: the Builder frame's origin"), Run(Scale2, Builder).GetVertex(0), FVector3d(-100, 0, 0));
	}

	// Axis flags: only the axes that are on apply.
	FPCGUtilsDynMeshInlineTransform Masked = IterEnabled();
	Masked.Offset = FVector(10, 20, 30);
	Masked.OffsetAxes = static_cast<int32>(EPCGUtilsElementAxisFlags::Z);
	Near(TEXT("Offset on Z only"), Run(Masked).GetVertex(1), FVector3d(10, 0, 30));
	Masked.OffsetAxes = static_cast<int32>(EPCGUtilsElementAxisFlags::X | EPCGUtilsElementAxisFlags::Y);
	Near(TEXT("Offset on the XY plane"), Run(Masked).GetVertex(1), FVector3d(20, 20, 0));
	FPCGUtilsDynMeshInlineTransform MaskedScale = IterEnabled();
	MaskedScale.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	MaskedScale.Scale = FVector(2, 3, 4);
	MaskedScale.ScaleAxes = static_cast<int32>(EPCGUtilsElementAxisFlags::Y);
	Near(TEXT("Scale on Y only"), Run(MaskedScale).GetVertex(2), FVector3d(10, 30, 0));
	FPCGUtilsDynMeshInlineTransform MaskedTurn = IterEnabled();
	MaskedTurn.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	MaskedTurn.Rotation = FRotator(45, 90, 0);
	MaskedTurn.RotationAxes = static_cast<int32>(EPCGUtilsElementAxisFlags::Z);
	Near(TEXT("Rotation about Z only (yaw kept, pitch dropped)"), Run(MaskedTurn).GetVertex(1), FVector3d(0, 10, 0));

	// Strength: offset and angles times the strength, scale 1 + (scale - 1) x strength.
	FPCGUtilsDynMeshInlineTransform Strong = IterEnabled();
	Strong.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	Strong.Offset = FVector(0, 0, 10);
	Strong.Scale = FVector(3, 1, 1);
	Near(TEXT("Strength 0.5"), Run(Strong, NoFrames, 0.5).GetVertex(1), FVector3d(20, 0, 5));

	// World orientation: world X seen from an actor turned 90 degrees is the mesh's -Y.
	FPCGUtilsDynMeshInlineTransform World = IterEnabled();
	World.Offset = FVector(10, 0, 0);
	World.Orientation = EPCGUtilsDynMeshTransformOrientation::World;
	FPCGUtilsDynMeshTransformFrames Turned;
	Turned.ActorTransform = FTransform(FRotator(0, 90, 0), FVector(500, 0, 0));
	Near(TEXT("World orientation"), Run(World, Turned).GetVertex(0), FVector3d(0, -10, 0));
	World.Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
	World.Offset = FVector::ZeroVector;
	World.Scale = FVector(2.0);
	World.Pivot = EPCGUtilsDynMeshTransformPivot::WorldOrigin;
	Near(TEXT("World Origin pivot: the world origin in mesh coordinates (0, 500, 0)"), Run(World, Turned).GetVertex(0), FVector3d(0, -500, 0));

	// Normal orientation on a wall: Z along the face normal, X from Tangent Reference.
	{
		FDynamicMesh3 Wall;
		const int32 V0 = Wall.AppendVertex(FVector3d(0, 0, 0));
		const int32 V1 = Wall.AppendVertex(FVector3d(0, 10, 0));
		const int32 V2 = Wall.AppendVertex(FVector3d(0, 10, 10));
		const int32 V3 = Wall.AppendVertex(FVector3d(0, 0, 10));
		Wall.AppendTriangle(V0, V1, V2);
		Wall.AppendTriangle(V0, V2, V3);
		const FVector3d Normal = Wall.GetTriNormal(0);
		auto RunWall = [&](const FVector& Offset, EPCGUtilsDynMeshTangentReference Reference)
		{
			FDynamicMesh3 Copy = Wall;
			FPCGUtilsDynMeshInlineTransform Transform = IterEnabled();
			Transform.Offset = Offset;
			Transform.Orientation = EPCGUtilsDynMeshTransformOrientation::Normal;
			Transform.TangentReference = Reference;
			PCGUtilsDynMeshInlineTransforms::Apply(Copy, IterAllFaces(Copy), Transform, NoFrames);
			return Copy.GetVertex(V0);
		};
		Near(TEXT("Normal: Offset Z moves along the face normal"), RunWall(FVector(0, 0, 10), EPCGUtilsDynMeshTangentReference::Up), Normal * 10.0);
		Near(TEXT("Normal, Tangent Up: Offset X moves up"), RunWall(FVector(10, 0, 0), EPCGUtilsDynMeshTangentReference::Up), FVector3d(0, 0, 10));
		Near(TEXT("Normal, Tangent Forward on an X-facing wall falls back to +Y"), RunWall(FVector(10, 0, 0), EPCGUtilsDynMeshTangentReference::Forward), FVector3d(0, 10, 0));
	}

	// Disabled, or enabled and identity: nothing moves, nothing is counted.
	FDynamicMesh3 Mesh = IterTwoQuads();
	TestEqual(TEXT("Disabled moves nothing"), PCGUtilsDynMeshInlineTransforms::Apply(Mesh, IterAllFaces(Mesh), FPCGUtilsDynMeshInlineTransform(), NoFrames), 0);
	TestEqual(TEXT("Identity moves nothing"), PCGUtilsDynMeshInlineTransforms::Apply(Mesh, IterAllFaces(Mesh), IterEnabled(), NoFrames), 0);
	FPCGUtilsDynMeshInlineTransform OffAxis = IterEnabled();
	OffAxis.Offset = FVector(10, 0, 0);
	OffAxis.OffsetAxes = static_cast<int32>(EPCGUtilsElementAxisFlags::Z);
	TestTrue(TEXT("A value only on an axis that is off is identity"), OffAxis.IsIdentity());
	return true;
}

// ---- Variation Curve as an inline curve or an overridable Curve Float asset (2026-12-09) ----

namespace PCGUtilsDynMeshIterationCurveTests
{
	/** Extrude, 3 passes, Variation Curve, Per Iteration, Distance 5, Output Selection Data on. */
	UPCGDynMeshExtrudeSettings* CurveExtrude()
	{
		auto* Node = NewObject<UPCGDynMeshExtrudeSettings>();
		Node->Distance.Constant = 5.0;
		Node->Iterations = 3;
		Node->IterationAmount = EPCGUtilsDynMeshIterationAmount::PerIteration;
		Node->IterationVariation = EPCGUtilsDynMeshIterationVariation::Curve;
		Node->bOutputSelectionData = true;
		return Node;
	}

	UCurveFloat* CurveAssetWith(std::initializer_list<TPair<float, float>> Keys)
	{
		UCurveFloat* Asset = NewObject<UCurveFloat>(GetTransientPackage());
		for (const TPair<float, float>& Key : Keys) { Asset->FloatCurve.AddKey(Key.Key, Key.Value); }
		return Asset;
	}

	void SetKeys(FRichCurve& Curve, std::initializer_list<TPair<float, float>> Keys)
	{
		Curve.Reset();
		for (const TPair<float, float>& Key : Keys) { Curve.AddKey(Key.Key, Key.Value); }
	}

	/** What the node computed before the change: FRuntimeFloatCurve read at pass i of N, empty = 1. */
	TArray<double> LegacyWeights(const FRuntimeFloatCurve& Curve, int32 Count)
	{
		TArray<double> Weights;
		for (int32 PassIndex = 0; PassIndex < Count; ++PassIndex)
		{
			const double Time = Count > 1 ? double(PassIndex) / double(Count - 1) : 0.0;
			const FRichCurve* Rich = Curve.GetRichCurveConst();
			Weights.Add(Rich ? Rich->Eval(static_cast<float>(Time), 1.0f) : 1.0);
		}
		return Weights;
	}

	/** Runs the node with extra tagged inputs (override pins) beside the main input and the Selector. */
	FPCGDataCollection CurveRun(UPCGSettings* Settings, const UPCGData* Data, const UPCGData* Selector, TArray<FPCGTaggedData> Extra = {})
	{
		FPCGDataCollection Input;
		FPCGTaggedData& Main = Input.TaggedData.Emplace_GetRef();
		Main.Data = Data;
		Main.Pin = TEXT("In");
		FPCGTaggedData& SelectorData = Input.TaggedData.Emplace_GetRef();
		SelectorData.Data = Selector;
		SelectorData.Pin = TEXT("Selector");
		Input.TaggedData.Append(Extra);
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		// What the graph executor does before running a task: duplicate the settings when an override pin has data.
		Context->InitializeSettings();
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 10; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	/** The cap's height after the run (the box top is at 50), or -1 when nothing came out. */
	double CurveCapHeight(UPCGSettings* Settings, TArray<FPCGTaggedData> Extra = {})
	{
		const FPCGDataCollection Output = CurveRun(Settings, PCGUtilsDynMeshIterationsTests::IterBox(), NewObject<UPCGDynMeshNormalSelectionFactoryData>(), MoveTemp(Extra));
		const FDynamicMesh3* Mesh = PCGUtilsDynMeshIterationsTests::IterMeshPtr(PCGUtilsDynMeshIterationsTests::IterOut(Output));
		return Mesh ? PCGUtilsDynMeshIterationsTests::IterMeanZ(*Mesh, PCGUtilsDynMeshIterationsTests::IterResultTriangles(Output)) : -1.0;
	}

	template <typename T>
	FPCGTaggedData CurveOverride(FName Pin, FName Attribute, const T& Value)
	{
		UPCGParamData* Param = NewObject<UPCGParamData>();
		UPCGMetadata* Metadata = Param->MutableMetadata();
		FPCGMetadataAttribute<T>* Attr = Metadata->CreateAttribute<T>(Attribute, T(), false, false);
		Attr->SetValue(Metadata->AddEntry(), Value);
		FPCGTaggedData Tagged;
		Tagged.Data = Param;
		Tagged.Pin = Pin;
		return Tagged;
	}

	/** Tagged save of Holder, as a settings object saves its properties. */
	template <typename THolder>
	TArray<uint8> SaveCurveHolder(THolder& Holder)
	{
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		FStructuredArchiveFromArchive Adapter(Writer);
		THolder::StaticStruct()->SerializeItem(Adapter.GetSlot(), &Holder, nullptr);
		return Bytes;
	}

	template <typename THolder>
	void LoadCurveHolder(const TArray<uint8>& Bytes, THolder& Holder)
	{
		FObjectReader Reader(Bytes);
		FStructuredArchiveFromArchive Adapter(Reader);
		THolder::StaticStruct()->SerializeItem(Adapter.GetSlot(), &Holder, nullptr);
	}

	bool SameWeights(const TArray<double>& A, const TArray<double>& B)
	{
		if (A.Num() != B.Num()) { return false; }
		for (int32 Index = 0; Index < A.Num(); ++Index) { if (A[Index] != B[Index]) { return false; } }
		return true;
	}

	FString WeightsText(const TArray<double>& Weights)
	{
		return FString::JoinBy(Weights, TEXT(", "), [](double Weight) { return FString::SanitizeFloat(Weight); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationCurveLocalAndAssetTest, "PCGUtils.DynMesh.Iterations.CurveInput.LocalAndAsset", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationCurveLocalAndAssetTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationCurveTests;
	auto* Node = CurveExtrude();
	TestTrue(TEXT("Use Local Curve is on by default"), Node->IterationCurve.bUseLocalCurve);
	TestTrue(TEXT("The default curve is the flat line at 1"), SameWeights(Node->ComputePassWeights(), { 1.0, 1.0, 1.0 }));
	Node->IterationCurve.LocalCurve.GetRichCurve()->Reset();
	TestTrue(TEXT("A curve with no keys is the flat line at 1"), SameWeights(Node->ComputePassWeights(), { 1.0, 1.0, 1.0 }));

	// The inline curve gives exactly what the plain FRuntimeFloatCurve gave (a cubic middle key, so not just a line).
	FRuntimeFloatCurve Before;
	SetKeys(Before.EditorCurveData, { { 0.f, 1.f }, { 0.4f, 2.5f }, { 1.f, 3.f } });
	SetKeys(*Node->IterationCurve.LocalCurve.GetRichCurve(), { { 0.f, 1.f }, { 0.4f, 2.5f }, { 1.f, 3.f } });
	const TArray<double> Inline = Node->ComputePassWeights();
	TestTrue(FString::Printf(TEXT("Inline curve weights equal the legacy weights (%s)"), *WeightsText(Inline)), SameWeights(Inline, LegacyWeights(Before, 3)));

	// Asset mode reads the asset, not the inline keys, and a transient (never saved) asset is found in memory.
	UCurveFloat* Asset = CurveAssetWith({ { 0.f, 2.f }, { 1.f, 0.5f } });
	TestTrue(TEXT("The test asset is transient"), Asset->GetPackage() == GetTransientPackage());
	Node->IterationCurve.CurveAsset = Asset;
	TestTrue(TEXT("Curve Asset is ignored while Use Local Curve is on"), SameWeights(Node->ComputePassWeights(), Inline));
	Node->IterationCurve.bUseLocalCurve = false;
	FRuntimeFloatCurve AssetAsRuntime;
	AssetAsRuntime.ExternalCurve = Asset;
	const TArray<double> FromAsset = Node->ComputePassWeights();
	TestTrue(FString::Printf(TEXT("Asset mode weights are the asset's (%s)"), *WeightsText(FromAsset)), SameWeights(FromAsset, LegacyWeights(AssetAsRuntime, 3)));

	// The node's operation uses the asset: the same cap as the same keys drawn inline.
	auto* InlineTwin = CurveExtrude();
	SetKeys(*InlineTwin->IterationCurve.LocalCurve.GetRichCurve(), { { 0.f, 2.f }, { 1.f, 0.5f } });
	const double AssetCap = CurveCapHeight(Node);
	TestEqual(TEXT("Asset mode extrudes as the same curve drawn inline"), AssetCap, CurveCapHeight(InlineTwin), 1.e-3);
	TestEqual(TEXT("Asset mode: 5 x (2 + 1.25 + 0.5) above the top"), AssetCap, 50.0 + 5.0 * (2.0 + 1.25 + 0.5), 0.05);

	// Captured when the operation is made: editing the asset afterwards does not reach an operation already made.
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation = Node->CreateProcessOperation(nullptr);
	const auto* Topology = static_cast<const FPCGUtilsDynMeshTopologyOperation*>(Operation.Get());
	if (TestNotNull(TEXT("The node makes an operation"), Topology))
	{
		const TArray<double> Captured = Topology->IterationOptions.PassAmountScales;
		Asset->FloatCurve.Keys[0].Value = 10.f;
		TestTrue(TEXT("The operation holds the values read when it was made"), SameWeights(Topology->IterationOptions.PassAmountScales, Captured));
		TestFalse(TEXT("A new read sees the edit"), SameWeights(Node->ComputePassWeights(), Captured));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationCurveErrorsTest, "PCGUtils.DynMesh.Iterations.CurveInput.Errors", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationCurveErrorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationCurveTests;
	auto* Node = CurveExtrude();
	Node->IterationCurve.bUseLocalCurve = false;
	TArray<double> Weights;
	FText Error;

	TestFalse(TEXT("Asset mode with no asset fails"), Node->ComputePassWeights(Weights, Error));
	TestEqual(TEXT("No asset: exact message"), Error.ToString(),
		FString(TEXT("Iterations Curve: Use Local Curve is off and Curve Asset is not set. Expected a Curve Float asset (or turn Use Local Curve on).")));
	AddExpectedErrorPlain(TEXT("Iterations Curve: Use Local Curve is off and Curve Asset is not set."), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("No asset: the node outputs nothing (no fallback to Local Curve)"), CurveCapHeight(Node), -1.0);

	const FString Missing = TEXT("/Game/PCGUtilsTests/NoSuchCurve.NoSuchCurve");
	Node->IterationCurve.CurveAsset = TSoftObjectPtr<UCurveFloat>(FSoftObjectPath(Missing));
	TestFalse(TEXT("An unloadable reference fails"), Node->ComputePassWeights(Weights, Error));
	TestEqual(TEXT("Unloadable: exact message with the path"), Error.ToString(),
		FString::Printf(TEXT("Iterations Curve: Curve Asset '%s' was not found in memory and could not be loaded. Expected a Curve Float asset at that path."), *Missing));
	AddExpectedErrorPlain(FString::Printf(TEXT("Curve Asset '%s' was not found in memory and could not be loaded."), *Missing), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("Unloadable: the node outputs nothing"), CurveCapHeight(Node), -1.0);

	UCurveVector* NotFloat = NewObject<UCurveVector>(GetTransientPackage());
	Node->IterationCurve.CurveAsset = TSoftObjectPtr<UCurveFloat>(FSoftObjectPath(NotFloat));
	TestFalse(TEXT("A reference to something else fails"), Node->ComputePassWeights(Weights, Error));
	TestEqual(TEXT("Wrong type: exact message"), Error.ToString(),
		FString::Printf(TEXT("Iterations Curve: Curve Asset '%s' is a CurveVector. Expected a Curve Float."), *FSoftObjectPath(NotFloat).ToString()));

	Node->IterationCurve.bUseLocalCurve = true;
	TestTrue(TEXT("A bad Curve Asset is ignored in local mode"), Node->ComputePassWeights(Weights, Error));
	Node->IterationCurve.bUseLocalCurve = false;
	Node->IterationVariation = EPCGUtilsDynMeshIterationVariation::Constant;
	TestTrue(TEXT("A bad Curve Asset is not read unless Variation is Curve"), Node->ComputePassWeights(Weights, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationCurveOverrideTest, "PCGUtils.DynMesh.Iterations.CurveInput.Override", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationCurveOverrideTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationCurveTests;
	auto* Node = CurveExtrude();
	TSet<FName> Labels;
	for (const FPCGSettingsOverridableParam& Param : Node->OverridableParams()) { Labels.Add(Param.Label); }
	TestTrue(TEXT("Curve Asset's override pin carries the setting's name"), Labels.Contains(TEXT("IterationCurve")));
	TestFalse(TEXT("No bare CurveAsset pin"), Labels.Contains(TEXT("CurveAsset")));
	TestFalse(TEXT("Use Local Curve is not overridable"), Labels.Contains(TEXT("bUseLocalCurve")));
	TestFalse(TEXT("The inline curve is not overridable"), Labels.Contains(TEXT("LocalCurve")));

	// The node holds one asset; the pin feeds another, as a graph parameter would.
	Node->IterationCurve.bUseLocalCurve = false;
	Node->IterationCurve.CurveAsset = CurveAssetWith({ { 0.f, 1.f }, { 1.f, 1.f } });
	UCurveFloat* Fed = CurveAssetWith({ { 0.f, 2.f }, { 1.f, 0.5f } });
	const double Expected = 50.0 + 5.0 * (2.0 + 1.25 + 0.5);
	TestEqual(TEXT("Without the pin, the node's asset (flat 1): 3 x 5"), CurveCapHeight(Node), 65.0, 1.e-3);
	TestEqual(TEXT("A Soft Object Path on the pin overrides the asset"),
		CurveCapHeight(Node, { CurveOverride<FSoftObjectPath>(TEXT("IterationCurve"), TEXT("IterationCurve"), FSoftObjectPath(Fed)) }), Expected, 0.05);
	TestEqual(TEXT("A String path on the pin overrides the asset"),
		CurveCapHeight(Node, { CurveOverride<FString>(TEXT("IterationCurve"), TEXT("IterationCurve"), FSoftObjectPath(Fed).ToString()) }), Expected, 0.05);

	const FString Missing = TEXT("/Game/PCGUtilsTests/NoSuchCurve.NoSuchCurve");
	AddExpectedErrorPlain(FString::Printf(TEXT("Curve Asset '%s' was not found in memory and could not be loaded."), *Missing), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("An overridden path that finds nothing fails the node"),
		CurveCapHeight(Node, { CurveOverride<FString>(TEXT("IterationCurve"), TEXT("IterationCurve"), Missing) }), -1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsIterationCurveLegacyLoadTest, "PCGUtils.DynMesh.Iterations.CurveInput.LegacyLoad", PCGUtilsDynMeshIterationsTests::Flags)
bool FPCGUtilsIterationCurveLegacyLoadTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshIterationCurveTests;
	auto Check = [&](const TCHAR* Name, const FPCGUtilsCurveInputTestLegacyHolder& Legacy, bool bExpectLocal, const UCurveFloat* ExpectAsset)
	{
		FPCGUtilsCurveInputTestLegacyHolder Saved = Legacy;
		const TArray<uint8> Bytes = SaveCurveHolder(Saved);
		FPCGUtilsCurveInputTestCurrentHolder Loaded;
		// Start from the node's own default (the seeded flat line), as a loading node does.
		Loaded.Curve = NewObject<UPCGDynMeshExtrudeSettings>()->IterationCurve;
		LoadCurveHolder(Bytes, Loaded);
		TestEqual(FString::Printf(TEXT("%s: Use Local Curve"), Name), Loaded.Curve.bUseLocalCurve, bExpectLocal);
		TestTrue(FString::Printf(TEXT("%s: Curve Asset"), Name), Loaded.Curve.CurveAsset.Get() == ExpectAsset);
		for (const int32 Passes : { 1, 2, 3, 5 })
		{
			auto* Node = CurveExtrude();
			Node->Iterations = Passes;
			Node->IterationCurve = Loaded.Curve;
			const TArray<double> Now = Node->ComputePassWeights();
			const TArray<double> Then = LegacyWeights(Legacy.Curve, Passes);
			TestTrue(FString::Printf(TEXT("%s, %d passes: identical weights (now %s, before %s)"), Name, Passes, *WeightsText(Now), *WeightsText(Then)), SameWeights(Now, Then));
		}
	};

	FPCGUtilsCurveInputTestLegacyHolder Keys;
	SetKeys(Keys.Curve.EditorCurveData, { { 0.f, 1.f }, { 0.3f, 0.2f }, { 1.f, 3.f } });
	Check(TEXT("Inline keys"), Keys, true, nullptr);

	UCurveFloat* Asset = CurveAssetWith({ { 0.f, 2.f }, { 0.5f, 4.f }, { 1.f, 0.25f } });
	FPCGUtilsCurveInputTestLegacyHolder External;
	SetKeys(External.Curve.EditorCurveData, { { 0.f, 5.f } });
	External.Curve.ExternalCurve = Asset;
	Check(TEXT("External Curve set"), External, false, Asset);

	FPCGUtilsCurveInputTestLegacyHolder Untouched;
	Check(TEXT("Untouched default"), Untouched, true, nullptr);

	// The External Curve case keeps its drawn keys, so turning Use Local Curve on shows them.
	const FPCGUtilsFloatCurveInput Converted = FPCGUtilsFloatCurveInput::FromLegacyRuntimeCurve(External.Curve);
	TestEqual(TEXT("External Curve set: the drawn keys stay in Local Curve"), Converted.LocalCurve.EditorCurveData.GetNumKeys(), 1);
	TestTrue(TEXT("External Curve set: Local Curve has no External Curve of its own"), Converted.LocalCurve.ExternalCurve == nullptr);
	return true;
}

#endif
