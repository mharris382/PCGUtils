// Copyright Max Harris

// How DynMesh selectors invert, combine, convert between element domains and evaluate on Builders.
// Written for the 2026-12-05 selector bug hunt (designer's note "PCGUtils Selector and Builder Overhaul"):
// every report is reproduced here on real meshes with exact element ID sets.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "Misc/ScopeExit.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Selections/PCGDynMeshBoundsSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshConstantSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshDistanceSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshExpandContractSelection.h"
#include "Elements/Selections/PCGDynMeshExpandToConnectedSelection.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshInsideMeshSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshIssuesSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshPolygroupSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshSelectionBoundaryFactory.h"
#include "Compound/PCGDynMeshCompoundSelector.h"
#include "Elements/Selections/PCGEdgeDirection.h"
#include "Elements/Selections/PCGSelectDynamicMeshTriangles.h"
#include "Elements/Selections/PCGSelectInteriorFaces.h"
#include "Elements/Selections/PCGSelectSelfOcclusion.h"
#include "Elements/Selections/PCGSharpEdgeFilter.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Engine/World.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "GameFramework/Actor.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Tests/AutomationCommon.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshSelectorSemanticsTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags SemanticsFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const EGeometryElementType SemanticsDomains[] = { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face };

	const TCHAR* DomainName(EGeometryElementType Type)
	{
		return Type == EGeometryElementType::Vertex ? TEXT("Vertices") : Type == EGeometryElementType::Edge ? TEXT("Edges") : TEXT("Triangles");
	}

	const FDynamicMesh3& MeshOf(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	UPCGDynamicMeshData* MakeSemanticsBox()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 100, 100, 100, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGDynamicMeshData* MakeSemanticsCylinder()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 50, 100, 8, 0, true, EGeometryScriptPrimitiveOriginMode::Base);
		return Data;
	}

	TSet<int32> ToIDs(const FDynamicMesh3& Mesh, const FGeometrySelection& Selection, EGeometryElementType Type)
	{
		TSet<int32> Result;
		if (Selection.IsEmpty())
		{
			return Result;
		}
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> IDs;
		Script.ConvertToMeshIndexArray(Mesh, IDs, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		Result.Append(IDs);
		return Result;
	}

	TSet<int32> Universe(const FDynamicMesh3& Mesh, EGeometryElementType Type)
	{
		TSet<int32> Result;
		if (Type == EGeometryElementType::Vertex) { for (int32 ID : Mesh.VertexIndicesItr()) { Result.Add(ID); } }
		else if (Type == EGeometryElementType::Edge) { for (int32 ID : Mesh.EdgeIndicesItr()) { Result.Add(ID); } }
		else { for (int32 ID : Mesh.TriangleIndicesItr()) { Result.Add(ID); } }
		return Result;
	}

	FString Show(const TSet<int32>& Set)
	{
		TArray<int32> Sorted = Set.Array();
		Sorted.Sort();
		FString Text = FString::Printf(TEXT("%d {"), Sorted.Num());
		for (int32 Index = 0; Index < Sorted.Num(); ++Index)
		{
			if (Index) { Text += TEXT(","); }
			Text += FString::FromInt(Sorted[Index]);
		}
		return Text + TEXT("}");
	}

	bool SameSet(const TSet<int32>& A, const TSet<int32>& B) { return A.Num() == B.Num() && A.Includes(B); }

	bool EvaluateSet(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* Data,
		EGeometryElementType Type, TSet<int32>& Out, FPCGContext* Context = nullptr)
	{
		FPCGContext LocalContext;
		FPCGContext* UseContext = Context ? Context : &LocalContext;
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, MeshOf(Data), Domain);
		FGeometrySelection Selection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Factory, Evaluation, UseContext, Selection))
		{
			return false;
		}
		Out = ToIDs(MeshOf(Data), Selection, Type);
		return true;
	}

	TSet<int32> Eval(FAutomationTestBase& Test, const UPCGUtilsDynMeshSelectionFactoryData* Factory,
		const UPCGDynamicMeshData* Data, EGeometryElementType Type, const FString& What)
	{
		TSet<int32> Result;
		Test.TestTrue(FString::Printf(TEXT("%s evaluates in %s"), *What, DomainName(Type)), EvaluateSet(Factory, Data, Type, Result));
		return Result;
	}

	UPCGPointArrayData* MakeSemanticsPoints(const TArray<TPair<FTransform, FBox>>& Points)
	{
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Points.Num(), /*bInitializeValues=*/false);
		Data->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPointValueRanges Ranges(Data, false);
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			FPCGPoint Point{};
			Point.Transform = Points[Index].Key;
			Point.SetLocalBounds(Points[Index].Value);
			Ranges.SetFromPoint(Index, Point);
		}
		return Data;
	}

	UPCGDynMeshNormalSelectionFactoryData* Normal(const FVector& Direction, double Dot,
		EPCGUtilsDynMeshDistanceComparison Compare = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, bool bInvert = false, int32 Priority = 0)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = Compare;
		Factory->Comparison.bUnsignedComparison = false;
		Factory->Comparison.DotConstant = Dot;
		Factory->bInvertSelection = bInvert;
		Factory->Priority = Priority;
		return Factory;
	}

	UPCGDynMeshBoundsSelectionFactoryData* InBox(const FBox& Box, bool bInvert = false, int32 Priority = 0,
		EPCGDynMeshBoundsTestMode Mode = EPCGDynMeshBoundsTestMode::ElementCenterInside)
	{
		UPCGDynMeshBoundsSelectionFactoryData* Factory = NewObject<UPCGDynMeshBoundsSelectionFactoryData>();
		Factory->PointData.Add(MakeSemanticsPoints({ { FTransform::Identity, Box } }));
		Factory->bConvertPointsToLocalSpace = false;
		Factory->BoundsTestMode = Mode;
		Factory->bInvertSelection = bInvert;
		Factory->Priority = Priority;
		return Factory;
	}

	UPCGDynMeshFaceAngleSelectionFactoryData* Creases(bool bInvert = false, int32 Priority = 0)
	{
		UPCGDynMeshFaceAngleSelectionFactoryData* Factory = NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>();
		Factory->bInvertSelection = bInvert;
		Factory->Priority = Priority;
		return Factory;
	}

	UPCGDynMeshCompoundSelectorData* Group(EPCGUtilsCompoundSelectorMode Mode,
		TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Children, bool bInvert = false, int32 Priority = 0)
	{
		UPCGDynMeshCompoundSelectorData* Factory = NewObject<UPCGDynMeshCompoundSelectorData>();
		Factory->Mode = Mode;
		for (const UPCGUtilsDynMeshSelectionFactoryData* Child : Children)
		{
			Factory->ChildFactories.Add(Child);
		}
		Factory->bInvertSelection = bInvert;
		Factory->Priority = Priority;
		return Factory;
	}

	TSet<int32> Intersect(const TSet<int32>& A, const TSet<int32>& B) { return A.Intersect(B); }
	TSet<int32> Union(const TSet<int32>& A, const TSet<int32>& B) { return A.Union(B); }
	TSet<int32> Minus(const TSet<int32>& A, const TSet<int32>& B) { return A.Difference(B); }

	/** Runs one PCG element once with the given pins (settings appended), optionally against a component. */
	TArray<FPCGTaggedData> RunNode(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Pins, UPCGComponent* Component = nullptr)
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Pin : Pins)
		{
			FPCGTaggedData& Data = Input.TaggedData.Emplace_GetRef();
			Data.Pin = Pin.Key;
			Data.Data = Pin.Value;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, Component, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	template<typename T>
	const T* FirstOutput(const TArray<FPCGTaggedData>& Outputs)
	{
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (const T* Typed = Cast<const T>(Output.Data))
			{
				return Typed;
			}
		}
		return nullptr;
	}

	/** Geometric identity of an element, so selections on two separately built meshes can be compared. */
	FString PositionKey(const FVector3d& P)
	{
		return FString::Printf(TEXT("%lld,%lld,%lld"), FMath::RoundToInt64(P.X * 100.0), FMath::RoundToInt64(P.Y * 100.0), FMath::RoundToInt64(P.Z * 100.0));
	}

	FString ElementKey(const FDynamicMesh3& Mesh, int32 ID, EGeometryElementType Type)
	{
		TArray<FString> Corners;
		if (Type == EGeometryElementType::Vertex)
		{
			Corners.Add(PositionKey(Mesh.GetVertex(ID)));
		}
		else if (Type == EGeometryElementType::Edge)
		{
			const FIndex2i V = Mesh.GetEdgeV(ID);
			Corners = { PositionKey(Mesh.GetVertex(V.A)), PositionKey(Mesh.GetVertex(V.B)) };
		}
		else
		{
			const FIndex3i V = Mesh.GetTriangle(ID);
			Corners = { PositionKey(Mesh.GetVertex(V.A)), PositionKey(Mesh.GetVertex(V.B)), PositionKey(Mesh.GetVertex(V.C)) };
		}
		Corners.Sort();
		return FString::Join(Corners, TEXT("|"));
	}

	TSet<FString> Keys(const FDynamicMesh3& Mesh, const TSet<int32>& IDs, EGeometryElementType Type)
	{
		TSet<FString> Result;
		for (int32 ID : IDs) { Result.Add(ElementKey(Mesh, ID, Type)); }
		return Result;
	}

	/** Every vertex position of a mesh, sorted, so two meshes with different IDs can be compared by shape. */
	TArray<FString> ShapeOf(const FDynamicMesh3& Mesh)
	{
		TArray<FString> Result;
		for (int32 ID : Mesh.VertexIndicesItr()) { Result.Add(PositionKey(Mesh.GetVertex(ID))); }
		Result.Sort();
		return Result;
	}

	/** Captures the selection and mesh a process operation was handed, without changing anything. */
	struct FSelectionCapture
	{
		TArray<FDynamicMesh3> Meshes;
		TArray<FGeometrySelection> Selections;
		TArray<bool> HadSelection;
	};

	class FCaptureSelectionOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		explicit FCaptureSelectionOperation(TSharedRef<FSelectionCapture> InCapture) : Capture(InCapture) {}
		virtual bool SupportsParallelExecute() const override { return false; }
		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			Capture->Meshes.Add(MeshOf(Invocation.MeshData));
			Capture->HadSelection.Add(Invocation.SelectionData != nullptr);
			Capture->Selections.Add(Invocation.SelectionData ? Invocation.SelectionData->GetSelection() : FGeometrySelection());
			OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;
			return true;
		}
	private:
		TSharedRef<FSelectionCapture> Capture;
	};

	/** Replaces the active selection with a fixed set of triangles, as a topology process does with its result faces. */
	class FReplaceSelectionOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		explicit FReplaceSelectionOperation(TFunction<bool(const FDynamicMesh3&, int32)> InKeep) : Keep(MoveTemp(InKeep)) {}
		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			const FDynamicMesh3& Mesh = MeshOf(Invocation.MeshData);
			FGeometrySelection Selection;
			Selection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
			for (int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				if (Keep(Mesh, TriangleID)) { Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
			}
			UPCGDynamicMeshSelectionData* Result = NewObject<UPCGDynamicMeshSelectionData>();
			Result->Initialize(Invocation.MeshData, MoveTemp(Selection));
			OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Replace;
			OutOutcome.NewSelectionData = Result;
			return true;
		}
	private:
		TFunction<bool(const FDynamicMesh3&, int32)> Keep;
	};

	UPCGUtilsDynMeshProcessBuilderFactoryData* MakeSemanticsDecorator(const UPCGUtilsDynMeshBuilderFactoryData* Child,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector, TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation,
		EGeometryElementType RequiredDomain)
	{
		UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator = NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>();
		Decorator->ChildBuilder = Child;
		Decorator->Selector = Selector;
		Decorator->Operation = Operation;
		Decorator->Policy.bRequiresSpecificDomain = true;
		Decorator->Policy.RequiredDomain = RequiredDomain;
		Decorator->ProcessLabel = TEXT("SelectorSemanticsCapture");
		Decorator->AddDataDependency(Child);
		if (Selector) { Decorator->AddDataDependency(Selector); }
		return Decorator;
	}

	/** The designer's stairs (screenshot 2026-12-05 14:20:58): defaults apart from the step numbers. */
	UPCGLinearStairsBuilderSettings* MakeDesignerStairsSettings()
	{
		UPCGLinearStairsBuilderSettings* Settings = NewObject<UPCGLinearStairsBuilderSettings>();
		Settings->StepWidth = 100.0f;
		Settings->StepHeight = 11.845521f;
		Settings->StepDepth = 27.852299f;
		Settings->NumSteps = 4;
		Settings->bFloating = false;
		return Settings;
	}

	UPCGDynMeshNormalSelectionFactoryProviderSettings* MakeNormalNode(double Dot, EPCGUtilsDynMeshDistanceComparison Compare, bool bInvert)
	{
		UPCGDynMeshNormalSelectionFactoryProviderSettings* Settings = NewObject<UPCGDynMeshNormalSelectionFactoryProviderSettings>();
		Settings->ReferenceDirection = FVector(0, 0, 1);
		Settings->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Settings->Comparison.Comparison = Compare;
		Settings->Comparison.bUnsignedComparison = false;
		Settings->Comparison.DotConstant = Dot;
		Settings->bInvertSelection = bInvert;
		Settings->Representation = EPCGUtilsDynMeshSelectionRepresentation::Selector;
		return Settings;
	}

	UPCGPointArrayData* DesignerSeed()
	{
		return MakeSemanticsPoints({ { FTransform::Identity, FBox(FVector(-50.0), FVector(50.0)) } });
	}

	/** Bevel a Builder chain (Builder in, Builder out, then Realize) and a realized mesh with the same selector. */
	bool BevelBothWays(FAutomationTestBase& Test, const UPCGUtilsDynMeshBuilderFactoryData* Builder,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGPointArrayData* Seeds,
		const UPCGDynamicMeshData*& OutDeferred, const UPCGDynamicMeshData*& OutImmediate, const UPCGDynamicMeshData*& OutRealizedLeaf)
	{
		UPCGDynMeshRealizeBuildersSettings* Realize = NewObject<UPCGDynMeshRealizeBuildersSettings>();
		Realize->bConvertSeedsToLocalSpace = false;

		UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
		const UPCGUtilsDynMeshBuilderFactoryData* Decorator = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(
			RunNode(Bevel, { { TEXT("Mesh"), Builder }, { PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Selector } }));
		if (!Test.TestNotNull(TEXT("Bevel Edges given a Builder puts out a Builder"), Decorator)) { return false; }
		OutDeferred = FirstOutput<UPCGDynamicMeshData>(RunNode(Realize, { { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Decorator } }));
		OutRealizedLeaf = FirstOutput<UPCGDynamicMeshData>(RunNode(Realize, { { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Builder } }));
		if (!Test.TestNotNull(TEXT("Realized Builder chain"), OutDeferred) || !Test.TestNotNull(TEXT("Realized leaf"), OutRealizedLeaf)) { return false; }
		OutImmediate = FirstOutput<UPCGDynamicMeshData>(
			RunNode(Bevel, { { TEXT("Mesh"), OutRealizedLeaf }, { PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Selector } }));
		return Test.TestNotNull(TEXT("Bevel Edges on the realized mesh"), OutImmediate);
	}
}

