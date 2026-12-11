// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PCGDynMeshRefitBuilder.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGStaticMeshPrimitive.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Engine/StaticMesh.h"
#include "Factories/PCGUtilsDynMeshOperandProcessBuilderFactory.h"
#include "Geometry/PCGUtilsStaticMeshBrushCache.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace PCGUtilsDynMeshStaticMeshBuilderTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const TCHAR* CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* PlanePath = TEXT("/Engine/BasicShapes/Plane.Plane");

	UPCGStaticMeshBuilderSettings* MakeNode(const TCHAR* Path, bool bFit = false)
	{
		UPCGStaticMeshBuilderSettings* Node = NewObject<UPCGStaticMeshBuilderSettings>();
		Node->StaticMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(Path));
		// bFit asks for Uniform (Min), which was the default until Scale To Fit became off by default.
		Node->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
		if (!bFit)
		{
			Node->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
			Node->Fitting.Justification.bDoJustifyX = Node->Fitting.Justification.bDoJustifyY = Node->Fitting.Justification.bDoJustifyZ = false;
		}
		return Node;
	}

	FPCGUtilsDynMeshBuildContext MakeSeed(const FBox& Bounds, const FTransform& Transform = FTransform::Identity)
	{
		FPCGUtilsDynMeshBuildContext Seed;
		Seed.Context = nullptr;
		Seed.SeedTransform = Transform;
		Seed.SeedLocalBounds = Bounds;
		return Seed;
	}

	bool Build(const UPCGUtilsDynMeshBuilderFactoryData* Builder, const FPCGUtilsDynMeshBuildContext& Seed, FPCGUtilsDynMeshBuildResult& Out)
	{
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder ? Builder->CreateOperation(nullptr) : nullptr;
		return Operation.IsValid() && Operation->Build(Seed, Out) && Out.MeshData;
	}

	FBox Bounds(const FPCGUtilsDynMeshBuildResult& Result)
	{
		const UE::Geometry::FAxisAlignedBox3d B = Result.MeshData->GetDynamicMesh()->GetMeshPtr()->GetBounds();
		return FBox(FVector(B.Min), FVector(B.Max));
	}

	const UPCGUtilsDynMeshBuilderFactoryData* Factory(UPCGStaticMeshBuilderSettings* Node)
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(Node->CreateFactory(nullptr));
	}

	const UPCGCreatePrimitiveStaticMeshSettings* Primitive(const UPCGUtilsDynMeshBuilderFactoryData* Builder)
	{
		const UPCGPrimitiveBuilderFactoryData* Leaf = Cast<UPCGPrimitiveBuilderFactoryData>(Builder);
		return Leaf ? Cast<UPCGCreatePrimitiveStaticMeshSettings>(Leaf->Primitive) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStaticMeshBuilderRealiseTest, "PCGUtils.DynMesh.Builder.StaticMesh.RealisesTheAsset",
	PCGUtilsDynMeshStaticMeshBuilderTests::Flags)
bool FPCGUtilsStaticMeshBuilderRealiseTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStaticMeshBuilderTests;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, CubePath);
	if (!TestNotNull(TEXT("Engine cube asset"), Cube)) { return false; }
	UDynamicMesh* Direct = NewObject<UDynamicMesh>(GetTransientPackage());
	EGeometryScriptOutcomePins Outcome;
	UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMeshV2(Cube, Direct, FGeometryScriptCopyMeshFromAssetOptions(),
		FGeometryScriptMeshReadLOD(), Outcome, false);

	FPCGUtilsDynMeshBuildResult Result;
	if (!TestTrue(TEXT("Static Mesh Builder realises"), Build(Factory(MakeNode(CubePath)), MakeSeed(FBox(FVector(-10), FVector(10))), Result))) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = *Result.MeshData->GetDynamicMesh()->GetMeshPtr();
	TestEqual(TEXT("Vertex count is the asset's"), Mesh.VertexCount(), Direct->GetMeshPtr()->VertexCount());
	TestEqual(TEXT("Triangle count is the asset's"), Mesh.TriangleCount(), Direct->GetMeshPtr()->TriangleCount());
	const FBox B = Bounds(Result);
	TestEqual(TEXT("No fitting: the asset's own bounds (min)"), B.Min, Cube->GetBoundingBox().Min, 1e-3);
	TestEqual(TEXT("No fitting: the asset's own bounds (max)"), B.Max, Cube->GetBoundingBox().Max, 1e-3);
	TestEqual(TEXT("Material slots carried onto the realised data"), Result.MeshData->GetMaterials().Num(), Cube->GetStaticMaterials().Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStaticMeshBuilderFittingTest, "PCGUtils.DynMesh.Builder.StaticMesh.FittingAndRefitUseTheAssetBounds",
	PCGUtilsDynMeshStaticMeshBuilderTests::Flags)
