// Copyright Max Harris

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGTextureData.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/Deform/PCGDynMeshDisplace.h"
#include "Engine/Texture2D.h"
#include "Geometry/PCGUtilsTriplanarSampling.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"
#include "Types/PCGUtilsTextureImage.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshDisplaceTests
{
	constexpr EAutomationTestFlags DisplaceTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A flat 100 x 100 grid at Z = 0 facing +Z, 10 x 10 steps, UVs 0..1 across it. */
	UPCGDynamicMeshData* MakeDisplaceGrid()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 10, 10);
		return Data;
	}

	const UE::Geometry::FDynamicMesh3& DisplaceMeshOf(const UPCGData* Data)
	{
		const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		const UPCGDynamicMeshData* Mesh = Selection ? Selection->GetSourceMeshData() : CastChecked<UPCGDynamicMeshData>(Data);
		return *Mesh->GetDynamicMesh()->GetMeshPtr();
	}

	/** A transient BGRA8 texture whose pixel (X, Y) gets Fill(X, Y) in every channel. Linear (sRGB off). */
	UTexture2D* MakeDisplaceTexture(int32 Width, int32 Height, TFunctionRef<uint8(int32, int32)> Fill)
	{
		TArray<FColor> Pixels;
		Pixels.SetNum(Width * Height);
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const uint8 V = Fill(X, Y);
				Pixels[Y * Width + X] = FColor(V, V, V, 255);
			}
		}
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->Source.Init(Width, Height, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->SRGB = false;
		Texture->CompressionNone = true;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->AddressX = TA_Wrap;
		Texture->AddressY = TA_Wrap;
		// Builds the platform data (AssetUtils::ReadTexture needs it to exist even though it reads the source).
		Texture->UpdateResource();
		return Texture;
	}

	UPCGDynMeshDisplaceSettings* MakeDisplaceSettings(UTexture2D* Texture, double Magnitude)
	{
		UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
		Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Asset;
		Settings->TextureAsset = Texture;
		Settings->Magnitude.Constant = Magnitude;
		Settings->bRecomputeNormals = false;
		return Settings;
	}

	struct FDisplaceTestInput
	{
		FName Pin;
		const UPCGData* Data = nullptr;
		TSet<FString> Tags;
	};

	TArray<FPCGTaggedData> RunDisplace(UPCGSettings* Settings, const TArray<FDisplaceTestInput>& Inputs)
	{
		FPCGDataCollection Input;
		for (const FDisplaceTestInput& Entry : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = Entry.Pin;
			Tagged.Data = Entry.Data;
			Tagged.Tags = Entry.Tags;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	/** PCG texture data read back to the CPU from Texture, or null when that cannot be done headless. */
	UPCGTextureData* MakeDisplaceTextureData(UTexture2D* Texture)
	{
		UPCGTextureData* Data = NewObject<UPCGTextureData>();
		bool bInitialized = false;
		for (int32 Attempt = 0; Attempt < 200 && !bInitialized; ++Attempt)
		{
			bInitialized = Data->Initialize(Texture, 0, FTransform::Identity, /*bCreateCPUDuplicateEditorOnly*/ true);
		}
		if (!bInitialized || !Data->IsSuccessfullyInitialized())
		{
			return nullptr;
		}
		for (int32 Attempt = 0; Attempt < 200 && !Data->IsReadbackComplete(); ++Attempt)
		{
			Data->RequestCPUReadback();
		}
		return Data->IsReadbackComplete() && Data->IsValid() ? Data : nullptr;
	}

	/** A Random-mode (Randomize) node moving along the vertex normal between Min and Max; normals left alone. */
	UPCGDynMeshDisplaceSettings* MakeRandomizeSettings(double Min, double Max, int32 Seed)
	{
		UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
		Settings->DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Random;
		Settings->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::VertexNormal;
		Settings->DistanceMin.Constant = Min;
		Settings->DistanceMax.Constant = Max;
		Settings->Seed = Seed;
		Settings->bRecomputeNormals = false;
		return Settings;
	}

	/**
	 * A 100 cm cube made of six separate quads: 24 vertices, every corner split three ways (the layout a hard-edged or
	 * UV-seamed import has). Faces point out.
	 */
	UPCGDynamicMeshData* MakeSplitCube()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->GetMutableDynamicMesh()->EditMesh([](UE::Geometry::FDynamicMesh3& Mesh)
		{
			Mesh.EnableAttributes();
			const double H = 50.0;
			// Each face: outward axis, and two in-plane axes.
			const FVector3d Normals[6] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
			for (const FVector3d& N : Normals)
			{
				const FVector3d U = FMath::Abs(N.Z) > 0.5 ? FVector3d(1, 0, 0) : FVector3d(0, 0, 1);
				const FVector3d V = N.Cross(U);
				const int32 A = Mesh.AppendVertex(N * H - U * H - V * H);
				const int32 B = Mesh.AppendVertex(N * H + U * H - V * H);
				const int32 C = Mesh.AppendVertex(N * H + U * H + V * H);
				const int32 D = Mesh.AppendVertex(N * H - U * H + V * H);
				// Wind so the face points along N (GeometryCore's normal is (C - A) x (B - A)).
				const FVector3d PA = Mesh.GetVertex(A), PB = Mesh.GetVertex(B), PC = Mesh.GetVertex(C);
				if ((PC - PA).Cross(PB - PA).Dot(N) > 0.0)
				{
					Mesh.AppendTriangle(A, B, C);
					Mesh.AppendTriangle(A, C, D);
				}
				else
				{
					Mesh.AppendTriangle(A, C, B);
					Mesh.AppendTriangle(A, D, C);
				}
			}
			UE::Geometry::FMeshNormals::InitializeOverlayToPerVertexNormals(Mesh.Attributes()->PrimaryNormals(), false);
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
		return Data;
	}

	/** Pairs of vertices that start at one position but end up apart (a crack), and how many such pairs there were. */
	int32 CountOpenedSeams(const UE::Geometry::FDynamicMesh3& In, const UE::Geometry::FDynamicMesh3& Out, int32& OutCoincidentPairs)
	{
		OutCoincidentPairs = 0;
		int32 Opened = 0;
		for (const int32 A : In.VertexIndicesItr())
		{
			for (const int32 B : In.VertexIndicesItr())
			{
				if (B <= A || FVector3d::DistSquared(In.GetVertex(A), In.GetVertex(B)) > 1e-12) { continue; }
				++OutCoincidentPairs;
				Opened += FVector3d::DistSquared(Out.GetVertex(A), Out.GetVertex(B)) > 1e-10 ? 1 : 0;
			}
		}
		return Opened;
	}

	int32 CountBoundaryEdges(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0; }
		return Count;
	}

	const FName DisplaceIn = TEXT("In");
	const FName DisplaceTexturePin = TEXT("Texture");
	const FName DisplaceSelectorPin = TEXT("Selector");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceConstantTest, "PCGUtils.DynMesh.Displace.ConstantTextureMovesAlongNormal",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceConstantTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(204); });
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const double Expected = (204.0 / 255.0 - 0.5) * 10.0;
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	UTEST_EQUAL(TEXT("Same vertex count"), Out.VertexCount(), In.VertexCount());
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const FVector3d Delta = Out.GetVertex(VertexID) - In.GetVertex(VertexID);
		Wrong += (FMath::IsNearlyEqual(Delta.Z, Expected, 1e-3) && FMath::IsNearlyZero(Delta.X, 1e-4) && FMath::IsNearlyZero(Delta.Y, 1e-4)) ? 0 : 1;
	}
	TestEqual(FString::Printf(TEXT("Every vertex moved %.4f along +Z"), Expected), Wrong, 0);
	TestEqual(TEXT("Input untouched"), In.GetBounds().Max.Z, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceGradientTest, "PCGUtils.DynMesh.Displace.GradientWithMeshUVs",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceGradientTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	// Pixel X holds X / 255, so a bilinear sample at U is (U * 256 - 0.5) / 255 away from the wrapped edges.
	UTexture2D* Texture = MakeDisplaceTexture(256, 4, [](int32 X, int32) { return uint8(X); });
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 20.0);
	Settings->bAverageCoincidentVertices = false;
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	const UE::Geometry::FDynamicMeshUVOverlay* UVs = In.Attributes()->GetUVLayer(0);
	int32 Checked = 0;
	int32 Wrong = 0;
	TArray<int> Elements;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		Elements.Reset();
		UVs->GetVertexElements(VertexID, Elements);
		if (Elements.Num() != 1) { continue; }
		const double U = UVs->GetElement(Elements[0]).X;
		if (U < 0.01 || U > 0.99) { continue; }
		const double Expected = ((U * 256.0 - 0.5) / 255.0 - 0.5) * 20.0;
		++Checked;
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z - In.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
	}
	TestTrue(TEXT("Interior vertices were checked"), Checked > 50);
	TestEqual(TEXT("Height follows the U gradient"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceTriplanarTest, "PCGUtils.DynMesh.Displace.TriplanarUtility",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceTriplanarTest::RunTest(const FString&)
{
	FPCGUtilsTriplanarParams Params;
	Params.Size = FVector3d(100.0, 100.0, 100.0);
	const FVector3d P(10.0, 20.0, 30.0);
	// The callable reports the UV it was given, so the result names the plane(s) it came from.
	auto Echo = [](const FVector2d& UV) { return FVector4f(UV.X, UV.Y, 1.0f, 0.0f); };
	const FVector2d PlaneX(0.2, -0.3), PlaneY(0.1, -0.3), PlaneZ(0.1, 0.2);

	// Each face of a box samples only its own plane.
	const struct { FVector3d Normal; FVector2d UV; const TCHAR* Name; } Faces[] = {
		{FVector3d(1, 0, 0), PlaneX, TEXT("+X")}, {FVector3d(-1, 0, 0), PlaneX, TEXT("-X")},
		{FVector3d(0, 1, 0), PlaneY, TEXT("+Y")}, {FVector3d(0, -1, 0), PlaneY, TEXT("-Y")},
		{FVector3d(0, 0, 1), PlaneZ, TEXT("+Z")}, {FVector3d(0, 0, -1), PlaneZ, TEXT("-Z")}};
	for (const auto& Face : Faces)
	{
		const FVector4f Sample = PCGUtilsTriplanar::Sample(P, Face.Normal, Params, Echo);
		TestTrue(FString::Printf(TEXT("%s face samples its own plane"), Face.Name),
			FMath::IsNearlyEqual(Sample.X, Face.UV.X, 1e-5) && FMath::IsNearlyEqual(Sample.Y, Face.UV.Y, 1e-5) && FMath::IsNearlyEqual(Sample.Z, 1.0f, 1e-5));
	}

	// At 45 degrees between X and Z the two planes are averaged, whatever the sharpness.
	for (const double Sharpness : {1.0, 4.0, 16.0})
	{
		Params.Sharpness = Sharpness;
		const FVector4f Sample = PCGUtilsTriplanar::Sample(P, FVector3d(1, 0, 1).GetSafeNormal(), Params, Echo);
		TestTrue(FString::Printf(TEXT("45 degrees blends X and Z equally (sharpness %.0f)"), Sharpness),
			FMath::IsNearlyEqual(Sample.X, 0.15f, 1e-5) && FMath::IsNearlyEqual(Sample.Y, -0.05f, 1e-5) && FMath::IsNearlyEqual(Sample.Z, 1.0f, 1e-5));
	}

	// Sharper blends favour the dominant axis more.
	const FVector3d Tilted = FVector3d(1, 0, 2).GetSafeNormal();
	double Soft[3], Sharp[3];
	PCGUtilsTriplanar::ComputeWeights(Tilted, 1.0, Soft);
	PCGUtilsTriplanar::ComputeWeights(Tilted, 8.0, Sharp);
	TestTrue(TEXT("Weights sum to 1"), FMath::IsNearlyEqual(Soft[0] + Soft[1] + Soft[2], 1.0, 1e-9));
	TestTrue(TEXT("Higher sharpness narrows the blend"), Sharp[2] > Soft[2] && Sharp[0] < Soft[0]);
	double Zero[3];
	PCGUtilsTriplanar::ComputeWeights(FVector3d::Zero(), 4.0, Zero);
	TestTrue(TEXT("A zero normal weights each plane a third"), FMath::IsNearlyEqual(Zero[0], 1.0 / 3.0, 1e-9));

	// Planar along Z is plane 2; Offset is added after the division.
	Params.Offset = FVector2d(0.5, 0.25);
	const FVector4f Planar = PCGUtilsTriplanar::SamplePlanar(P, 2, Params, Echo);
	TestTrue(TEXT("Planar Z uses (X, Y) / size + offset"), FMath::IsNearlyEqual(Planar.X, 0.6f, 1e-5) && FMath::IsNearlyEqual(Planar.Y, 0.45f, 1e-5));

	// The image sampler wraps: a 2 x 1 image of 0 and 1 sampled at U = 0 is halfway between the last and first texel.
	FPCGUtilsTextureImage Image;
	Image.Width = 2;
	Image.Height = 1;
	Image.Pixels = {FLinearColor(0, 0, 0, 1), FLinearColor(1, 1, 1, 1)};
	TestTrue(TEXT("Texel centre returns the texel"), FMath::IsNearlyEqual(Image.SampleBilinearWrapped(FVector2d(0.75, 0.5)).R, 1.0f, 1e-5));
	TestTrue(TEXT("U = 0 wraps between the edge texels"), FMath::IsNearlyEqual(Image.SampleBilinearWrapped(FVector2d(0.0, 0.5)).R, 0.5f, 1e-5));
	TestTrue(TEXT("U = 1.75 repeats U = 0.75"), FMath::IsNearlyEqual(Image.SampleBilinearWrapped(FVector2d(1.75, 0.5)).R, 1.0f, 1e-5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceAxisScaleTest, "PCGUtils.DynMesh.Displace.AxisScaleRemovesZ",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceAxisScaleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	Settings->Mapping = EPCGUtilsDynMeshDisplaceMapping::Triplanar;
	Settings->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::FixedDirection;
	Settings->Direction = FVector(1, 1, 1);
	Settings->AxisScale = FVector(1, 1, 0);
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	const double Expected = 0.5 * 10.0 / FMath::Sqrt(3.0);
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const FVector3d Delta = Out.GetVertex(VertexID) - In.GetVertex(VertexID);
		Wrong += (FMath::IsNearlyZero(Delta.Z, 1e-6) && FMath::IsNearlyEqual(Delta.X, Expected, 1e-3) && FMath::IsNearlyEqual(Delta.Y, Expected, 1e-3)) ? 0 : 1;
	}
	TestEqual(TEXT("X and Y moved, Z did not"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceVertexScaleTest, "PCGUtils.DynMesh.Displace.VertexScaleRemap",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceVertexScaleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	FPCGUtilsDynMeshVertexScaleModifier Modifier;
	Modifier.bEnabled = true;
	Modifier.bRemap = true;
	Modifier.InputRange = FVector2D(0.0, 1.0);
	Modifier.OutputRange = FVector2D(0.5, 1.0);
	TestEqual(TEXT("Black maps to 0.5"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 0.0f), 0.5f);
	TestEqual(TEXT("White maps to 1"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 1.0f), 1.0f);
	Modifier.bInvert = true;
	TestEqual(TEXT("Inverted black maps to 1"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 0.0f), 1.0f);
	Modifier.bInvert = false;

	// Grid coloured black where X < 0 and white elsewhere, one colour element per vertex.
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	Grid->GetMutableDynamicMesh()->EditMesh([](UE::Geometry::FDynamicMesh3& Mesh)
	{
		Mesh.Attributes()->EnablePrimaryColors();
		UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
		Colors->ClearElements();
		TArray<int32> Element;
		Element.Init(INDEX_NONE, Mesh.MaxVertexID());
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const float V = Mesh.GetVertex(VertexID).X < -0.01 ? 0.0f : 1.0f;
			Element[VertexID] = Colors->AppendElement(FVector4f(V, V, V, 1.0f));
		}
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const UE::Geometry::FIndex3i T = Mesh.GetTriangle(TriangleID);
			Colors->SetTriangle(TriangleID, UE::Geometry::FIndex3i(Element[T.A], Element[T.B], Element[T.C]));
		}
	});

	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	Settings->bAverageCoincidentVertices = false;
	Settings->VertexScale = Modifier;
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const double Expected = In.GetVertex(VertexID).X < -0.01 ? 2.5 : 5.0;
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("Black vertices move 0.5x (2.5), white 1x (5)"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceSelectionTest, "PCGUtils.DynMesh.Displace.SelectionMovesOnlySelected",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	UE::Geometry::FGeometrySelection Selection;
	Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Vertex, UE::Geometry::EGeometryTopologyType::Triangle);
	TSet<int32> Selected;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		if (In.GetVertex(VertexID).X > 10.0)
		{
			Selected.Add(VertexID);
			Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshVertex(VertexID).Encoded());
		}
	}
	UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
	SelectionData->Initialize(Grid, MoveTemp(Selection));

	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, SelectionData}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const double Expected = Selected.Contains(VertexID) ? 5.0 : 0.0;
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
	}
	TestTrue(TEXT("Some vertices were selected"), Selected.Num() > 0 && Selected.Num() < In.VertexCount());
	TestEqual(TEXT("Selected vertices moved 5, the rest stayed"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceDataMagnitudeTest, "PCGUtils.DynMesh.Displace.DataMagnitude",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceDataMagnitudeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	Settings->Magnitude.Input = EPCGUtilsInputValueType::Attribute;

	UPCGDynamicMeshData* WithAttribute = MakeDisplaceGrid();
	FPCGMetadataDomain* Domain = WithAttribute->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<double>* Attribute = Domain->FindOrCreateAttribute<double>(TEXT("DisplaceMagnitude"), 0.0, false, false, true);
	Domain->AddEntry();
	Attribute->SetValue(PCGFirstEntryKey, 30.0);

	TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, WithAttribute}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	TestTrue(TEXT("@Data magnitude 30 moves 15"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[0].Data).GetBounds().Max.Z, 15.0, 1e-3));

	AddExpectedError(TEXT("DisplaceMagnitude"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Outputs = RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}});
	TestEqual(TEXT("A mesh without the attribute is skipped"), Outputs.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceTexturePinTest, "PCGUtils.DynMesh.Displace.TexturePin",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceTexturePinTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
	Settings->Magnitude.Constant = 10.0;

	// Pin order: the mutated mesh, then the texture, then the optional Selector (override pins follow).
	TArray<FName> Labels;
	for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties()) { if (Pin.Label != PCGPinConstants::DefaultParamsLabel) { Labels.Add(Pin.Label); } }
	TestTrue(FString::Printf(TEXT("Pin mode pins are In, Texture, Selector (got %s)"), *FString::JoinBy(Labels, TEXT(", "), [](FName N) { return N.ToString(); })),
		Labels.Num() >= 3 && TArray<FName>(Labels.GetData(), 3) == TArray<FName>{DisplaceIn, DisplaceTexturePin, DisplaceSelectorPin});
	Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Asset;
	Labels.Reset();
	for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties()) { if (Pin.Label != PCGPinConstants::DefaultParamsLabel) { Labels.Add(Pin.Label); } }
	TestTrue(FString::Printf(TEXT("Asset mode has no Texture pin (got %s)"), *FString::JoinBy(Labels, TEXT(", "), [](FName N) { return N.ToString(); })),
		Labels.Num() >= 2 && TArray<FName>(Labels.GetData(), 2) == TArray<FName>{DisplaceIn, DisplaceSelectorPin} && !Labels.Contains(DisplaceTexturePin));
	Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Pin;

	AddExpectedError(TEXT("the Texture pin has no data"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("No texture on the pin: no output"), RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}}).Num(), 0);

	AddExpectedError(TEXT("not set"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Asset;
	TestEqual(TEXT("No texture asset: no output"), RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}}).Num(), 0);
	Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Pin;

	if (!FApp::CanEverRender())
	{
		// Under -nullrhi PCG's texture readback falls through to the GPU path and logs an error, so PCG texture
		// data cannot be built here. The asset path exercises the same sampler.
		AddInfo(TEXT("No renderer (-nullrhi): pin sampling, pairing and the texture count check were not run."));
		return true;
	}
	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGTextureData* TextureData = MakeDisplaceTextureData(Texture);
	UPCGTextureData* OtherData = TextureData ? MakeDisplaceTextureData(MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(0); })) : nullptr;
	if (!TextureData || !OtherData)
	{
		AddWarning(TEXT("PCG texture data could not be read back headless here; pin sampling and the count check were not run (the asset path covers sampling)."));
		return true;
	}

	TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}, {DisplaceIn, MakeDisplaceGrid()}, {DisplaceTexturePin, TextureData}});
	UTEST_EQUAL(TEXT("One texture displaces both meshes"), Outputs.Num(), 2);
	TestTrue(TEXT("Mesh 0 moved 5"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[0].Data).GetBounds().Max.Z, 5.0, 1e-3));
	TestTrue(TEXT("Mesh 1 moved 5"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[1].Data).GetBounds().Max.Z, 5.0, 1e-3));

	Outputs = RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}, {DisplaceIn, MakeDisplaceGrid()},
		{DisplaceTexturePin, TextureData}, {DisplaceTexturePin, OtherData}});
	UTEST_EQUAL(TEXT("Two textures pair with two meshes"), Outputs.Num(), 2);
	TestTrue(TEXT("Mesh 0 used white (+5)"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[0].Data).GetBounds().Max.Z, 5.0, 1e-3));
	TestTrue(TEXT("Mesh 1 used black (-5)"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[1].Data).GetBounds().Min.Z, -5.0, 1e-3));

	AddExpectedError(TEXT("the Texture pin has 2 textures but the In pin has 3 meshes"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Outputs = RunDisplace(Settings, {{DisplaceIn, MakeDisplaceGrid()}, {DisplaceIn, MakeDisplaceGrid()}, {DisplaceIn, MakeDisplaceGrid()},
		{DisplaceTexturePin, TextureData}, {DisplaceTexturePin, OtherData}});
	TestEqual(TEXT("Count mismatch: no output"), Outputs.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplaceMetadataTest, "PCGUtils.DynMesh.Displace.KeepsMetadataAndTags",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshDisplaceMetadataTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	FPCGMetadataDomain* Domain = Grid->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = Domain->FindOrCreateAttribute<int32>(TEXT("HoleIndex"), 0, false, false, true);
	Domain->AddEntry();
	Attribute->SetValue(PCGFirstEntryKey, 7);

	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	UPCGDynMeshDisplaceSettings* Settings = MakeDisplaceSettings(Texture, 10.0);
	const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid, {TEXT("Green")}}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	TestTrue(TEXT("Tag kept"), Outputs[0].Tags.Contains(TEXT("Green")));
	const UPCGMetadata* Metadata = Outputs[0].Data->ConstMetadata();
	const FPCGMetadataAttribute<int32>* Kept = Metadata
		? Metadata->GetConstTypedAttribute<int32>(FPCGAttributeIdentifier(TEXT("HoleIndex"), PCGMetadataDomainID::Data)) : nullptr;
	TestTrue(TEXT("@Data attribute kept"), Kept && Kept->GetValueFromItemKey(PCGFirstEntryKey) == 7);
	TestTrue(TEXT("Output is a new mesh, not the input"), Outputs[0].Data != Grid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeDeterministicTest, "PCGUtils.DynMesh.Displace.Random.DeterministicPerSeed",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeDeterministicTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);

	auto Run = [&](UPCGDynMeshDisplaceSettings* Settings) -> TArray<FVector3d>
	{
		TArray<FVector3d> Deltas;
		const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Grid}});
		if (Outputs.Num() != 1) { return Deltas; }
		const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
		for (const int32 VertexID : In.VertexIndicesItr()) { Deltas.Add(Out.GetVertex(VertexID) - In.GetVertex(VertexID)); }
		return Deltas;
	};

	// Vertex Normal: one distance between Distance Min and Max along +Z.
	const TArray<FVector3d> First = Run(MakeRandomizeSettings(-10.0, 10.0, 7));
	const TArray<FVector3d> Again = Run(MakeRandomizeSettings(-10.0, 10.0, 7));
	const TArray<FVector3d> Other = Run(MakeRandomizeSettings(-10.0, 10.0, 8));
	UTEST_EQUAL(TEXT("Every vertex came out"), First.Num(), In.VertexCount());
	UTEST_EQUAL(TEXT("Second run, same count"), Again.Num(), First.Num());
	UTEST_EQUAL(TEXT("Other seed, same count"), Other.Num(), First.Num());
	int32 Different = 0, DifferentSeed = 0, Up = 0, Down = 0, Sideways = 0, OutOfRange = 0;
	for (int32 Index = 0; Index < First.Num(); ++Index)
	{
		Different += First[Index] == Again[Index] ? 0 : 1;
		DifferentSeed += FVector3d::DistSquared(First[Index], Other[Index]) > 1e-8 ? 1 : 0;
		Up += First[Index].Z > 1e-6 ? 1 : 0;
		Down += First[Index].Z < -1e-6 ? 1 : 0;
		Sideways += (FMath::Abs(First[Index].X) > 1e-6 || FMath::Abs(First[Index].Y) > 1e-6) ? 1 : 0;
		OutOfRange += FMath::Abs(First[Index].Z) > 10.0 + 1e-6 ? 1 : 0;
	}
	TestEqual(TEXT("The same seed gives bit-identical positions"), Different, 0);
	TestTrue(FString::Printf(TEXT("Another seed moves almost every vertex differently (%d of %d)"), DifferentSeed, First.Num()), DifferentSeed > First.Num() * 9 / 10);
	TestTrue(FString::Printf(TEXT("-10..10: vertices move both ways along the normal (up %d, down %d)"), Up, Down), Up > 20 && Down > 20);
	TestEqual(TEXT("Vertex Normal: no sideways movement on a flat grid"), Sideways, 0);
	TestEqual(TEXT("No vertex leaves the Distance range"), OutOfRange, 0);

	// Min = Max: every vertex moves exactly that far.
	const TArray<FVector3d> Fixed = Run(MakeRandomizeSettings(4.0, 4.0, 7));
	int32 NotFour = 0;
	for (const FVector3d& Delta : Fixed) { NotFour += FMath::IsNearlyEqual(Delta.Z, 4.0, 1e-6) ? 0 : 1; }
	TestEqual(TEXT("Distance Min = Max = 4: every vertex moves exactly +4"), NotFour, 0);

	// Per Axis: each axis within its own range, matching Transform Bones' draw (one stream, X then Y then Z).
	UPCGDynMeshDisplaceSettings* PerAxis = MakeRandomizeSettings(0.0, 0.0, 7);
	PerAxis->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::PerAxis;
	PerAxis->OffsetMin.Constant = FVector(-1.0, 2.0, -3.0);
	PerAxis->OffsetMax.Constant = FVector(1.0, 4.0, -3.0);
	const TArray<FVector3d> AxisDeltas = Run(PerAxis);
	UTEST_EQUAL(TEXT("Per Axis: every vertex came out"), AxisDeltas.Num(), In.VertexCount());
	int32 Outside = 0, StreamMismatch = 0, Index = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const FVector3d& D = AxisDeltas[Index++];
		Outside += (D.X < -1.0 - 1e-6 || D.X > 1.0 + 1e-6 || D.Y < 2.0 - 1e-6 || D.Y > 4.0 + 1e-6 || !FMath::IsNearlyEqual(D.Z, -3.0, 1e-6)) ? 1 : 0;
		const FRandomStream Random = PCGUtilsDynMeshRandomDisplace::MakeStream(7, In.GetVertex(VertexID));
		const FVector3d Expected(Random.FRandRange(-1.0, 1.0), Random.FRandRange(2.0, 4.0), Random.FRandRange(-3.0, -3.0));
		StreamMismatch += D.Equals(Expected, 1e-9) ? 0 : 1;
	}
	TestEqual(TEXT("Per Axis: every axis stays within its Offset Min..Max"), Outside, 0);
	TestEqual(TEXT("Per Axis: X, Y, Z drawn in order from the vertex's stream (Seed, rest position)"), StreamMismatch, 0);
	TestTrue(TEXT("Seed is shown in Random mode"), PerAxis->UseSeed());
	TestFalse(TEXT("Seed is hidden in Texture mode"), NewObject<UPCGDynMeshDisplaceSettings>()->UseSeed());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeSelectionTest, "PCGUtils.DynMesh.Displace.Random.SelectionLimitsEffect",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynamicMeshData* Grid = MakeDisplaceGrid();
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Grid);
	UE::Geometry::FGeometrySelection Selection;
	Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Vertex, UE::Geometry::EGeometryTopologyType::Triangle);
	TSet<int32> Selected;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		if (In.GetVertex(VertexID).X > 10.0)
		{
			Selected.Add(VertexID);
			Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshVertex(VertexID).Encoded());
		}
	}
	UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
	SelectionData->Initialize(Grid, MoveTemp(Selection));

	const TArray<FPCGTaggedData> Outputs = RunDisplace(MakeRandomizeSettings(5.0, 10.0, 3), {{DisplaceIn, SelectionData}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
	int32 UnselectedMoved = 0, SelectedStill = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const double Moved = FVector3d::Dist(Out.GetVertex(VertexID), In.GetVertex(VertexID));
		if (Selected.Contains(VertexID)) { SelectedStill += Moved < 5.0 - 1e-6 ? 1 : 0; }
		else { UnselectedMoved += Moved > 0.0 ? 1 : 0; }
	}
	TestTrue(TEXT("Some but not all vertices were selected"), Selected.Num() > 0 && Selected.Num() < In.VertexCount());
	TestEqual(TEXT("Unselected vertices did not move"), UnselectedMoved, 0);
	TestEqual(TEXT("Every selected vertex moved at least Distance Min (5)"), SelectedStill, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeSeamsTest, "PCGUtils.DynMesh.Displace.Random.SplitCubeStaysClosed",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeSeamsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	UPCGDynamicMeshData* Cube = MakeSplitCube();
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Cube);
	UTEST_EQUAL(TEXT("The split cube has 24 vertices"), In.VertexCount(), 24);

	struct FVariant { const TCHAR* Name; EPCGUtilsDynMeshDisplaceDirection Direction; bool bAverage; bool bLimit; };
	const FVariant Variants[] = {
		// Split corners have three different normals; averaging coincident offsets keeps them together.
		{ TEXT("Vertex Normal, averaging on"), EPCGUtilsDynMeshDisplaceDirection::VertexNormal, true, false },
		// The stream is seeded by the position, so coincident vertices draw the same offset even with averaging off.
		{ TEXT("Per Axis, averaging off"), EPCGUtilsDynMeshDisplaceDirection::PerAxis, false, false },
		{ TEXT("Fixed Direction, averaging off"), EPCGUtilsDynMeshDisplaceDirection::FixedDirection, false, false },
		// The cap is shared by vertices at one position, so a limited offset is still the same at each split copy.
		{ TEXT("Per Axis, averaging off, limited"), EPCGUtilsDynMeshDisplaceDirection::PerAxis, false, true },
	};
	for (const FVariant& Variant : Variants)
	{
		UPCGDynMeshDisplaceSettings* Settings = MakeRandomizeSettings(-10.0, 10.0, 11);
		Settings->DirectionMode = Variant.Direction;
		Settings->OffsetMin.Constant = FVector(-10.0);
		Settings->OffsetMax.Constant = FVector(10.0);
		Settings->bAverageCoincidentVertices = Variant.bAverage;
		Settings->bLimitToTriangleSize = Variant.bLimit;
		Settings->bRecomputeNormals = true;
		const TArray<FPCGTaggedData> Outputs = RunDisplace(Settings, {{DisplaceIn, Cube}});
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), Variant.Name), Outputs.Num(), 1)) { continue; }
		const UE::Geometry::FDynamicMesh3& Out = DisplaceMeshOf(Outputs[0].Data);
		int32 Pairs = 0;
		const int32 Opened = CountOpenedSeams(In, Out, Pairs);
		TestEqual(FString::Printf(TEXT("%s: 8 corners x 3 split pairs coincide before"), Variant.Name), Pairs, 24);
		TestEqual(FString::Printf(TEXT("%s: no split corner opens"), Variant.Name), Opened, 0);
		TestTrue(FString::Printf(TEXT("%s: the corners did move"), Variant.Name), !Out.GetBounds().Max.Equals(In.GetBounds().Max, 1e-3));
	}

	// A welded Builder box (shared corners, split UV/normal overlays) keeps its topology closed.
	UPCGDynamicMeshData* Box = NewObject<UPCGDynamicMeshData>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Box->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
		FTransform::Identity, 100.0f, 100.0f, 100.0f, 3, 3, 3);
	const int32 BoundaryBefore = CountBoundaryEdges(DisplaceMeshOf(Box));
	const TArray<FPCGTaggedData> BoxOut = RunDisplace(MakeRandomizeSettings(-5.0, 5.0, 11), {{DisplaceIn, Box}});
	UTEST_EQUAL(TEXT("Box: one output"), BoxOut.Num(), 1);
	TestEqual(TEXT("Box: no open edge appears"), CountBoundaryEdges(DisplaceMeshOf(BoxOut[0].Data)), BoundaryBefore);
	int32 BoxPairs = 0;
	TestEqual(TEXT("Box: coincident vertices stay together"), CountOpenedSeams(DisplaceMeshOf(Box), DisplaceMeshOf(BoxOut[0].Data), BoxPairs), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeLimitTest, "PCGUtils.DynMesh.Displace.Random.LimitToTriangleSizeStopsFolds",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeLimitTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	// A dense plane: 100 x 100 in 40 x 40 steps, so edges are 2.5 long and the range (+-20 per axis) is 8x that.
	UPCGDynamicMeshData* Plane = NewObject<UPCGDynamicMeshData>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Plane->GetMutableDynamicMesh(),
		FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 40, 40);
	const UE::Geometry::FDynamicMesh3& In = DisplaceMeshOf(Plane);

	auto Make = [](bool bLimit)
	{
		UPCGDynMeshDisplaceSettings* Settings = MakeRandomizeSettings(0.0, 0.0, 5);
		Settings->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::PerAxis;
		Settings->OffsetMin.Constant = FVector(-20.0);
		Settings->OffsetMax.Constant = FVector(20.0);
		Settings->bLimitToTriangleSize = bLimit;
		return Settings;
	};
	auto CountFlipped = [&In](const UE::Geometry::FDynamicMesh3& Out, int32& OutDegenerate)
	{
		int32 Flipped = 0;
		OutDegenerate = 0;
		for (const int32 TriangleID : In.TriangleIndicesItr())
		{
			const FVector3d Before = In.GetTriNormal(TriangleID);
			UE::Geometry::FIndex3i Tri = Out.GetTriangle(TriangleID);
			const FVector3d A = Out.GetVertex(Tri.A), B = Out.GetVertex(Tri.B), C = Out.GetVertex(Tri.C);
			// GeometryCore's (unnormalized) triangle normal, so a collapse shows as zero.
			const FVector3d After = (C - A).Cross(B - A);
			OutDegenerate += After.Length() < 1e-9 ? 1 : 0;
			Flipped += After.Dot(Before) <= 0.0 ? 1 : 0;
		}
		return Flipped;
	};

	const TArray<FPCGTaggedData> RawOut = RunDisplace(Make(false), {{DisplaceIn, Plane}});
	const TArray<FPCGTaggedData> LimitedOut = RunDisplace(Make(true), {{DisplaceIn, Plane}});
	UTEST_EQUAL(TEXT("Raw: one output"), RawOut.Num(), 1);
	UTEST_EQUAL(TEXT("Limited: one output"), LimitedOut.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Raw = DisplaceMeshOf(RawOut[0].Data);
	const UE::Geometry::FDynamicMesh3& Limited = DisplaceMeshOf(LimitedOut[0].Data);

	int32 RawDegenerate = 0, LimitedDegenerate = 0;
	const int32 RawFlipped = CountFlipped(Raw, RawDegenerate);
	const int32 LimitedFlipped = CountFlipped(Limited, LimitedDegenerate);
	TestTrue(FString::Printf(TEXT("Limit off: the raw range folds triangles (%d flipped)"), RawFlipped), RawFlipped > 0);
	TestEqual(TEXT("Limit on: no triangle flips"), LimitedFlipped, 0);
	TestEqual(TEXT("Limit on: no triangle collapses"), LimitedDegenerate, 0);

	// Off is the raw range: exactly the stream's offsets, some far longer than any cap could allow.
	TArray<double> Caps;
	PCGUtilsDynMeshRandomDisplace::ComputeOffsetCaps(In, 0.45, Caps);
	int32 RawMismatch = 0, RawLong = 0, LimitedLong = 0, LimitedMoved = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		const FRandomStream Random = PCGUtilsDynMeshRandomDisplace::MakeStream(5, In.GetVertex(VertexID));
		const FVector3d Expected(Random.FRandRange(-20.0, 20.0), Random.FRandRange(-20.0, 20.0), Random.FRandRange(-20.0, 20.0));
		const FVector3d RawDelta = Raw.GetVertex(VertexID) - In.GetVertex(VertexID);
		const FVector3d LimitedDelta = Limited.GetVertex(VertexID) - In.GetVertex(VertexID);
		RawMismatch += RawDelta.Equals(Expected, 1e-9) ? 0 : 1;
		RawLong += RawDelta.Length() > 2.5 ? 1 : 0;
		// The cap: 0.45 of the smallest altitude of the vertex's triangles (about 0.8 on this grid).
		LimitedLong += LimitedDelta.Length() > Caps[VertexID] + 1e-9 ? 1 : 0;
		LimitedLong += Caps[VertexID] > 2.0 ? 1 : 0;
		LimitedMoved += LimitedDelta.Length() > 0.1 ? 1 : 0;
		// The direction is kept: the limited offset is the raw offset, shortened.
		if (LimitedDelta.Length() > 1e-6 && LimitedDelta.GetSafeNormal().Dot(Expected.GetSafeNormal()) < 1.0 - 1e-6) { ++RawMismatch; }
	}
	TestEqual(TEXT("Limit off: offsets are the raw Offset Min..Max draws; limit on keeps their directions"), RawMismatch, 0);
	TestTrue(TEXT("Limit off: many vertices move further than an edge"), RawLong > In.VertexCount() / 2);
	TestEqual(TEXT("Limit on: no vertex moves past 0.45 of its smallest altitude"), LimitedLong, 0);
	TestTrue(TEXT("Limit on: vertices still move"), LimitedMoved > In.VertexCount() / 2);

	UPCGDynMeshDisplaceSettings* BadFraction = Make(true);
	BadFraction->LimitFraction = 0.0;
	AddExpectedError(TEXT("Limit Fraction is 0; it must be above 0 while Limit To Triangle Size is on."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Limit Fraction 0: no output"), RunDisplace(BadFraction, {{DisplaceIn, Plane}}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeTextureDefaultTest, "PCGUtils.DynMesh.Displace.Random.TextureModeIsDefaultAndLegacy",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeTextureDefaultTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	TestEqual(TEXT("A new node is Texture"), NewObject<UPCGDynMeshDisplaceSettings>()->DisplaceSource, EPCGUtilsDynMeshDisplaceSource::Texture);
	TestEqual(TEXT("The class default is Texture"), GetDefault<UPCGDynMeshDisplaceSettings>()->DisplaceSource, EPCGUtilsDynMeshDisplaceSource::Texture);
	TestEqual(TEXT("Texture keeps its title"), NewObject<UPCGDynMeshDisplaceSettings>()->GetDefaultNodeTitle().ToString(), FString(TEXT("DynMesh | Displace")));
	TestEqual(TEXT("Texture is enum value 0 (what a missing saved value reads as)"), static_cast<int32>(EPCGUtilsDynMeshDisplaceSource::Texture), 0);
	TestEqual(TEXT("Direction values saved before Per Axis keep their numbers (Fixed Direction = 1)"),
		static_cast<int32>(EPCGUtilsDynMeshDisplaceDirection::FixedDirection), 1);
	TestFalse(TEXT("Limit To Triangle Size is off by default"), NewObject<UPCGDynMeshDisplaceSettings>()->bLimitToTriangleSize);

	// An old node: saved with no Source property (delta serialization skips defaults, and nodes saved before it existed
	// have no tag at all). It loads as Texture and keeps its other settings.
	UPCGDynMeshDisplaceSettings* Old = NewObject<UPCGDynMeshDisplaceSettings>();
	Old->Mapping = EPCGUtilsDynMeshDisplaceMapping::Triplanar;
	Old->Magnitude.Constant = 33.0;
	TArray<uint8> Bytes;
	{
		FObjectWriter Writer(Old, Bytes);
	}
	UPCGDynMeshDisplaceSettings* Loaded = NewObject<UPCGDynMeshDisplaceSettings>();
	{
		FObjectReader Reader(Loaded, Bytes);
	}
	TestEqual(TEXT("Old node loads as Texture"), Loaded->DisplaceSource, EPCGUtilsDynMeshDisplaceSource::Texture);
	TestEqual(TEXT("Old node keeps its Mapping"), Loaded->Mapping, EPCGUtilsDynMeshDisplaceMapping::Triplanar);
	TestTrue(TEXT("Old node keeps its Magnitude"), FMath::IsNearlyEqual(Loaded->Magnitude.Constant, 33.0));

	// And the property is really saved when set, so the result above comes from its absence.
	UPCGDynMeshDisplaceSettings* RandomNode = MakeRandomizeSettings(-3.0, 7.0, 1);
	Bytes.Reset();
	{
		FObjectWriter Writer(RandomNode, Bytes);
	}
	UPCGDynMeshDisplaceSettings* RandomLoaded = NewObject<UPCGDynMeshDisplaceSettings>();
	{
		FObjectReader Reader(RandomLoaded, Bytes);
	}
	TestEqual(TEXT("A Randomize node round-trips as Random"), RandomLoaded->DisplaceSource, EPCGUtilsDynMeshDisplaceSource::Random);
	TestTrue(TEXT("A Randomize node round-trips its range"), FMath::IsNearlyEqual(RandomLoaded->DistanceMin.Constant, -3.0) && FMath::IsNearlyEqual(RandomLoaded->DistanceMax.Constant, 7.0));

	// Texture mode still needs and reads its texture: the same constant-texture run as before gives the same heights.
	UTexture2D* Texture = MakeDisplaceTexture(4, 4, [](int32, int32) { return uint8(255); });
	const TArray<FPCGTaggedData> Outputs = RunDisplace(MakeDisplaceSettings(Texture, 10.0), {{DisplaceIn, MakeDisplaceGrid()}});
	UTEST_EQUAL(TEXT("Texture run: one output"), Outputs.Num(), 1);
	TestTrue(TEXT("Texture mode: white moves +5"), FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[0].Data).GetBounds().Max.Z, 5.0, 1e-3)
		&& FMath::IsNearlyEqual(DisplaceMeshOf(Outputs[0].Data).GetBounds().Min.Z, 5.0, 1e-3));

	// Random mode drops the Texture pin; Texture mode still has it.
	auto Labels = [](const UPCGSettings* Settings)
	{
		TArray<FName> Result;
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties()) { Result.Add(Pin.Label); }
		return Result;
	};
	TestTrue(TEXT("Texture mode has the Texture pin"), Labels(NewObject<UPCGDynMeshDisplaceSettings>()).Contains(DisplaceTexturePin));
	TestFalse(TEXT("Random mode has no Texture pin"), Labels(MakeRandomizeSettings(-1.0, 1.0, 1)).Contains(DisplaceTexturePin));
	TestFalse(TEXT("Texture mode refuses Builders"), NewObject<UPCGDynMeshDisplaceSettings>()->SupportsDeferredBuilderProcessing());
	TestTrue(TEXT("Random mode takes Builders"), MakeRandomizeSettings(-1.0, 1.0, 1)->SupportsDeferredBuilderProcessing());
	UPCGDynMeshDisplaceSettings* DataRange = MakeRandomizeSettings(-1.0, 1.0, 1);
	DataRange->DistanceMax.Input = EPCGUtilsInputValueType::Attribute;
	TestFalse(TEXT("Random mode with an @Data Distance Max refuses Builders"), DataRange->SupportsDeferredBuilderProcessing());

	// Per Axis is Random-only, and says so.
	UPCGDynMeshDisplaceSettings* PerAxisTexture = MakeDisplaceSettings(Texture, 10.0);
	PerAxisTexture->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::PerAxis;
	AddExpectedError(TEXT("Direction Mode is Per Axis, which needs Source Random; with Source Texture use Vertex Normal or Fixed Direction."),
		EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Per Axis with Source Texture: no output"), RunDisplace(PerAxisTexture, {{DisplaceIn, MakeDisplaceGrid()}}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizePaletteTest, "PCGUtils.DynMesh.Displace.Random.PaletteEntries",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizePaletteTest::RunTest(const FString&)
{
	UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
	const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
	if (!TestEqual(TEXT("Two palette entries"), Presets.Num(), 2)) { return false; }
	TestTrue(TEXT("Only the entries are exposed"), Settings->OnlyExposePreconfiguredSettings());
	const TCHAR* Labels[] = { TEXT("DynMesh | Displace"), TEXT("DynMesh | Randomize") };
	const EPCGUtilsDynMeshDisplaceSource Sources[] = { EPCGUtilsDynMeshDisplaceSource::Texture, EPCGUtilsDynMeshDisplaceSource::Random };
	const EPCGUtilsDynMeshDisplaceDirection Directions[] = { EPCGUtilsDynMeshDisplaceDirection::VertexNormal, EPCGUtilsDynMeshDisplaceDirection::PerAxis };
	for (int32 Index = 0; Index < 2; ++Index)
	{
		TestEqual(FString::Printf(TEXT("Entry %d label"), Index), Presets[Index].Label.ToString(), FString(Labels[Index]));
		UPCGDynMeshDisplaceSettings* Placed = NewObject<UPCGDynMeshDisplaceSettings>();
		Placed->ApplyPreconfiguredSettings(Presets[Index]);
		TestEqual(FString::Printf(TEXT("Entry %d sets Source"), Index), Placed->DisplaceSource, Sources[Index]);
		TestEqual(FString::Printf(TEXT("Entry %d sets Direction Mode"), Index), Placed->DirectionMode, Directions[Index]);
		TestEqual(FString::Printf(TEXT("Entry %d: the placed node is titled as the entry"), Index), Placed->GetDefaultNodeTitle().ToString(), FString(Labels[Index]));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshRandomizeBuilderParityTest, "PCGUtils.DynMesh.Displace.Random.BuilderParity",
	PCGUtilsDynMeshDisplaceTests::DisplaceTestFlags)
bool FPCGUtilsDynMeshRandomizeBuilderParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshDisplaceTests;
	using namespace PCGUtilsDynMeshBuilderParity;
	UPCGBoxBuilderSettings* BoxSettings = NewObject<UPCGBoxBuilderSettings>();
	const UPCGUtilsDynMeshBuilderFactoryData* Box = Cast<UPCGUtilsDynMeshBuilderFactoryData>(BoxSettings->CreateFactory(nullptr));
	if (!TestNotNull(TEXT("A Box Builder"), Box)) { return false; }

	for (const EPCGUtilsDynMeshDisplaceDirection Direction : { EPCGUtilsDynMeshDisplaceDirection::VertexNormal, EPCGUtilsDynMeshDisplaceDirection::PerAxis })
	{
		for (const bool bLimit : { false, true })
		{
			UPCGDynMeshDisplaceSettings* Settings = MakeRandomizeSettings(-4.0, 4.0, 21);
			Settings->DirectionMode = Direction;
			Settings->OffsetMin.Constant = FVector(-4.0);
			Settings->OffsetMax.Constant = FVector(4.0);
			Settings->bLimitToTriangleSize = bLimit;
			Settings->bRecomputeNormals = true;
			FStep Step;
			Step.Settings = Settings;
			const FReport Report = Run(Box, { Step });
			TestTrue(FString::Printf(TEXT("Direction %d, limit %d: Builder chain equals the realised mesh (%s)"),
				static_cast<int32>(Direction), bLimit ? 1 : 0, *Report.Summary()), Report.Matches() && !Report.BothEmpty());
		}
	}

	// The context seed is part of a decorator's identity (it folds in the PCG component's seed).
	FPCGUtilsDynMeshDisplaceOperation A, B;
	A.Seed = 1;
	B.Seed = 2;
	FArchiveCrc32 CrcA, CrcB;
	A.AddToConfigCrc(CrcA);
	B.AddToConfigCrc(CrcB);
	TestNotEqual(TEXT("Different context seeds give different decorator identities"), CrcA.GetCrc(), CrcB.GetCrc());
	return true;
}

#endif