// No file-scope using: in a unity build it would reach the other test files of this module (2026-12-09).

// ---------------------------------------------------------------------------------------------------------------------
// Report 1 and 4 (Invert has no effect; NOT never works): the PCG graph cache keys on the non-full data Crc.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorCacheIdentityTest, "PCGUtils.DynMesh.SelectorSemantics.CacheIdentity", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorCacheIdentityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	// PCG caches a node's output by the Crc of its inputs, and computes the Crcs of the data a node emits with
	// bFullDataCrc = false (IPCGElement::ShouldComputeFullOutputDataCrc defaults to false). Two different
	// selectors must therefore differ in that Crc, or the node they feed returns its old, cached result.
	auto Crc = [](const UPCGData* Data) { return Data->GetOrComputeCrc(/*bFullDataCrc=*/false).GetValue(); };

	const UPCGDynMeshNormalSelectionFactoryData* Plain = Normal(FVector::UpVector, -0.347201, EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller);
	const UPCGDynMeshNormalSelectionFactoryData* Inverted = Normal(FVector::UpVector, -0.347201, EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller, true);
	TestNotEqual(TEXT("A By Normal selector with Invert Selection on has another cache Crc than the same selector with it off"), Crc(Inverted), Crc(Plain));
	TestNotEqual(TEXT("A By Normal selector with another threshold has another cache Crc"), Crc(Normal(FVector::UpVector, 0.779199)), Crc(Plain));

	const UPCGDynMeshNormalSelectionFactoryData* Child = Normal(FVector::UpVector, 0.9);
	TestNotEqual(TEXT("NOT of a selector has another cache Crc than AND of the same selector"),
		Crc(Group(EPCGUtilsCompoundSelectorMode::Not, { Child })), Crc(Group(EPCGUtilsCompoundSelectorMode::And, { Child })));

	// The same happens to every factory family, Builders included: a changed step height reached nothing downstream.
	UPCGLinearStairsBuilderSettings* StairsA = MakeDesignerStairsSettings();
	UPCGLinearStairsBuilderSettings* StairsB = MakeDesignerStairsSettings();
	StairsB->StepHeight = 20.0f;
	const UPCGData* BuilderA = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(RunNode(StairsA, {}));
	const UPCGData* BuilderB = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(RunNode(StairsB, {}));
	if (TestNotNull(TEXT("Linear Stairs Builder A"), BuilderA) && TestNotNull(TEXT("Linear Stairs Builder B"), BuilderB))
	{
		TestNotEqual(TEXT("Two Linear Stairs Builders with different Step Height have different cache Crcs"), Crc(BuilderB), Crc(BuilderA));
	}

	// What a downstream node actually keys on: the Crcs of its input collection.
	FPCGDataCollection WithPlain, WithInverted;
	WithPlain.TaggedData.Emplace_GetRef().Data = Plain;
	WithInverted.TaggedData.Emplace_GetRef().Data = Inverted;
	WithPlain.ComputeCrcs(false);
	WithInverted.ComputeCrcs(false);
	TestNotEqual(TEXT("A Selector pin fed the inverted selector has another input Crc"), WithInverted.DataCrcs[0].GetValue(), WithPlain.DataCrcs[0].GetValue());

	TestEqual(TEXT("The same selector object keeps its cache Crc"), Crc(Plain), Crc(Plain));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Invert: the complement is taken in the consumer's domain, for every selector family.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorInvertTest, "PCGUtils.DynMesh.SelectorSemantics.InvertIsComplementInConsumerDomain", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorInvertTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	const UPCGDynamicMeshData* Box = MakeSemanticsBox();
	const FDynamicMesh3& Mesh = MeshOf(Box);

	struct FCase { FString Name; TFunction<UPCGUtilsDynMeshSelectionFactoryData*(bool)> Make; };
	const TArray<FCase> Cases = {
		{ TEXT("By Normal (face native)"), [](bool b) { return Normal(FVector::UpVector, 0.9, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, b); } },
		{ TEXT("In Bounds (any domain)"), [](bool b) { return InBox(FBox(FVector(0, -60, -60), FVector(60, 60, 60)), b); } },
		{ TEXT("By Face Angle (edge native)"), [](bool b) { return Creases(b); } },
		{ TEXT("AND group"), [](bool b) { return Group(EPCGUtilsCompoundSelectorMode::And, { Normal(FVector::UpVector, 0.9), InBox(FBox(FVector(0, -60, -60), FVector(60, 60, 60))) }, b); } },
		{ TEXT("NOT group"), [](bool b) { return Group(EPCGUtilsCompoundSelectorMode::Not, { Normal(FVector::UpVector, 0.9) }, b); } },
	};
	for (const FCase& Case : Cases)
	{
		for (EGeometryElementType Type : SemanticsDomains)
		{
			const TSet<int32> Plain = Eval(*this, Case.Make(false), Box, Type, Case.Name);
			const TSet<int32> Inverted = Eval(*this, Case.Make(true), Box, Type, Case.Name + TEXT(" inverted"));
			const TSet<int32> Expected = Minus(Universe(Mesh, Type), Plain);
			TestTrue(FString::Printf(TEXT("%s inverted in %s is the complement in %s: got %s, expected %s"), *Case.Name, DomainName(Type), DomainName(Type),
				*Show(Inverted), *Show(Expected)), SameSet(Inverted, Expected));
		}
	}

	// The documented consequence for a face selector read as edges: Invert complements the converted edge set, it does
	// not convert the complemented faces. Top face of the box: 5 edges plain (4 rim + diagonal), 13 inverted.
	const TSet<int32> TopEdges = Eval(*this, Normal(FVector::UpVector, 0.9), Box, EGeometryElementType::Edge, TEXT("Top face as edges"));
	TestEqual(TEXT("Top face as edges: rim and diagonal"), TopEdges.Num(), 5);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// AND / OR / NOT truth tables, De Morgan, priorities, operands of different native domains, both representations.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorLogicTest, "PCGUtils.DynMesh.SelectorSemantics.LogicTruthTables", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorLogicTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	using EMode = EPCGUtilsCompoundSelectorMode;
	for (const UPCGDynamicMeshData* Data : { MakeSemanticsBox(), MakeSemanticsCylinder() })
	{
		const FDynamicMesh3& Mesh = MeshOf(Data);
		const FString MeshName = Mesh.TriangleCount() == 12 ? TEXT("box") : TEXT("cylinder");
		// Three operands, one per native domain: faces (By Normal), any domain (In Bounds), edges (By Face Angle).
		auto A = [](bool bInvert = false, int32 Priority = 0) { return Normal(FVector::UpVector, 0.5, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, bInvert, Priority); };
		auto B = [](bool bInvert = false, int32 Priority = 0) { return InBox(FBox(FVector(0, -200, -200), FVector(200, 200, 200)), bInvert, Priority); };
		auto C = [](bool bInvert = false, int32 Priority = 0) { return Creases(bInvert, Priority); };

		for (EGeometryElementType Type : SemanticsDomains)
		{
			const FString Where = FString::Printf(TEXT("%s, %s"), *MeshName, DomainName(Type));
			const TSet<int32> U = Universe(Mesh, Type);
			const TSet<int32> a = Eval(*this, A(), Data, Type, TEXT("A")), b = Eval(*this, B(), Data, Type, TEXT("B")), c = Eval(*this, C(), Data, Type, TEXT("C"));
			TestTrue(FString::Printf(TEXT("%s: operands are non-trivial (A %d, B %d, C %d of %d)"), *Where, a.Num(), b.Num(), c.Num(), U.Num()),
				a.Num() > 0 && b.Num() > 0 && a.Num() < U.Num() && b.Num() < U.Num());

			auto Check = [&](const FString& Name, const UPCGUtilsDynMeshSelectionFactoryData* Factory, const TSet<int32>& Expected)
			{
				const TSet<int32> Got = Eval(*this, Factory, Data, Type, Name);
				TestTrue(FString::Printf(TEXT("%s: %s got %s, expected %s"), *Where, *Name, *Show(Got), *Show(Expected)), SameSet(Got, Expected));
			};

			Check(TEXT("AND(A,B)"), Group(EMode::And, { A(), B() }), Intersect(a, b));
			Check(TEXT("OR(A,B)"), Group(EMode::Or, { A(), B() }), Union(a, b));
			Check(TEXT("NOT(A)"), Group(EMode::Not, { A() }), Minus(U, a));
			Check(TEXT("AND(A,B,C)"), Group(EMode::And, { A(), B(), C() }), Intersect(Intersect(a, b), c));
			Check(TEXT("OR(A,B,C)"), Group(EMode::Or, { A(), B(), C() }), Union(Union(a, b), c));
			Check(TEXT("AND(A,C) face and edge native"), Group(EMode::And, { A(), C() }), Intersect(a, c));
			Check(TEXT("AND(!A,B)"), Group(EMode::And, { A(true), B() }), Intersect(Minus(U, a), b));
			Check(TEXT("AND(A,!B)"), Group(EMode::And, { A(), B(true) }), Intersect(a, Minus(U, b)));
			Check(TEXT("OR(!A,!B)"), Group(EMode::Or, { A(true), B(true) }), Union(Minus(U, a), Minus(U, b)));
			Check(TEXT("NOT(!A)"), Group(EMode::Not, { A(true) }), a);
			Check(TEXT("NOT(NOT(A))"), Group(EMode::Not, { Group(EMode::Not, { A() }) }), a);
			Check(TEXT("NOT(AND(A,B))"), Group(EMode::Not, { Group(EMode::And, { A(), B() }) }), Minus(U, Intersect(a, b)));
			Check(TEXT("De Morgan: NOT(AND(A,B)) == OR(!A,!B)"), Group(EMode::Not, { Group(EMode::And, { A(), B() }) }), Union(Minus(U, a), Minus(U, b)));
			Check(TEXT("De Morgan: NOT(OR(A,B)) == AND(!A,!B)"), Group(EMode::Not, { Group(EMode::Or, { A(), B() }) }), Intersect(Minus(U, a), Minus(U, b)));
			Check(TEXT("AND(A,B) with Invert on the group"), Group(EMode::And, { A(), B() }, true), Minus(U, Intersect(a, b)));
			Check(TEXT("AND(A, OR(B,C))"), Group(EMode::And, { A(), Group(EMode::Or, { B(), C() }) }), Intersect(a, Union(b, c)));
			Check(TEXT("AND(A,B) with priorities 5/-5"), Group(EMode::And, { A(false, 5), B(false, -5) }), Intersect(a, b));
			Check(TEXT("AND(A,B) with priorities -5/5"), Group(EMode::And, { A(false, -5), B(false, 5) }), Intersect(a, b));
			Check(TEXT("OR(!A,B) with priorities"), Group(EMode::Or, { A(true, 3), B(false, 1) }), Union(Minus(U, a), b));
		}

		// Materialized representation of the same nodes agrees with the deferred one.
		for (EGeometryElementType Type : SemanticsDomains)
		{
			UPCGDynMeshCompoundSelectorSettings* AndNode = NewObject<UPCGDynMeshCompoundSelectorSettings>();
			AndNode->Mode = EMode::And;
			AndNode->Representation = EPCGUtilsDynMeshSelectionRepresentation::Selection;
			AndNode->SelectionElementType = Type == EGeometryElementType::Vertex ? EPCGUtilsDynMeshSelectionElementType::Vertex
				: Type == EGeometryElementType::Edge ? EPCGUtilsDynMeshSelectionElementType::Edge : EPCGUtilsDynMeshSelectionElementType::Triangle;
			const UPCGDynamicMeshSelectionData* Selection = FirstOutput<UPCGDynamicMeshSelectionData>(RunNode(AndNode,
				{ { TEXT("Candidates"), Data }, { TEXT("Selectors"), A() }, { TEXT("Selectors"), B(true) } }));
			if (TestNotNull(TEXT("AND node materializes a Selection"), Selection))
			{
				const TSet<int32> Got = ToIDs(Mesh, Selection->GetSelection(), Type);
				const TSet<int32> Expected = Eval(*this, Group(EMode::And, { A(), B(true) }), Data, Type, TEXT("AND(A,!B)"));
				TestTrue(FString::Printf(TEXT("%s, %s: materialized AND(A,!B) %s equals deferred %s"), *MeshName, DomainName(Type), *Show(Got), *Show(Expected)), SameSet(Got, Expected));
			}

			UPCGDynMeshCompoundSelectorSettings* NotNode = NewObject<UPCGDynMeshCompoundSelectorSettings>();
			NotNode->Mode = EMode::Not;
			const UPCGUtilsDynMeshSelectionFactoryData* NotSelector = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(NotNode, { { TEXT("Selectors"), A() } }));
			if (TestNotNull(TEXT("NOT node emits a Selector"), NotSelector))
			{
				const TSet<int32> Got = Eval(*this, NotSelector, Data, Type, TEXT("NOT node"));
				const TSet<int32> Expected = Minus(Universe(Mesh, Type), Eval(*this, A(), Data, Type, TEXT("A")));
				TestTrue(FString::Printf(TEXT("%s, %s: NOT node selects the complement: %s, expected %s"), *MeshName, DomainName(Type), *Show(Got), *Show(Expected)), SameSet(Got, Expected));
			}
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The designer's graph: Builder | Linear Stairs -> DynMesh | Bevel Edges with AND(By Normal, By Normal).
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorDesignerStairsTest, "PCGUtils.DynMesh.SelectorSemantics.DesignerStairs", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorDesignerStairsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	using EMode = EPCGUtilsCompoundSelectorMode;
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(RunNode(MakeDesignerStairsSettings(), {}));
	if (!TestNotNull(TEXT("Linear Stairs Builder"), Builder)) { return false; }
	const UPCGPointArrayData* Seeds = DesignerSeed();

	// Screenshot 14:13:39: A = Greater or Equal 0.779199, B = Less or Equal -0.347201, both against (0,0,1).
	auto NodeSelector = [](UPCGSettings* Settings) { return FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(Settings, {})); };
	const UPCGUtilsDynMeshSelectionFactoryData* A = NodeSelector(MakeNormalNode(0.779199, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, false));
	const UPCGUtilsDynMeshSelectionFactoryData* B = NodeSelector(MakeNormalNode(-0.347201, EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller, false));
	const UPCGUtilsDynMeshSelectionFactoryData* BInverted = NodeSelector(MakeNormalNode(-0.347201, EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller, true));
	if (!TestNotNull(TEXT("Selector A"), A) || !TestNotNull(TEXT("Selector B"), B) || !TestNotNull(TEXT("Selector !B"), BInverted)) { return false; }
	UPCGDynMeshCompoundSelectorSettings* AndNode = NewObject<UPCGDynMeshCompoundSelectorSettings>();
	AndNode->Mode = EMode::And;
	const UPCGUtilsDynMeshSelectionFactoryData* AAndB = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(AndNode, { { TEXT("Selectors"), A }, { TEXT("Selectors"), B } }));
	const UPCGUtilsDynMeshSelectionFactoryData* AAndNotB = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(AndNode, { { TEXT("Selectors"), A }, { TEXT("Selectors"), BInverted } }));
	if (!TestNotNull(TEXT("AND(A,B)"), AAndB) || !TestNotNull(TEXT("AND(A,!B)"), AAndNotB)) { return false; }

	const UPCGDynamicMeshData* Leaf = FirstOutput<UPCGDynamicMeshData>(RunNode(NewObject<UPCGDynMeshRealizeBuildersSettings>(),
		{ { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Builder } }));
	if (!TestNotNull(TEXT("Realized stairs"), Leaf)) { return false; }
	const FDynamicMesh3& Stairs = MeshOf(Leaf);
	AddInfo(FString::Printf(TEXT("Stairs: %d vertices, %d edges, %d triangles"), Stairs.VertexCount(), Stairs.EdgeCount(), Stairs.TriangleCount()));

	// What Bevel Edges receives: each selector converted to edges, then combined per edge.
	const EGeometryElementType Edge = EGeometryElementType::Edge;
	const TSet<int32> a = Eval(*this, A, Leaf, Edge, TEXT("A")), b = Eval(*this, B, Leaf, Edge, TEXT("B")), nb = Eval(*this, BInverted, Leaf, Edge, TEXT("!B"));
	const TSet<int32> ab = Eval(*this, AAndB, Leaf, Edge, TEXT("AND(A,B)")), anb = Eval(*this, AAndNotB, Leaf, Edge, TEXT("AND(A,!B)"));
	AddInfo(FString::Printf(TEXT("Edges: A %s; B %s; !B %s; AND(A,B) %s; AND(A,!B) %s"), *Show(a), *Show(b), *Show(nb), *Show(ab), *Show(anb)));
	TestTrue(TEXT("!B is the complement of B in edges"), SameSet(nb, Minus(Universe(Stairs, Edge), b)));
	TestTrue(TEXT("AND(A,B) is the intersection of the two edge sets"), SameSet(ab, Intersect(a, b)));
	TestTrue(TEXT("AND(A,!B) is A minus B's edges"), SameSet(anb, Minus(a, b)));
	TestFalse(TEXT("Inverting B changes what the AND selects"), SameSet(ab, anb));

	// Builder chain and realized mesh give the same bevel, with and without Invert.
	for (const UPCGUtilsDynMeshSelectionFactoryData* Selector : { AAndB, AAndNotB, A, B })
	{
		const UPCGDynamicMeshData* Deferred = nullptr; const UPCGDynamicMeshData* Immediate = nullptr; const UPCGDynamicMeshData* Realized = nullptr;
		if (!BevelBothWays(*this, Builder, Selector, Seeds, Deferred, Immediate, Realized)) { continue; }
		TestEqual(TEXT("Builder chain and realized mesh bevel to the same triangle count"), MeshOf(Deferred).TriangleCount(), MeshOf(Immediate).TriangleCount());
		TestTrue(TEXT("Builder chain and realized mesh bevel to the same vertex positions"), ShapeOf(MeshOf(Deferred)) == ShapeOf(MeshOf(Immediate)));
	}
	const UPCGDynamicMeshData* D1 = nullptr; const UPCGDynamicMeshData* I1 = nullptr; const UPCGDynamicMeshData* R1 = nullptr;
	const UPCGDynamicMeshData* D2 = nullptr; const UPCGDynamicMeshData* I2 = nullptr; const UPCGDynamicMeshData* R2 = nullptr;
	if (BevelBothWays(*this, Builder, AAndB, Seeds, D1, I1, R1) && BevelBothWays(*this, Builder, AAndNotB, Seeds, D2, I2, R2))
	{
		TestFalse(TEXT("The bevel with B inverted differs from the bevel with B plain (evaluated without the graph cache)"),
			ShapeOf(MeshOf(D1)) == ShapeOf(MeshOf(D2)));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The "selectors misbehave on Builders" sweep: one selector, evaluated inside a Builder chain and on the realized mesh,
// with a moved and turned target actor, a moved and turned seed, a reoriented Builder and non-uniform scale to fit.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorBuilderSweepTest, "PCGUtils.DynMesh.SelectorSemantics.BuilderVersusRealized", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorBuilderSweepTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Editor)) { return false; }
	ON_SCOPE_EXIT { World.DestroyTestWorld(true); };
	AActor* Owner = World.GetTestWorld()->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Owner);
	Owner->SetRootComponent(Root);
	Root->RegisterComponent();
	const FTransform ActorTransform(FRotator(8, 35, -4), FVector(300, -120, 40), FVector(1.5, 0.8, 1.2));
	Owner->SetActorTransform(ActorTransform);
	UPCGComponent* Component = NewObject<UPCGComponent>(Owner);

	UPCGLinearStairsBuilderSettings* StairsNode = MakeDesignerStairsSettings();
	StairsNode->Fitting.Orientation.AxisOrder = EPCGUtilsAxisOrder::YXZ;
	StairsNode->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	StairsNode->Fitting.ScaleToFit.ScaleToFitX = EPCGUtilsScaleToFit::Fill;
	StairsNode->Fitting.ScaleToFit.ScaleToFitY = EPCGUtilsScaleToFit::Fill;
	StairsNode->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(RunNode(StairsNode, {}, Component));
	if (!TestNotNull(TEXT("Reoriented Linear Stairs Builder"), Builder)) { return false; }

	const FTransform SeedWorld(FRotator(0, 30, 0), FVector(520, 90, 10));
	const UPCGPointArrayData* Seeds = MakeSemanticsPoints({ { SeedWorld, FBox(FVector(-60, -30, -20), FVector(60, 30, 40)) } });
	UPCGDynMeshRealizeBuildersSettings* Realize = NewObject<UPCGDynMeshRealizeBuildersSettings>();
	const UPCGDynamicMeshData* Realized = FirstOutput<UPCGDynamicMeshData>(RunNode(Realize, { { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Builder } }, Component));
	if (!TestNotNull(TEXT("Realized reoriented stairs"), Realized)) { return false; }

	// World-space inputs some selectors read.
	const FVector Centre = ActorTransform.TransformPosition(FVector(MeshOf(Realized).GetBounds().Center()));
	const UPCGPointArrayData* WorldBox = MakeSemanticsPoints({ { FTransform(Centre), FBox(FVector(-25, -200, -200), FVector(200, 200, 200)) } });
	UPCGDynamicMeshData* Volume = NewObject<UPCGDynamicMeshData>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Volume->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
		FTransform(FVector(MeshOf(Realized).GetBounds().Center())), 60, 300, 300, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);

	struct FCase { FString Name; const UPCGUtilsDynMeshSelectionFactoryData* Selector; };
	TArray<FCase> Cases;
	Cases.Add({ TEXT("By Normal up"), Normal(FVector::UpVector, 0.9) });
	Cases.Add({ TEXT("By Normal sideways"), Normal(FVector(1, 1, 0).GetSafeNormal(), 0.5) });
	{
		UPCGDynMeshBoundsSelectionFactoryData* Bounds = NewObject<UPCGDynMeshBoundsSelectionFactoryData>();
		Bounds->PointData.Add(WorldBox);
		Cases.Add({ TEXT("In Bounds (world points)"), Bounds });
	}
	{
		UPCGDynMeshDistanceSelectionFactoryData* Distance = NewObject<UPCGDynMeshDistanceSelectionFactoryData>();
		Distance->TargetPointData.Add(WorldBox);
		Distance->DistanceThreshold = 60.0;
		Cases.Add({ TEXT("By Distance (world points)"), Distance });
	}
	{
		UPCGDynMeshInsideMeshSelectionFactoryData* Inside = NewObject<UPCGDynMeshInsideMeshSelectionFactoryData>();
		Inside->VolumeMeshes.Add(Volume);
		Cases.Add({ TEXT("Inside Mesh (actor-local volume)"), Inside });
	}
	{
		UPCGEdgeDirectionFactoryData* Direction = NewObject<UPCGEdgeDirectionFactoryData>();
		Direction->Space = EPCGDynMeshDirectionSpace::World;
		Cases.Add({ TEXT("Edge Direction (world Z, perpendicular)"), Direction });
	}
	{
		UPCGSelectSelfOcclusionFactoryData* Occlusion = NewObject<UPCGSelectSelfOcclusionFactoryData>();
		Occlusion->ElementType = EPCGDynMeshSelfOcclusionElementType::Triangle;
		Cases.Add({ TEXT("Self Occlusion (world up)"), Occlusion });
	}
	Cases.Add({ TEXT("By Face Angle"), Creases() });
	Cases.Add({ TEXT("Sharp Edge"), NewObject<UPCGSharpEdgeSelectionFactoryData>() });
	Cases.Add({ TEXT("Interior Faces"), NewObject<UPCGSelectInteriorFacesFactoryData>() });
	Cases.Add({ TEXT("Triangles by edge length"), NewObject<UPCGSelectDynamicMeshTrianglesFactoryData>() });
	Cases.Add({ TEXT("By Polygroup 0"), NewObject<UPCGDynMeshPolygroupSelectionFactoryData>() });
	Cases.Add({ TEXT("Mesh Issues"), NewObject<UPCGDynMeshIssuesSelectionFactoryData>() });
	{
		UPCGDynMeshExpandContractSelectionFactoryData* Expand = NewObject<UPCGDynMeshExpandContractSelectionFactoryData>();
		Expand->SeedFactory = Normal(FVector::UpVector, 0.9);
		Cases.Add({ TEXT("Expand (seed By Normal up)"), Expand });
	}
	{
		UPCGDynMeshSelectionBoundaryFactoryData* Boundary = NewObject<UPCGDynMeshSelectionBoundaryFactoryData>();
		Boundary->RegionFactory = Normal(FVector::UpVector, 0.9);
		Cases.Add({ TEXT("Selection Boundary (region By Normal up)"), Boundary });
	}
	Cases.Add({ TEXT("AND(By Normal up, In Bounds)"), Group(EPCGUtilsCompoundSelectorMode::And, { Cases[0].Selector, Cases[2].Selector }) });
	Cases.Add({ TEXT("NOT(By Normal up)"), Group(EPCGUtilsCompoundSelectorMode::Not, { Cases[0].Selector }) });
	{
		UPCGDynMeshNormalSelectionFactoryData* EdgeNormal = Normal(FVector(-1, 0, 1).GetSafeNormal(), 0.9);
		EdgeNormal->SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Edges;
		UPCGDynMeshFaceAngleSelectionFactoryData* Ridges = Creases();
		Ridges->Fold = EPCGUtilsDynMeshEdgeFold::Convex;
		Cases.Add({ TEXT("Stairs nosing recipe (By Normal, Selection Domain Edges, AND By Face Angle Convex)"),
			Group(EPCGUtilsCompoundSelectorMode::And, { EdgeNormal, Ridges }) });
		UPCGDynMeshNormalSelectionFactoryData* VertexNormal = Normal(FVector::UpVector, 0.5);
		VertexNormal->SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Vertices;
		Cases.Add({ TEXT("By Normal, Selection Domain Vertices"), VertexNormal });
	}

	FPCGContext RealizedContext;
	RealizedContext.ExecutionSource = Component;
	TArray<FString> Differing;
	for (const FCase& Case : Cases)
	{
		if (UPCGUtilsDynMeshSelectionFactoryData* Mutable = const_cast<UPCGUtilsDynMeshSelectionFactoryData*>(Case.Selector))
		{
			Mutable->Prepare(&RealizedContext);
		}
		for (EGeometryElementType Type : SemanticsDomains)
		{
			const FString Where = FString::Printf(TEXT("%s in %s"), *Case.Name, DomainName(Type));
			FPCGUtilsDynMeshProcessSelectionPolicy Policy;
			Policy.bRequiresSpecificDomain = true;
			Policy.RequiredDomain = Type;
			const FPCGUtilsDynMeshResolvedInput Resolved = FPCGUtilsDynMeshProcessFunctions::ResolveInput(Realized, Case.Selector, Policy, &RealizedContext);
			if (!TestTrue(Where + TEXT(": resolves on the realized mesh"), Resolved.IsValid() && Resolved.SelectionData != nullptr)) { continue; }
			const TSet<FString> RealizedKeys = Keys(MeshOf(Realized), ToIDs(MeshOf(Realized), Resolved.SelectionData->GetSelection(), Type), Type);

			TSharedRef<FSelectionCapture> Capture = MakeShared<FSelectionCapture>();
			const UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator = MakeSemanticsDecorator(Builder, Case.Selector, MakeShared<FCaptureSelectionOperation>(Capture), Type);
			RunNode(Realize, { { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Decorator } }, Component);
			if (!TestEqual(Where + TEXT(": the Builder chain ran the operation once"), Capture->Meshes.Num(), 1) || !Capture->HadSelection[0]) { continue; }
			const TSet<FString> ChainKeys = Keys(Capture->Meshes[0], ToIDs(Capture->Meshes[0], Capture->Selections[0], Type), Type);
			const bool bSame = ChainKeys.Num() == RealizedKeys.Num() && ChainKeys.Includes(RealizedKeys);
			if (!bSame) { Differing.Add(FString::Printf(TEXT("%s (chain %d, realized %d)"), *Where, ChainKeys.Num(), RealizedKeys.Num())); }
			TestTrue(FString::Printf(TEXT("%s: the Builder chain selects the same %d elements as the realized mesh (chain %d)"), *Where, RealizedKeys.Num(), ChainKeys.Num()), bSame);
		}
	}
	AddInfo(FString::Printf(TEXT("Selectors that differ between Builder and realized: %s"), Differing.IsEmpty() ? TEXT("none") : *FString::Join(Differing, TEXT("; "))));
	return true;
}