bool FPCGUtilsStaticMeshBuilderFittingTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStaticMeshBuilderTests;
	// A disc-like target: 40 x 40 wide, 10 deep, bottom at Z 0. The cube is 100 on a side.
	const FBox Target(FVector(-20, -20, 0), FVector(20, 20, 10));
	{
		FPCGUtilsDynMeshBuildResult Result;
		TestTrue(TEXT("Default fit builds"), Build(Factory(MakeNode(CubePath, /*bFit=*/true)), MakeSeed(Target), Result));
		const FBox B = Bounds(Result);
		TestEqual(TEXT("Uniform Min: scaled to the 10 depth, a 10 cube (size)"), B.GetSize(), FVector(10.0), 1e-3);
		TestEqual(TEXT("Uniform Min: centred in the target"), B.GetCenter(), FVector(0, 0, 5), 1e-3);
	}
	UPCGStaticMeshBuilderSettings* Bottom = MakeNode(CubePath, true);
	Bottom->Fitting.Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
	Bottom->Fitting.Justification.JustifyZ.To = EPCGUtilsJustifyTo::Min;
	Bottom->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Bottom->Fitting.ScaleToFit.ScaleToFitX = Bottom->Fitting.ScaleToFit.ScaleToFitY = EPCGUtilsScaleToFit::Fill;
	Bottom->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::None;
	{
		FPCGUtilsDynMeshBuildResult Result;
		TestTrue(TEXT("Bottom aligned builds"), Build(Factory(Bottom), MakeSeed(Target), Result));
		const FBox B = Bounds(Result);
		TestEqual(TEXT("Bottom aligned: base on the target bottom"), B.Min.Z, 0.0, 1e-3);
		TestEqual(TEXT("Bottom aligned: X filled"), B.GetSize().X, 40.0, 1e-3);
	}
	Bottom->Fitting.Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Max;
	Bottom->Fitting.Justification.JustifyZ.To = EPCGUtilsJustifyTo::Max;
	{
		FPCGUtilsDynMeshBuildResult Result;
		TestTrue(TEXT("Top aligned builds"), Build(Factory(Bottom), MakeSeed(Target), Result));
		TestEqual(TEXT("Top aligned: top on the target top"), Bounds(Result).Max.Z, 10.0, 1e-3);
	}

	// Builder | Refit of an unfitted Static Mesh Builder, under the fit modes the primitive tests use.
	const UPCGUtilsDynMeshBuilderFactoryData* Source = Factory(MakeNode(CubePath));
	struct FCase { const TCHAR* Name; EPCGUtilsFitMode Mode; EPCGUtilsScaleToFit Fit; FVector Size; };
	for (const FCase& Case : {FCase{TEXT("None"), EPCGUtilsFitMode::None, EPCGUtilsScaleToFit::None, FVector(100.0)},
		FCase{TEXT("Uniform Min"), EPCGUtilsFitMode::Uniform, EPCGUtilsScaleToFit::Min, FVector(10.0)},
		FCase{TEXT("Uniform Max"), EPCGUtilsFitMode::Uniform, EPCGUtilsScaleToFit::Max, FVector(40.0)},
		FCase{TEXT("Individual Fill"), EPCGUtilsFitMode::Individual, EPCGUtilsScaleToFit::Fill, FVector(40, 40, 10)}})
	{
		UPCGDynMeshRefitBuilderData* Refit = NewObject<UPCGDynMeshRefitBuilderData>();
		Refit->Source = Source;
		Refit->Fitting.ScaleToFit.ScaleToFitMode = Case.Mode;
		Refit->Fitting.ScaleToFit.ScaleToFit = Case.Fit;
		Refit->Fitting.ScaleToFit.ScaleToFitX = Refit->Fitting.ScaleToFit.ScaleToFitY = Refit->Fitting.ScaleToFit.ScaleToFitZ = Case.Fit;
		FPCGUtilsDynMeshBuildResult Result;
		if (!TestTrue(*FString::Printf(TEXT("Refit %s builds"), Case.Name), Build(Refit, MakeSeed(Target), Result))) { continue; }
		const FBox B = Bounds(Result);
		TestEqual(*FString::Printf(TEXT("Refit %s: size"), Case.Name), B.GetSize(), Case.Size, 1e-3);
		TestEqual(*FString::Printf(TEXT("Refit %s: centred on the target"), Case.Name), B.GetCenter(), FVector(0, 0, 5), 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStaticMeshBuilderUnionTest, "PCGUtils.DynMesh.Builder.StaticMesh.UnionWithCylinderIsClosed",
	PCGUtilsDynMeshStaticMeshBuilderTests::Flags)
bool FPCGUtilsStaticMeshBuilderUnionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStaticMeshBuilderTests;
	// A coin: a Builder | Cylinder disc, with a Static Mesh cube refitted onto its top face and unioned in.
	UPCGCylinderBuilderSettings* Disc = NewObject<UPCGCylinderBuilderSettings>();
	Disc->Radius = 50.0f;
	Disc->Height = 10.0f;
	Disc->RadialSteps = 24;
	Disc->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
	Disc->Fitting.Justification.bDoJustifyX = Disc->Fitting.Justification.bDoJustifyY = Disc->Fitting.Justification.bDoJustifyZ = false;
	const UPCGUtilsDynMeshBuilderFactoryData* DiscBuilder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Disc->CreateFactory(nullptr));

	UPCGDynMeshRefitBuilderData* Detail = NewObject<UPCGDynMeshRefitBuilderData>();
	Detail->Source = Factory(MakeNode(CubePath));
	Detail->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Detail->Fitting.ScaleToFit.ScaleToFitX = Detail->Fitting.ScaleToFit.ScaleToFitY = Detail->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
	Detail->Fitting.PaddingMin = FVector(30, 30, 8);  // the seed box is -50..50 wide and 0..20 tall: the cube sits 8..20
	Detail->Fitting.PaddingMax = FVector(30, 30, 0);

	UPCGUtilsDynMeshOperandProcessBuilderFactoryData* Union = NewObject<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>();
	Union->PrimaryBuilder = DiscBuilder;
	Union->OperandBuilder = Detail;
	UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>();
	Boolean->BooleanOperation = EGeometryScriptBooleanOperation::Union;
	Union->Operation = Boolean->CreateProcessOperation(nullptr);

	FPCGUtilsDynMeshBuildResult Result;
	if (!TestTrue(TEXT("Union realises"), Build(Union, MakeSeed(FBox(FVector(-50, -50, 0), FVector(50, 50, 20))), Result))) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = *Result.MeshData->GetDynamicMesh()->GetMeshPtr();
	int32 Open = 0;
	for (const int32 EdgeID : Mesh.EdgeIndicesItr())
	{
		Open += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
	}
	TestEqual(TEXT("The union is closed"), Open, 0);
	const FBox B = Bounds(Result);
	TestEqual(TEXT("The disc's bottom"), B.Min.Z, 0.0, 1e-3);
	TestEqual(TEXT("The refitted cube's top"), B.Max.Z, 20.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStaticMeshBuilderCrcTest, "PCGUtils.DynMesh.Builder.StaticMesh.CrcAndCache",
	PCGUtilsDynMeshStaticMeshBuilderTests::Flags)