// What the next process of a Builder chain receives from the previous one: exactly what it would receive from that node
// on a realised mesh. Fixed 2026-12-05 (designer's "Builder selection still broken"): the chain used to hand on the
// result faces whatever Output Selection Data said, so the next Selector intersected them. That old behaviour survives
// only on nodes saved before then (Pass Selection On In Builders).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorBuilderHandoffTest, "PCGUtils.DynMesh.SelectorSemantics.BuilderChainHandsOnWhatARealisedNodeEmits", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorBuilderHandoffTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	UPCGCreatePrimitiveBoxSettings* BoxPrimitive = NewObject<UPCGCreatePrimitiveBoxSettings>();
	BoxPrimitive->DimensionX = BoxPrimitive->DimensionY = BoxPrimitive->DimensionZ = 100.0f;
	UPCGPrimitiveBuilderFactoryData* Leaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
	Leaf->Primitive = BoxPrimitive;
	Leaf->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;

	// First process: result faces are the +X side (two triangles). Second: Selector "up-facing" plus a capture.
	auto PlusX = [](const FDynamicMesh3& Mesh, int32 T) { return Mesh.GetTriNormal(T).X > 0.9; };
	struct FCase { EPCGUtilsDynMeshBuilderSelectionHandoff Handoff; int32 Expected; const TCHAR* Why; };
	const FCase Cases[] = {
		{ EPCGUtilsDynMeshBuilderSelectionHandoff::None, 2, TEXT("Output Selection Data off: the next node starts from the whole mesh, so up-facing finds the 2 top triangles") },
		{ EPCGUtilsDynMeshBuilderSelectionHandoff::OutputSelectionData, 0, TEXT("Output Selection Data on: the +X result is handed on and up-facing intersects it, as on a realised mesh") },
		{ EPCGUtilsDynMeshBuilderSelectionHandoff::Legacy, 0, TEXT("Legacy node: the +X result is handed on regardless") },
	};
	for (const FCase& Case : Cases)
	{
		UPCGUtilsDynMeshProcessBuilderFactoryData* First = MakeSemanticsDecorator(Leaf, nullptr, MakeShared<FReplaceSelectionOperation>(PlusX), EGeometryElementType::Face);
		First->SelectionHandoff = Case.Handoff;
		TSharedRef<FSelectionCapture> Capture = MakeShared<FSelectionCapture>();
		const UPCGUtilsDynMeshProcessBuilderFactoryData* Second = MakeSemanticsDecorator(First, Normal(FVector::UpVector, 0.9), MakeShared<FCaptureSelectionOperation>(Capture), EGeometryElementType::Face);
		RunNode(NewObject<UPCGDynMeshRealizeBuildersSettings>(), { { TEXT("Seeds"), DesignerSeed() }, { TEXT("Builders"), Second } });
		if (!TestEqual(TEXT("Second process ran once"), Capture->Meshes.Num(), 1)) { return false; }
		const TSet<int32> Selected = ToIDs(Capture->Meshes[0], Capture->Selections[0], EGeometryElementType::Face);
		TestEqual(Case.Why, Selected.Num(), Case.Expected);
	}

	// Nodes saved before the fix load with the legacy flag; new nodes do not, and the flag reaches the decorator.
	UPCGBevelEdgesSettings* NewBevel = NewObject<UPCGBevelEdgesSettings>();
	TestFalse(TEXT("A new node does not pass its selection on"), NewBevel->bLegacyBuilderSelectionHandoff);
	UPCGBevelEdgesSettings* OldBevel = NewObject<UPCGBevelEdgesSettings>();
	OldBevel->ApplyBuilderSelectionLegacyLoadDefaults(); // what PostLoad runs for a package saved before BuilderSelectionParity
	TestTrue(TEXT("An old Builder-capable node keeps passing its selection on"), OldBevel->bLegacyBuilderSelectionHandoff);
	const UPCGUtilsDynMeshProcessBuilderFactoryData* OldDecorator = FirstOutput<UPCGUtilsDynMeshProcessBuilderFactoryData>(
		RunNode(OldBevel, { { TEXT("Mesh"), Leaf }, { PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Normal(FVector::UpVector, 0.9) } }));
	const UPCGUtilsDynMeshProcessBuilderFactoryData* NewDecorator = FirstOutput<UPCGUtilsDynMeshProcessBuilderFactoryData>(
		RunNode(NewBevel, { { TEXT("Mesh"), Leaf }, { PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Normal(FVector::UpVector, 0.9) } }));
	if (TestNotNull(TEXT("Old node emits a Builder"), OldDecorator) && TestNotNull(TEXT("New node emits a Builder"), NewDecorator))
	{
		TestTrue(TEXT("Old node's decorator is Legacy"), OldDecorator->SelectionHandoff == EPCGUtilsDynMeshBuilderSelectionHandoff::Legacy);
		TestTrue(TEXT("New node's decorator hands on nothing"), NewDecorator->SelectionHandoff == EPCGUtilsDynMeshBuilderSelectionHandoff::None);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Matrix: every selector family x consumer domain x Invert is defined (evaluates), deterministic, and complements.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorMatrixTest, "PCGUtils.DynMesh.SelectorSemantics.Matrix", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorMatrixTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	UPCGDynamicMeshData* Box = MakeSemanticsBox();
	const FDynamicMesh3& Mesh = MeshOf(Box);
	UPCGDynamicMeshData* Volume = NewObject<UPCGDynamicMeshData>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Volume->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
		FTransform(FVector(50, 0, 0)), 60, 300, 300, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
	const UPCGPointArrayData* Points = MakeSemanticsPoints({ { FTransform(FVector(50, 0, 0)), FBox(FVector(-20), FVector(20)) } });
	FGeometrySelection TopSelection;
	TopSelection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	for (int32 T : Mesh.TriangleIndicesItr()) { if (Mesh.GetTriNormal(T).Z > 0.9) { TopSelection.Selection.Add(FGeoSelectionID::MeshTriangle(T).Encoded()); } }
	UPCGDynamicMeshSelectionData* Top = NewObject<UPCGDynamicMeshSelectionData>();
	Top->Initialize(Box, MoveTemp(TopSelection));

	struct FCase { FString Name; TFunction<UPCGUtilsDynMeshSelectionFactoryData*()> Make; };
	TArray<FCase> Cases;
	Cases.Add({ TEXT("By Normal"), [] { return Normal(FVector::UpVector, 0.5); } });
	Cases.Add({ TEXT("In Bounds"), [] { return InBox(FBox(FVector(0, -60, -60), FVector(60, 60, 60))); } });
	Cases.Add({ TEXT("By Distance"), [Points] { auto* F = NewObject<UPCGDynMeshDistanceSelectionFactoryData>(); F->TargetPointData.Add(Points); F->bConvertTargetsToLocalSpace = false; F->DistanceThreshold = 60.0; return F; } });
	Cases.Add({ TEXT("Inside Mesh"), [Volume] { auto* F = NewObject<UPCGDynMeshInsideMeshSelectionFactoryData>(); F->VolumeMeshes.Add(Volume); return F; } });
	Cases.Add({ TEXT("By Face Angle"), [] { return Creases(); } });
	Cases.Add({ TEXT("Edge Direction"), [] { auto* F = NewObject<UPCGEdgeDirectionFactoryData>(); F->Space = EPCGDynMeshDirectionSpace::MeshLocal; return F; } });
	Cases.Add({ TEXT("Sharp Edge"), [] { return NewObject<UPCGSharpEdgeSelectionFactoryData>(); } });
	Cases.Add({ TEXT("Interior Faces"), [] { return NewObject<UPCGSelectInteriorFacesFactoryData>(); } });
	Cases.Add({ TEXT("Triangles"), [] { return NewObject<UPCGSelectDynamicMeshTrianglesFactoryData>(); } });
	Cases.Add({ TEXT("By Polygroup"), [] { return NewObject<UPCGDynMeshPolygroupSelectionFactoryData>(); } });
	Cases.Add({ TEXT("Mesh Issues"), [] { return NewObject<UPCGDynMeshIssuesSelectionFactoryData>(); } });
	Cases.Add({ TEXT("Self Occlusion"), [] { auto* F = NewObject<UPCGSelectSelfOcclusionFactoryData>(); F->DirectionSpace = EPCGDynMeshSelfOcclusionDirectionSpace::MeshLocal; return F; } });
	Cases.Add({ TEXT("Constant All"), [] { return NewObject<UPCGDynMeshConstantSelectionFactoryData>(); } });
	Cases.Add({ TEXT("Expand"), [] { auto* F = NewObject<UPCGDynMeshExpandContractSelectionFactoryData>(); F->SeedFactory = Normal(FVector::UpVector, 0.9); return F; } });
	Cases.Add({ TEXT("Contract"), [] { auto* F = NewObject<UPCGDynMeshExpandContractSelectionFactoryData>(); F->SeedFactory = Normal(FVector::UpVector, -2.0); F->bContract = true; return F; } });
	Cases.Add({ TEXT("Expand To Connected"), [] { auto* F = NewObject<UPCGDynMeshExpandToConnectedSelectionFactoryData>(); F->SeedFactory = Normal(FVector::UpVector, 0.9); return F; } });
	Cases.Add({ TEXT("Selection Boundary"), [] { auto* F = NewObject<UPCGDynMeshSelectionBoundaryFactoryData>(); F->RegionFactory = Normal(FVector::UpVector, 0.9); return F; } });
	Cases.Add({ TEXT("Literal Selection"), [Top] { auto* F = NewObject<UPCGUtilsDynMeshLiteralSelectionFactoryData>(); F->SelectionData = Top; return F; } });
	Cases.Add({ TEXT("AND"), [] { return Group(EPCGUtilsCompoundSelectorMode::And, { Normal(FVector::UpVector, 0.5), Creases() }); } });
	Cases.Add({ TEXT("OR"), [] { return Group(EPCGUtilsCompoundSelectorMode::Or, { Normal(FVector::UpVector, 0.5), Creases() }); } });
	Cases.Add({ TEXT("NOT"), [] { return Group(EPCGUtilsCompoundSelectorMode::Not, { Creases() }); } });

	FPCGContext Context;
	for (const FCase& Case : Cases)
	{
		for (EPCGUtilsDynMeshSelectorDomain SelectionDomain : { EPCGUtilsDynMeshSelectorDomain::Auto, EPCGUtilsDynMeshSelectorDomain::Vertices,
			EPCGUtilsDynMeshSelectorDomain::Edges, EPCGUtilsDynMeshSelectorDomain::Triangles })
		for (EGeometryElementType Type : SemanticsDomains)
		{
			UPCGUtilsDynMeshSelectionFactoryData* Plain = Case.Make();
			UPCGUtilsDynMeshSelectionFactoryData* Inverted = Case.Make();
			Plain->SelectionDomain = Inverted->SelectionDomain = SelectionDomain;
			EGeometryElementType Fixed;
			if (Plain->GetFixedElementType(Fixed) && !Plain->SupportsSelectionDomain(Fixed))
			{
				continue; // The node refuses this Selection Domain with an exact error (SelectionDomainValidation).
			}
			Inverted->bInvertSelection = true;
			Plain->Prepare(&Context);
			Inverted->Prepare(&Context);
			TSet<int32> First, Second, Complement;
			const FString Where = FString::Printf(TEXT("%s (Selection Domain %s) in %s"), *Case.Name,
				*StaticEnum<EPCGUtilsDynMeshSelectorDomain>()->GetNameStringByValue(static_cast<int64>(SelectionDomain)), DomainName(Type));
			if (!TestTrue(Where + TEXT(" evaluates"), EvaluateSet(Plain, Box, Type, First, &Context))) { continue; }
			TestTrue(Where + TEXT(" evaluates again"), EvaluateSet(Plain, Box, Type, Second, &Context));
			TestTrue(Where + TEXT(" is deterministic"), SameSet(First, Second));
			if (TestTrue(Where + TEXT(" inverted evaluates"), EvaluateSet(Inverted, Box, Type, Complement, &Context)))
			{
				TestTrue(FString::Printf(TEXT("%s inverted is the complement: got %s for plain %s"), *Where, *Show(Complement), *Show(First)),
					SameSet(Complement, Minus(Universe(Mesh, Type), First)));
			}
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Selection Domain: hand-computed sets on a box and a cylinder.
// ---------------------------------------------------------------------------------------------------------------------

namespace PCGUtilsDynMeshSelectorSemanticsTests
{
	UPCGDynMeshNormalSelectionFactoryData* NormalIn(EPCGUtilsDynMeshSelectorDomain Domain, const FVector& Direction, double Dot, bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = Normal(Direction, Dot, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, bInvert);
		Factory->SelectionDomain = Domain;
		return Factory;
	}

	/** Elements whose every corner satisfies a position predicate, as geometric keys. */
	TSet<FString> Where(const FDynamicMesh3& Mesh, EGeometryElementType Type, TFunction<bool(const FVector3d&)> Corner,
		TFunction<bool(int32)> Extra = nullptr)
	{
		TSet<int32> IDs;
		for (int32 ID : Universe(Mesh, Type))
		{
			TArray<FVector3d> Corners;
			if (Type == EGeometryElementType::Vertex) { Corners.Add(Mesh.GetVertex(ID)); }
			else if (Type == EGeometryElementType::Edge) { const FIndex2i V = Mesh.GetEdgeV(ID); Corners = { Mesh.GetVertex(V.A), Mesh.GetVertex(V.B) }; }
			else { const FIndex3i V = Mesh.GetTriangle(ID); Corners = { Mesh.GetVertex(V.A), Mesh.GetVertex(V.B), Mesh.GetVertex(V.C) }; }
			bool bAll = true;
			for (const FVector3d& P : Corners) { bAll &= Corner(P); }
			if (bAll && (!Extra || Extra(ID))) { IDs.Add(ID); }
		}
		return Keys(Mesh, IDs, Type);
	}

	void ExpectKeys(FAutomationTestBase& Test, const FString& What, const UPCGUtilsDynMeshSelectionFactoryData* Factory,
		const UPCGDynamicMeshData* Data, EGeometryElementType Type, const TSet<FString>& Expected)
	{
		const FDynamicMesh3& Mesh = MeshOf(Data);
		const TSet<FString> Got = Keys(Mesh, Eval(Test, Factory, Data, Type, What), Type);
		const bool bSame = Got.Num() == Expected.Num() && Got.Includes(Expected);
		Test.TestTrue(FString::Printf(TEXT("%s, consumed as %s: %d elements, expected %d"), *What, DomainName(Type), Got.Num(), Expected.Num()), bSame);
		if (!bSame)
		{
			Test.AddInfo(FString::Printf(TEXT("  got: %s"), *FString::Join(Got.Array(), TEXT("  "))));
			Test.AddInfo(FString::Printf(TEXT("  expected: %s"), *FString::Join(Expected.Array(), TEXT("  "))));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectionDomainBoxTest, "PCGUtils.DynMesh.SelectorSemantics.SelectionDomainBox", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectionDomainBoxTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	using EDomain = EPCGUtilsDynMeshSelectorDomain;
	using EMode = EPCGUtilsCompoundSelectorMode;
	const UPCGDynamicMeshData* Box = MakeSemanticsBox();
	const FDynamicMesh3& Mesh = MeshOf(Box);
	TestEqual(TEXT("Box vertices are shared between faces"), Mesh.VertexCount(), 8);
	const FVector Up = FVector::UpVector;
	auto Top = [](const FVector3d& P) { return FMath::IsNearlyEqual(P.Z, 50.0, 0.01); };
	auto Any = [](const FVector3d&) { return true; };
	auto Long = [&Mesh](int32 EdgeID) { const FIndex2i V = Mesh.GetEdgeV(EdgeID); return FVector3d::Distance(Mesh.GetVertex(V.A), Mesh.GetVertex(V.B)) > 120.0; };
	const EGeometryElementType Vertex = EGeometryElementType::Vertex, Edge = EGeometryElementType::Edge, Face = EGeometryElementType::Face;

	// Edges: an edge normal is the average of its two face normals. Rim edges of the top face average up with a
	// side, (0.707 up): they fail 0.9 and pass 0.7. The top diagonal lies between two up faces: up, passes both.
	ExpectKeys(*this, TEXT("Edges, up >= 0.9"), NormalIn(EDomain::Edges, Up, 0.9), Box, Edge, Where(Mesh, Edge, Top, Long));
	ExpectKeys(*this, TEXT("Edges, up >= 0.7"), NormalIn(EDomain::Edges, Up, 0.7), Box, Edge, Where(Mesh, Edge, Top));
	ExpectKeys(*this, TEXT("Edges, up >= 0.9"), NormalIn(EDomain::Edges, Up, 0.9), Box, Face, Where(Mesh, Face, Top));
	ExpectKeys(*this, TEXT("Edges, up >= 0.9"), NormalIn(EDomain::Edges, Up, 0.9), Box, Vertex, Where(Mesh, Vertex, Top, [&](int32 V)
	{
		// The two ends of the top diagonal.
		for (int32 E : Mesh.VtxEdgesItr(V)) { if (Long(E) && Top(Mesh.GetVertex(Mesh.GetEdgeV(E).A)) && Top(Mesh.GetVertex(Mesh.GetEdgeV(E).B))) { return true; } }
		return false;
	}));
	// Invert complements after conversion, in the consumer's element type: 12 - 2 top triangles.
	ExpectKeys(*this, TEXT("Edges, up >= 0.9, inverted"), NormalIn(EDomain::Edges, Up, 0.9, true), Box, Face, Where(Mesh, Face, Any, [&](int32 T) { return Mesh.GetTriNormal(T).Z < 0.9; }));

	// Vertices: angle-weighted, so a box corner's normal is (±1,±1,±1)/sqrt(3), dot with up 0.577 whatever the
	// triangulation. Up >= 0.5 selects the 4 top corners; >= 0.9 none.
	ExpectKeys(*this, TEXT("Vertices, up >= 0.5"), NormalIn(EDomain::Vertices, Up, 0.5), Box, Vertex, Where(Mesh, Vertex, Top));
	ExpectKeys(*this, TEXT("Vertices, up >= 0.9"), NormalIn(EDomain::Vertices, Up, 0.9), Box, Vertex, {});
	// Partial inclusion: every triangle with a top corner, so all but the 2 bottom triangles.
	ExpectKeys(*this, TEXT("Vertices, up >= 0.5"), NormalIn(EDomain::Vertices, Up, 0.5), Box, Face, Where(Mesh, Face, Any, [&](int32 T) { return Mesh.GetTriNormal(T).Z > -0.9; }));
	// Full inclusion (Allow Partial Inclusion off): only triangles whose three corners are on top.
	{
		UPCGDynMeshNormalSelectionFactoryData* Full = NormalIn(EDomain::Vertices, Up, 0.5);
		Full->bAllowPartialInclusion = false;
		ExpectKeys(*this, TEXT("Vertices, up >= 0.5, full inclusion"), Full, Box, Face, Where(Mesh, Face, Top));
	}

	// Triangles: the same as Auto for a face test.
	ExpectKeys(*this, TEXT("Triangles, up >= 0.9"), NormalIn(EDomain::Triangles, Up, 0.9), Box, Edge, Where(Mesh, Edge, Top));
	ExpectKeys(*this, TEXT("Auto, up >= 0.9"), NormalIn(EDomain::Auto, Up, 0.9), Box, Edge, Where(Mesh, Edge, Top));

	// Position selectors test their own element: an edge midpoint, a vertex, a centroid. The bounds hold x >= 40.
	const FBox PlusX(FVector(40, -60, -60), FVector(60, 60, 60));
	auto OnPlusX = [](const FVector3d& P) { return FMath::IsNearlyEqual(P.X, 50.0, 0.01); };
	// Consumed as triangles with partial inclusion: the 4 +X corners reach every triangle not on the -X side (10);
	// the 5 +X edges reach the 2 +X triangles and the 4 that share a rim edge with them (6); triangles are the 2.
	auto CornersOnPlusX = [&Mesh, OnPlusX](int32 T)
	{
		const FIndex3i V = Mesh.GetTriangle(T);
		return int32(OnPlusX(Mesh.GetVertex(V.A))) + int32(OnPlusX(Mesh.GetVertex(V.B))) + int32(OnPlusX(Mesh.GetVertex(V.C)));
	};
	const TPair<EDomain, int32> PlusXCases[] = { { EDomain::Vertices, 1 }, { EDomain::Edges, 2 }, { EDomain::Triangles, 3 } };
	for (const TPair<EDomain, int32>& Case : PlusXCases)
	{
		UPCGDynMeshBoundsSelectionFactoryData* Bounds = InBox(PlusX);
		Bounds->SelectionDomain = Case.Key;
		const FString Name = FString::Printf(TEXT("In Bounds x >= 40, Selection Domain %d"), static_cast<int32>(Case.Key));
		ExpectKeys(*this, Name, Bounds, Box, Face, Where(Mesh, Face, Any, [&](int32 T) { return CornersOnPlusX(T) >= Case.Value; }));
	}
	{
		UPCGDynMeshBoundsSelectionFactoryData* Bounds = InBox(PlusX);
		Bounds->SelectionDomain = EDomain::Vertices;
		ExpectKeys(*this, TEXT("In Bounds x >= 40, Selection Domain Vertices"), Bounds, Box, Edge, Where(Mesh, Edge, Any, [&](int32 E)
		{
			const FIndex2i V = Mesh.GetEdgeV(E);
			return OnPlusX(Mesh.GetVertex(V.A)) || OnPlusX(Mesh.GetVertex(V.B));
		}));
	}

	// Combiners: Auto combines in the consumer's element type, a fixed domain combines there and converts.
	// Edges touching an up face AND touching a +X face: the one shared rim edge. Triangles both up and +X: none.
	const UPCGUtilsDynMeshSelectionFactoryData* UpFaces = Normal(Up, 0.5);
	const UPCGUtilsDynMeshSelectionFactoryData* PlusXFaces = Normal(FVector(1, 0, 0), 0.5);
	ExpectKeys(*this, TEXT("AND(up, +X), Auto"), Group(EMode::And, { UpFaces, PlusXFaces }), Box, Edge, Where(Mesh, Edge, [&](const FVector3d& P) { return Top(P) && OnPlusX(P); }));
	UPCGDynMeshCompoundSelectorData* InTriangles = Group(EMode::And, { UpFaces, PlusXFaces });
	InTriangles->SelectionDomain = EDomain::Triangles;
	ExpectKeys(*this, TEXT("AND(up, +X), Selection Domain Triangles"), InTriangles, Box, Edge, {});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectionDomainCylinderTest, "PCGUtils.DynMesh.SelectorSemantics.SelectionDomainCylinder", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectionDomainCylinderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	using EDomain = EPCGUtilsDynMeshSelectorDomain;
	const UPCGDynamicMeshData* Cylinder = MakeSemanticsCylinder();
	const FDynamicMesh3& Mesh = MeshOf(Cylinder);
	AddInfo(FString::Printf(TEXT("Cylinder: %d vertices, %d edges, %d triangles"), Mesh.VertexCount(), Mesh.EdgeCount(), Mesh.TriangleCount()));
	const FVector PlusX(1, 0, 0);
	const EGeometryElementType Vertex = EGeometryElementType::Vertex, Edge = EGeometryElementType::Edge, Face = EGeometryElementType::Face;
	auto AtAngleZero = [](const FVector3d& P) { return FMath::IsNearlyEqual(P.X, 50.0, 0.01) && FMath::IsNearlyZero(P.Y, 0.01); };

	// 8 sides, corners at multiples of 45 degrees, side faces facing 22.5 + 45k degrees.
	// Triangles: the two side quads either side of +X face 22.5 degrees off it, dot 0.924: 4 triangles at >= 0.9.
	ExpectKeys(*this, TEXT("Triangles, +X >= 0.9"), NormalIn(EDomain::Triangles, PlusX, 0.9), Cylinder, Face, Where(Mesh, Face,
		[](const FVector3d& P) { return P.X > 30.0; }, [&](int32 T) { return Mesh.GetTriNormal(T).X > 0.9; }));
	// Edges: the vertical edge at 0 degrees averages the faces at +-22.5: exactly +X. The diagonals inside those
	// quads have one face's normal, 0.924 < 0.95. So one edge.
	ExpectKeys(*this, TEXT("Edges, +X >= 0.95"), NormalIn(EDomain::Edges, PlusX, 0.95), Cylinder, Edge, Where(Mesh, Edge, AtAngleZero));
	// Vertices: the corner at 0 degrees on each rim sees the cap (135 degrees, up/down) and two sides (90 degrees
	// each, at +-22.5): x = 180 cos 22.5 / |(166.3, 135)| = 0.776. Corners at 45 degrees: 0.776 cos 45 = 0.549.
	ExpectKeys(*this, TEXT("Vertices, +X >= 0.7"), NormalIn(EDomain::Vertices, PlusX, 0.7), Cylinder, Vertex, Where(Mesh, Vertex, AtAngleZero));
	ExpectKeys(*this, TEXT("Vertices, +X >= 0.8"), NormalIn(EDomain::Vertices, PlusX, 0.8), Cylinder, Vertex, {});
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The stairs nosing, end to end through the real nodes: exactly one edge per step, Builder chain and realized alike.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorStairsNosingTest, "PCGUtils.DynMesh.SelectorSemantics.StairsNosing", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorStairsNosingTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	using EMode = EPCGUtilsCompoundSelectorMode;
	UPCGLinearStairsBuilderSettings* StairsNode = MakeDesignerStairsSettings();
	const int32 NumSteps = StairsNode->NumSteps;
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = FirstOutput<UPCGUtilsDynMeshBuilderFactoryData>(RunNode(StairsNode, {}));
	const UPCGPointArrayData* Seeds = DesignerSeed();
	const UPCGDynamicMeshData* Realized = Builder ? FirstOutput<UPCGDynamicMeshData>(RunNode(NewObject<UPCGDynMeshRealizeBuildersSettings>(),
		{ { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Builder } })) : nullptr;
	if (!TestNotNull(TEXT("Realized stairs"), Realized)) { return false; }
	const FDynamicMesh3& Mesh = MeshOf(Realized);

	// The stairs rise along +X: a riser faces -X, a tread faces +Z, so a nosing edge's normal is (-1,0,1)/sqrt(2).
	UPCGDynMeshNormalSelectionFactoryProviderSettings* EdgeNormalNode = MakeNormalNode(0.9, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, false);
	EdgeNormalNode->ReferenceDirection = FVector(-1, 0, 1);
	EdgeNormalNode->SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Edges;
	UPCGDynMeshFaceAngleSelectionSettings* RidgeNode = NewObject<UPCGDynMeshFaceAngleSelectionSettings>();
	RidgeNode->Fold = EPCGUtilsDynMeshEdgeFold::Convex;
	UPCGDynMeshFaceAngleSelectionSettings* ValleyNode = NewObject<UPCGDynMeshFaceAngleSelectionSettings>();
	ValleyNode->Fold = EPCGUtilsDynMeshEdgeFold::Concave;
	const UPCGUtilsDynMeshSelectionFactoryData* EdgeNormal = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(EdgeNormalNode, {}));
	const UPCGUtilsDynMeshSelectionFactoryData* Ridges = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(RidgeNode, {}));
	const UPCGUtilsDynMeshSelectionFactoryData* Valleys = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(ValleyNode, {}));
	UPCGDynMeshCompoundSelectorSettings* AndNode = NewObject<UPCGDynMeshCompoundSelectorSettings>();
	AndNode->Mode = EMode::And;
	const UPCGUtilsDynMeshSelectionFactoryData* Nosing = FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(AndNode,
		{ { TEXT("Selectors"), EdgeNormal }, { TEXT("Selectors"), Ridges } }));
	if (!TestNotNull(TEXT("By Normal node"), EdgeNormal) || !TestNotNull(TEXT("By Face Angle node"), Ridges) ||
		!TestNotNull(TEXT("By Face Angle concave node"), Valleys) || !TestNotNull(TEXT("AND node"), Nosing)) { return false; }

	const EGeometryElementType Edge = EGeometryElementType::Edge;
	const TSet<int32> ByEdgeNormal = Eval(*this, EdgeNormal, Realized, Edge, TEXT("By Normal, Selection Domain Edges"));
	const TSet<int32> ByValley = Eval(*this, Valleys, Realized, Edge, TEXT("By Face Angle, Concave"));
	const TSet<int32> Selected = Eval(*this, Nosing, Realized, Edge, TEXT("Nosing recipe"));
	// An edge normal alone cannot tell a nosing from the inside corner where a tread meets the next riser: both
	// average +Z and -X. Fold does.
	TestEqual(TEXT("By Normal in Edges selects the nosings and the inside corners: 2 x Num Steps - 1"), ByEdgeNormal.Num(), 2 * NumSteps - 1);
	TestEqual(TEXT("By Face Angle Concave selects the inside corners: Num Steps - 1"), ByValley.Num(), NumSteps - 1);
	TestEqual(TEXT("The nosing recipe selects exactly one edge per step"), Selected.Num(), NumSteps);

	TSet<int64> Heights;
	for (int32 EdgeID : Selected)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		const FVector3d A = Mesh.GetVertex(V.A), B = Mesh.GetVertex(V.B);
		const FIndex2i T = Mesh.GetEdgeT(EdgeID);
		const FVector3d NA = Mesh.GetTriNormal(T.A), NB = Mesh.GetTriNormal(T.B);
		const bool bTreadAndRiser = (NA.Z > 0.99 && NB.X < -0.99) || (NB.Z > 0.99 && NA.X < -0.99);
		TestTrue(FString::Printf(TEXT("Edge %d runs across the stairs (along Y) and joins a tread to its riser"), EdgeID),
			FMath::IsNearlyEqual(A.X, B.X, 0.01) && FMath::IsNearlyEqual(A.Z, B.Z, 0.01) && bTreadAndRiser);
		Heights.Add(FMath::RoundToInt64(A.Z * 100.0));
	}
	TestEqual(TEXT("The selected nosings are on Num Steps different heights"), Heights.Num(), NumSteps);

	// What Bevel Edges receives, in a Builder chain and on the realized mesh.
	TSharedRef<FSelectionCapture> Capture = MakeShared<FSelectionCapture>();
	RunNode(NewObject<UPCGDynMeshRealizeBuildersSettings>(), { { TEXT("Seeds"), Seeds },
		{ TEXT("Builders"), MakeSemanticsDecorator(Builder, Nosing, MakeShared<FCaptureSelectionOperation>(Capture), Edge) } });
	if (TestEqual(TEXT("The Builder chain ran once"), Capture->Meshes.Num(), 1))
	{
		const TSet<FString> Chain = Keys(Capture->Meshes[0], ToIDs(Capture->Meshes[0], Capture->Selections[0], Edge), Edge);
		const TSet<FString> Direct = Keys(Mesh, Selected, Edge);
		TestTrue(TEXT("The Builder chain selects the same nosing edges"), Chain.Num() == Direct.Num() && Chain.Includes(Direct));
	}
	const UPCGDynamicMeshData* Deferred = nullptr; const UPCGDynamicMeshData* Immediate = nullptr; const UPCGDynamicMeshData* Leaf = nullptr;
	if (BevelBothWays(*this, Builder, Nosing, Seeds, Deferred, Immediate, Leaf))
	{
		TestTrue(TEXT("Bevelling the nosings changes the stairs"), MeshOf(Immediate).TriangleCount() > Mesh.TriangleCount());
		TestTrue(TEXT("Builder chain and realized mesh bevel the nosings identically"), ShapeOf(MeshOf(Deferred)) == ShapeOf(MeshOf(Immediate)));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectorFoldBoxTest, "PCGUtils.DynMesh.SelectorSemantics.FaceAngleFold", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectorFoldBoxTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	const UPCGDynamicMeshData* Box = MakeSemanticsBox();
	for (const TPair<EPCGUtilsDynMeshEdgeFold, int32> Expected : { TPair<EPCGUtilsDynMeshEdgeFold, int32>(EPCGUtilsDynMeshEdgeFold::Any, 12),
		TPair<EPCGUtilsDynMeshEdgeFold, int32>(EPCGUtilsDynMeshEdgeFold::Convex, 12), TPair<EPCGUtilsDynMeshEdgeFold, int32>(EPCGUtilsDynMeshEdgeFold::Concave, 0) })
	{
		UPCGDynMeshFaceAngleSelectionFactoryData* Factory = Creases();
		Factory->Fold = Expected.Key;
		TestEqual(FString::Printf(TEXT("Box edges with Fold %d"), static_cast<int32>(Expected.Key)),
			Eval(*this, Factory, Box, EGeometryElementType::Edge, TEXT("By Face Angle")).Num(), Expected.Value);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshSelectionDomainValidationTest, "PCGUtils.DynMesh.SelectorSemantics.SelectionDomainValidation", PCGUtilsDynMeshSelectorSemanticsTests::SemanticsFlags)
bool FPCGDynMeshSelectionDomainValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorSemanticsTests;
	// By Face Angle only exists on edges: it hides Selection Domain, and an override to Triangles is refused with
	// the exact property, value and supported domains.
	UPCGDynMeshFaceAngleSelectionSettings* FaceAngle = NewObject<UPCGDynMeshFaceAngleSelectionSettings>();
	TestFalse(TEXT("By Face Angle hides Selection Domain"), FaceAngle->bShowSelectionDomain);
	FaceAngle->SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Triangles;
	AddExpectedError(TEXT("Select | By Face Angle: Selection Domain is 'Triangles', but this selector can only test Edges. Set Selection Domain to Auto or to one of those."),
		EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("By Face Angle with Selection Domain Triangles emits no Selector"), FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(FaceAngle, {})));
	FaceAngle->SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Edges;
	TestNotNull(TEXT("By Face Angle with Selection Domain Edges is fine"), FirstOutput<UPCGUtilsDynMeshSelectionFactoryData>(RunNode(FaceAngle, {})));

	// Which nodes show it.
	TestTrue(TEXT("By Normal shows Selection Domain"), NewObject<UPCGDynMeshNormalSelectionFactoryProviderSettings>()->bShowSelectionDomain);
	TestTrue(TEXT("In Bounds shows Selection Domain"), NewObject<UPCGDynMeshBoundsSelectionFactoryProviderSettings>()->bShowSelectionDomain);
	TestTrue(TEXT("AND/OR/NOT shows Selection Domain"), NewObject<UPCGDynMeshCompoundSelectorSettings>()->bShowSelectionDomain);
	TestFalse(TEXT("Constant hides Selection Domain"), NewObject<UPCGDynMeshConstantSelectionFactoryProviderSettings>()->bShowSelectionDomain);
	return true;
}

#endif