bool FPCGUtilsStaticMeshBuilderCrcTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStaticMeshBuilderTests;
	const UPCGUtilsDynMeshBuilderFactoryData* CubeA = Factory(MakeNode(CubePath));
	const int32 EntriesAfterFirst = FStaticMeshBrushCache::Get().NumBrushEntries();
	const UPCGUtilsDynMeshBuilderFactoryData* CubeB = Factory(MakeNode(CubePath));
	const UPCGUtilsDynMeshBuilderFactoryData* Cylinder = Factory(MakeNode(CylinderPath));
	if (!TestNotNull(TEXT("Cube A"), CubeA) || !TestNotNull(TEXT("Cube B"), CubeB) || !TestNotNull(TEXT("Cylinder"), Cylinder)) { return false; }
	// Every primitive Builder's CRC serializes its options object, and UObject::Serialize writes that object's name for
	// an archive that neither loads nor saves, so two separately made Builders never match (Builder | Box alike). The
	// contract checked here: a leaf over the same options object is stable, and changes when the mesh, LOD or content does.
	auto LeafCrc = [](const UPCGUtilsDynMeshBuilderFactoryData* From, const UPCGCreatePrimitiveStaticMeshSettings* Options)
	{
		UPCGPrimitiveBuilderFactoryData* Leaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Leaf->Primitive = Options;
		Leaf->Fitting = Cast<UPCGPrimitiveBuilderFactoryData>(From)->Fitting;
		return Leaf->GetOrComputeCrc(true).GetValue();
	};
	UPCGCreatePrimitiveStaticMeshSettings* Options = const_cast<UPCGCreatePrimitiveStaticMeshSettings*>(Primitive(CubeA));
	const uint32 Base = LeafCrc(CubeA, Options);
	TestEqual(TEXT("Same options, same fitting: same CRC"), LeafCrc(CubeA, Options), Base);
	TestEqual(TEXT("The node's own Builder matches a leaf over its options"), CubeA->GetOrComputeCrc(true).GetValue(), Base);
	const FSoftObjectPath CubeMesh = Options->MeshPath;
	Options->MeshPath = FSoftObjectPath(CylinderPath);
	TestNotEqual(TEXT("Another mesh: another CRC"), LeafCrc(CubeA, Options), Base);
	Options->MeshPath = CubeMesh;
	Options->LODIndex = 1;
	TestNotEqual(TEXT("Another LOD: another CRC"), LeafCrc(CubeA, Options), Base);
	Options->LODIndex = 0;
	Options->ContentHash ^= 1u;
	TestNotEqual(TEXT("Changed content (a reimport with new geometry): another CRC"), LeafCrc(CubeA, Options), Base);
	Options->ContentHash ^= 1u;
	TestEqual(TEXT("Restored: the CRC is back"), LeafCrc(CubeA, Options), Base);
	TestEqual(TEXT("The same asset read twice has the same content hash"), Primitive(CubeB)->ContentHash, Options->ContentHash);
	TestNotEqual(TEXT("Another asset has another content hash"), Primitive(Cylinder)->ContentHash, Options->ContentHash);

	// The second read of the cube is the cache's entry: the same shared mesh, and no new entry for it.
	TestTrue(TEXT("Second read hits the brush cache (same cached mesh)"), Primitive(CubeA)->CachedMesh == Primitive(CubeB)->CachedMesh);
	TestTrue(TEXT("... and adds no cache entry for the cube"), FStaticMeshBrushCache::Get().NumBrushEntries() <= EntriesAfterFirst + 1);

	UPCGPrimitiveBuilderFactoryData* OtherLeaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
	OtherLeaf->Fitting = Cast<UPCGPrimitiveBuilderFactoryData>(CubeA)->Fitting;

	// A duplicated leaf loses the unreflected cached read but still realises (re-read on the game thread).
	FPCGUtilsDynMeshBuildResult Result;
	UPCGCreatePrimitiveStaticMeshSettings* Duplicate = DuplicateObject(Primitive(CubeA), GetTransientPackage());
	UPCGPrimitiveBuilderFactoryData* DuplicateLeaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
	DuplicateLeaf->Primitive = Duplicate;
	DuplicateLeaf->Fitting = OtherLeaf->Fitting;
	TestTrue(TEXT("A duplicated leaf realises"), Build(DuplicateLeaf, MakeSeed(FBox(FVector(-10), FVector(10))), Result)
		&& Result.MeshData->GetDynamicMesh()->GetMeshPtr()->TriangleCount() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStaticMeshBuilderValidationTest, "PCGUtils.DynMesh.Builder.StaticMesh.Validation",
	PCGUtilsDynMeshStaticMeshBuilderTests::Flags)
bool FPCGUtilsStaticMeshBuilderValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStaticMeshBuilderTests;
	auto Expect = [this](const FString& Message, UPCGStaticMeshBuilderSettings* Node)
	{
		AddExpectedError(Message, EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(*FString::Printf(TEXT("No Builder after: %s"), *Message), Node->CreateFactory(nullptr));
	};
	{
		UPCGStaticMeshBuilderSettings* Node = NewObject<UPCGStaticMeshBuilderSettings>();
		Expect(TEXT("Builder | Static Mesh: Static Mesh is not set; choose a Static Mesh asset."), Node);
	}
	{
		UPCGStaticMeshBuilderSettings* Node = MakeNode(TEXT("/Game/PCGUtilsTests/DoesNotExist.DoesNotExist"));
		Expect(TEXT("Builder | Static Mesh: Static Mesh '/Game/PCGUtilsTests/DoesNotExist.DoesNotExist' could not be loaded."), Node);
	}
	{
		UPCGStaticMeshBuilderSettings* Node = MakeNode(CubePath);
		Node->LODIndex = 3;
		Expect(TEXT("Builder | Static Mesh: LOD Index is 3, but Static Mesh '/Engine/BasicShapes/Cube.Cube' has 1 LOD(s) (0 to 0)."), Node);
	}
	{
		UPCGStaticMeshBuilderSettings* Node = MakeNode(CubePath);
		Node->LODIndex = -1;
		Expect(TEXT("Builder | Static Mesh: LOD Index is -1; it must be 0 or more."), Node);
	}
	{
		UStaticMesh* Empty = NewObject<UStaticMesh>(GetTransientPackage(), TEXT("PCGUtilsStaticMeshBuilderTestEmpty"));
		UPCGStaticMeshBuilderSettings* Node = NewObject<UPCGStaticMeshBuilderSettings>();
		Node->StaticMesh = Empty;
		Expect(FString::Printf(TEXT("Builder | Static Mesh: Static Mesh '%s' has no render data, so no LOD can be read."), *FSoftObjectPath(Empty).ToString()), Node);
	}
	{
		// The engine plane is open: the Builder is still made, with a warning.
		AddExpectedMessage(TEXT("Builder | Static Mesh: Static Mesh '/Engine/BasicShapes/Plane.Plane' (LOD 0) is not closed"),
			EAutomationExpectedErrorFlags::Contains, 1, false);
		TestNotNull(TEXT("An open mesh still makes a Builder"), MakeNode(PlanePath)->CreateFactory(nullptr));
		UPCGStaticMeshBuilderSettings* Quiet = MakeNode(PlanePath);
		Quiet->bWarnIfNotClosed = false;
		TestNotNull(TEXT("... and without the warning when it is off"), Quiet->CreateFactory(nullptr));
	}
	return true;
}

#endif
