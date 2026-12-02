// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Components/SplineComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PCGDynMeshExtrudeAlongPath.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Geometry/PCGUtilsDynMeshPathSweep.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshExtrudeAlongPathTests
{
	constexpr EAutomationTestFlags ExtrudeAlongPathTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** Writes one @Data value. bAddEntry on the first attribute written to a data object only. */
	template <typename T>
	void SetExtrudeDataValue(UPCGData* Data, FName Name, const T& Value, bool bAddEntry = true)
	{
		FPCGMetadataDomain* Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		FPCGMetadataAttribute<T>* Attribute = Domain->FindOrCreateAttribute<T>(Name, T{}, false, false, true);
		if (bAddEntry)
		{
			Domain->AddEntry();
		}
		Attribute->SetValue(PCGFirstEntryKey, Value);
	}

	UPCGPointArrayData* MakePoints(const TArray<FVector>& Positions, const TArray<FVector>& Scales = {})
	{
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Positions.Num());
		TPCGValueRange<FTransform> Transforms = Data->GetTransformValueRange();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Transforms[Index] = FTransform(FQuat::Identity, Positions[Index], Scales.IsValidIndex(Index) ? Scales[Index] : FVector::OneVector);
		}
		return Data;
	}

	/** A square profile, side 100, in the YZ plane. */
	UPCGPointArrayData* MakeSquareProfile()
	{
		return MakePoints({FVector(0, -50, -50), FVector(0, 50, -50), FVector(0, 50, 50), FVector(0, -50, 50)});
	}

	UPCGPrimitiveBuilderFactoryData* MakeBoxBuilder(int32 StepsX = 0)
	{
		UPCGCreatePrimitiveBoxSettings* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		Box->StepsX = StepsX;
		UPCGPrimitiveBuilderFactoryData* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Box;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	UPCGPrimitiveBuilderFactoryData* MakeConeBuilder()
	{
		UPCGCreatePrimitiveConeSettings* Cone = NewObject<UPCGCreatePrimitiveConeSettings>();
		UPCGPrimitiveBuilderFactoryData* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Cone;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	UPCGDynMeshExtrudeAlongPathSettings* MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource Source)
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = NewObject<UPCGDynMeshExtrudeAlongPathSettings>();
		Settings->Source = Source;
		Settings->bConvertWorldToActorLocal = false;
		return Settings;
	}

	FPCGDataCollection RunExtrude(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Inputs, const TArray<FString>& Tags = {})
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Pair : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = Pair.Value;
			Tagged.Pin = Pair.Key;
			if (Pair.Key == PCGDynMeshExtrudeAlongPathConstants::PathsPin)
			{
				Tagged.Tags.Append(Tags);
			}
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	const UE::Geometry::FDynamicMesh3* FirstMesh(const FPCGDataCollection& Output)
	{
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (Tagged.Pin == PCGPinConstants::DefaultOutputLabel)
			{
				if (const UPCGDynamicMeshData* Data = Cast<UPCGDynamicMeshData>(Tagged.Data))
				{
					return Data->GetDynamicMesh()->GetMeshPtr();
				}
			}
		}
		return nullptr;
	}

	const UPCGDynamicMeshSelectionData* FirstSelection(const FPCGDataCollection& Output, FName Pin)
	{
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (Tagged.Pin == Pin)
			{
				return Cast<UPCGDynamicMeshSelectionData>(Tagged.Data);
			}
		}
		return nullptr;
	}

	FBox MeshBounds(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		FBox Box(ForceInit);
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			Box += Mesh.GetVertex(VertexID);
		}
		return Box;
	}

	/** Volume from the mesh's own normal convention: positive when the faces point out. */
	double OrientedVolume(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		double Volume = 0.0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			FVector3d A, B, C;
			Mesh.GetTriVertices(TriangleID, A, B, C);
			const double Area = 0.5 * ((B - A).Cross(C - A)).Length();
			Volume += Area * Mesh.GetTriNormal(TriangleID).Dot((A + B + C) / 3.0) / 3.0;
		}
		return Volume;
	}

	bool HasNoOpenEdges(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			if (Mesh.IsBoundaryEdge(EdgeID))
			{
				return false;
			}
		}
		return Mesh.TriangleCount() > 0;
	}

	/** Every vertex has its own position: the seams were welded, not left as coincident copies. */
	bool AllPositionsDistinct(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		TArray<FVector3d> Seen;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector3d P = Mesh.GetVertex(VertexID);
			for (const FVector3d& Other : Seen)
			{
				if (FVector3d::DistSquared(P, Other) < 1e-4) { return false; }
			}
			Seen.Add(P);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathProfileTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.ProfileSquareMakesClosedTube", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathProfileTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Profile);
	const FPCGDataCollection Output = RunExtrude(Settings, {
		{PCGDynMeshExtrudeAlongPathConstants::PathsPin, MakePoints({FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)})},
		{PCGDynMeshExtrudeAlongPathConstants::ProfilePin, MakeSquareProfile()}});
	const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
	if (!TestNotNull(TEXT("A mesh is made"), Mesh)) { return false; }
	TestEqual(TEXT("3 rings of 4 vertices"), Mesh->VertexCount(), 12);
	TestEqual(TEXT("16 side triangles and 2 x 2 cap triangles"), Mesh->TriangleCount(), 20);
	TestTrue(TEXT("The tube is closed"), HasNoOpenEdges(*Mesh));
	TestTrue(TEXT("Faces point out"), OrientedVolume(*Mesh) > 0.0);
	TestEqual(TEXT("Volume is 200 x 100 x 100"), OrientedVolume(*Mesh), 2000000.0, 1.0);
	const FBox Bounds = MeshBounds(*Mesh);
	TestEqual(TEXT("Bounds min"), Bounds.Min, FVector(0, -50, -50), 1e-3f);
	TestEqual(TEXT("Bounds max"), Bounds.Max, FVector(200, 50, 50), 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathMeshTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.MeshBoxWeldsIntoOneClosedSolid", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathMeshTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh);
	Settings->bOutputCaps = true;
	Settings->bOutputSeams = true;
	const FPCGDataCollection Output = RunExtrude(Settings, {
		{PCGDynMeshExtrudeAlongPathConstants::PathsPin, MakePoints({FVector(0, 0, 0), FVector(100, 0, 0), FVector(300, 0, 0)})},
		{PCGDynMeshExtrudeAlongPathConstants::BuilderPin, MakeBoxBuilder()}});
	const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
	if (!TestNotNull(TEXT("A mesh is made"), Mesh)) { return false; }
	TestTrue(TEXT("No open boundary"), HasNoOpenEdges(*Mesh));
	TestTrue(TEXT("Seams are welded, no coincident vertices"), AllPositionsDistinct(*Mesh));
	TestTrue(TEXT("Faces point out"), OrientedVolume(*Mesh) > 0.0);
	TestEqual(TEXT("Volume is 300 x 100 x 100"), OrientedVolume(*Mesh), 3000000.0, 1.0);
	const FBox Bounds = MeshBounds(*Mesh);
	TestEqual(TEXT("Length equals the path length"), Bounds.Max.X - Bounds.Min.X, 300.0, 1e-3);
	TestEqual(TEXT("Starts at the first point"), Bounds.Min.X, 0.0, 1e-3);
	int32 InteriorFaces = 0;
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		FVector3d A, B, C;
		Mesh->GetTriVertices(TriangleID, A, B, C);
		InteriorFaces += (FMath::IsNearlyEqual(A.X, 100.0, 1e-3) && FMath::IsNearlyEqual(B.X, 100.0, 1e-3) && FMath::IsNearlyEqual(C.X, 100.0, 1e-3)) ? 1 : 0;
	}
	TestEqual(TEXT("No interior faces at the seam"), InteriorFaces, 0);
	const UPCGDynamicMeshSelectionData* Caps = FirstSelection(Output, PCGDynMeshExtrudeAlongPathConstants::CapsPin);
	const UPCGDynamicMeshSelectionData* Seams = FirstSelection(Output, PCGDynMeshExtrudeAlongPathConstants::SeamsPin);
	if (TestNotNull(TEXT("Caps selection"), Caps))
	{
		TestEqual(TEXT("Two cap faces, 2 triangles each"), Caps->GetSelection().Num(), 4);
	}
	if (TestNotNull(TEXT("Seams selection"), Seams))
	{
		TestEqual(TEXT("One welded ring of 4 vertices"), Seams->GetSelection().Num(), 4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathMismatchCoreTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.MismatchedRingsCollapse", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathMismatchCoreTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	using namespace PCGUtilsDynMeshPathSweep;
	// Square front (4 vertices), triangle back (3).
	UE::Geometry::FDynamicMesh3 Source;
	const int32 F0 = Source.AppendVertex(FVector3d(0, -50, -50)), F1 = Source.AppendVertex(FVector3d(0, 50, -50));
	const int32 F2 = Source.AppendVertex(FVector3d(0, 50, 50)), F3 = Source.AppendVertex(FVector3d(0, -50, 50));
	const int32 B0 = Source.AppendVertex(FVector3d(100, -50, -50)), B1 = Source.AppendVertex(FVector3d(100, 50, -50));
	const int32 B2 = Source.AppendVertex(FVector3d(100, 0, 50));
	for (const UE::Geometry::FIndex3i& Tri : {UE::Geometry::FIndex3i(F0, F1, B1), UE::Geometry::FIndex3i(F0, B1, B0),
		UE::Geometry::FIndex3i(F1, F2, B2), UE::Geometry::FIndex3i(F1, B2, B1), UE::Geometry::FIndex3i(F2, F3, B2),
		UE::Geometry::FIndex3i(F3, B0, B2), UE::Geometry::FIndex3i(F3, F0, B0)})
	{
		Source.AppendTriangle(Tri);
	}
	FPath Path;
	for (const double X : {0.0, 100.0, 200.0})
	{
		Path.Points.AddDefaulted_GetRef().Position = FVector(X, 0, 0);
	}
	DeriveTangents(Path);
	FMeshOptions Options;
	UE::Geometry::FDynamicMesh3 Mesh;
	FSweepResult Result;
	FText Error;
	TestTrue(TEXT("Mismatched rings still sweep"), BuildMeshSweep(Path, [&Source](int32) { return &Source; }, Options, Mesh, Result, Error));
	TestTrue(TEXT("A mesh is made"), Mesh.TriangleCount() > 0);
	TestEqual(TEXT("One mismatched seam"), Result.MismatchedSeams, 1);
	TestEqual(TEXT("At segment 0"), Result.FirstMismatchSegment, 0);
	TestEqual(TEXT("Back ring positions"), Result.FirstMismatchBackCount, 3);
	TestEqual(TEXT("Front ring positions"), Result.FirstMismatchFrontCount, 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathMismatchNodeTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.MismatchedRingsWarn", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathMismatchNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	// A cone's base and tip rings differ, so the seam between two copies cannot match one to one.
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh);
	Settings->ForwardAxis = EPCGUtilsDynMeshExtrudeAlongPathAxis::Z;
	AddExpectedMessage(TEXT("were merged by nearest position"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	const FPCGDataCollection Output = RunExtrude(Settings, {
		{PCGDynMeshExtrudeAlongPathConstants::PathsPin, MakePoints({FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)})},
		{PCGDynMeshExtrudeAlongPathConstants::BuilderPin, MakeConeBuilder()}});
	const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
	if (!TestNotNull(TEXT("A mesh is still made"), Mesh)) { return false; }
	TestTrue(TEXT("It has triangles"), Mesh->TriangleCount() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathClosedTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.ClosedPathHasNoCaps", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathClosedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	const TArray<FVector> Square = {FVector(0, 0, 0), FVector(1000, 0, 0), FVector(1000, 1000, 0), FVector(0, 1000, 0)};
	for (const EPCGUtilsDynMeshExtrudeAlongPathSource Source : {EPCGUtilsDynMeshExtrudeAlongPathSource::Profile, EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh})
	{
		UPCGPointArrayData* Path = MakePoints(Square);
		SetExtrudeDataValue<bool>(Path, TEXT("IsClosed"), true);
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Source);
		Settings->bOutputCaps = true;
		Settings->bUseTangents = false;
		const bool bProfile = Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile;
		const FPCGDataCollection Output = RunExtrude(Settings, {
			{PCGDynMeshExtrudeAlongPathConstants::PathsPin, Path},
			bProfile ? TPair<FName, const UPCGData*>(PCGDynMeshExtrudeAlongPathConstants::ProfilePin, MakeSquareProfile())
				: TPair<FName, const UPCGData*>(PCGDynMeshExtrudeAlongPathConstants::BuilderPin, MakeBoxBuilder())});
		const TCHAR* Mode = bProfile ? TEXT("Profile") : TEXT("Mesh");
		const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
		if (!TestNotNull(*FString::Printf(TEXT("%s: a mesh is made"), Mode), Mesh)) { return false; }
		TestTrue(*FString::Printf(TEXT("%s: the ring is closed all round"), Mode), HasNoOpenEdges(*Mesh));
		const UPCGDynamicMeshSelectionData* Caps = FirstSelection(Output, PCGDynMeshExtrudeAlongPathConstants::CapsPin);
		if (TestNotNull(*FString::Printf(TEXT("%s: caps selection"), Mode), Caps))
		{
			TestEqual(*FString::Printf(TEXT("%s: no caps on a closed path"), Mode), Caps->GetSelection().Num(), 0);
		}
		if (bProfile)
		{
			TestEqual(TEXT("Profile: 4 segments x 4 edges x 2 triangles"), Mesh->TriangleCount(), 32);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathScaleTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.PointScaleShapesCrossSection", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathScaleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	for (const bool bUsePointScale : {true, false})
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Profile);
		Settings->bUsePointScale = bUsePointScale;
		const FPCGDataCollection Output = RunExtrude(Settings, {
			{PCGDynMeshExtrudeAlongPathConstants::PathsPin, MakePoints({FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)},
				{FVector::OneVector, FVector(1, 2, 3), FVector::OneVector})},
			{PCGDynMeshExtrudeAlongPathConstants::ProfilePin, MakeSquareProfile()}});
		const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
		if (!TestNotNull(TEXT("A mesh is made"), Mesh)) { return false; }
		FBox Middle(ForceInit), End(ForceInit);
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			const FVector3d P = Mesh->GetVertex(VertexID);
			(FMath::IsNearlyEqual(P.X, 100.0, 1e-3) ? Middle : End) += P;
		}
		const FVector ExpectedHalf = bUsePointScale ? FVector(0, 100, 150) : FVector(0, 50, 50);
		TestEqual(*FString::Printf(TEXT("Middle ring half width (point scale %s)"), bUsePointScale ? TEXT("on") : TEXT("off")), Middle.Max.Y, ExpectedHalf.Y, 1e-3);
		TestEqual(*FString::Printf(TEXT("Middle ring half height (point scale %s)"), bUsePointScale ? TEXT("on") : TEXT("off")), Middle.Max.Z, ExpectedHalf.Z, 1e-3);
		TestEqual(TEXT("End rings keep Width"), End.Max.Y, 50.0, 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathTangentTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.TangentsBendMiddleVertices", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathTangentTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	// An L-shaped path: with tangents the first segment curves toward the turn, so its middle leaves the chord.
	auto MiddleCentreY = [this](bool bUseTangents) -> double
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh);
		Settings->bUseTangents = bUseTangents;
		Settings->bCapEnds = false;
		const FPCGDataCollection Output = RunExtrude(Settings, {
			{PCGDynMeshExtrudeAlongPathConstants::PathsPin, MakePoints({FVector(0, 0, 0), FVector(400, 0, 0), FVector(400, 400, 0)})},
			{PCGDynMeshExtrudeAlongPathConstants::BuilderPin, MakeBoxBuilder(/*StepsX=*/3)}});
		const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
		if (!Mesh) { return TNumericLimits<double>::Max(); }
		double Sum = 0.0;
		int32 Count = 0;
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			const FVector3d P = Mesh->GetVertex(VertexID);
			if (P.X > 140.0 && P.X < 260.0 && P.Y < 200.0)
			{
				Sum += P.Y;
				++Count;
			}
		}
		return Count > 0 ? Sum / Count : TNumericLimits<double>::Max();
	};
	const double Straight = MiddleCentreY(false);
	const double Bent = MiddleCentreY(true);
	TestTrue(TEXT("Middle vertices were found"), Straight < 1e6 && Bent < 1e6);
	TestTrue(TEXT("Without tangents the middle stays on the chord"), FMath::Abs(Straight) < 1.0);
	TestTrue(FString::Printf(TEXT("With tangents the middle moves off the chord (mean Y %.2f)"), Bent), FMath::Abs(Bent) > 5.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathCarryTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.TagsAndDataAttributesCarryOver", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathCarryTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	UPCGPointArrayData* Path = MakePoints({FVector(0, 0, 0), FVector(100, 0, 0)});
	SetExtrudeDataValue<float>(Path, TEXT("WallHeight"), 250.0f);
	SetExtrudeDataValue<int64>(Path, TEXT("DynMeshID"), 12345, /*bAddEntry=*/false);
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Profile);
	const FPCGDataCollection Output = RunExtrude(Settings, {
		{PCGDynMeshExtrudeAlongPathConstants::PathsPin, Path},
		{PCGDynMeshExtrudeAlongPathConstants::ProfilePin, MakeSquareProfile()}}, {TEXT("Wall")});
	const FPCGTaggedData* Mesh = Output.TaggedData.FindByPredicate([](const FPCGTaggedData& Tagged) { return Tagged.Pin == PCGPinConstants::DefaultOutputLabel; });
	if (!TestNotNull(TEXT("A mesh is made"), Mesh)) { return false; }
	TestTrue(TEXT("The path's tag is carried"), Mesh->Tags.Contains(TEXT("Wall")));
	const FPCGMetadataAttribute<float>* Attribute = Mesh->Data->ConstMetadata()->GetConstTypedAttribute<float>(
		FPCGAttributeIdentifier(TEXT("WallHeight"), PCGMetadataDomainID::Data));
	if (TestNotNull(TEXT("The path's @Data attribute is carried"), Attribute))
	{
		TestEqual(TEXT("With its value"), Attribute->GetValueFromItemKey(PCGFirstEntryKey), 250.0f);
	}
	const FPCGMetadataAttribute<int64>* ID = Mesh->Data->ConstMetadata()->GetConstTypedAttribute<int64>(
		FPCGAttributeIdentifier(TEXT("DynMeshID"), PCGMetadataDomainID::Data));
	if (TestNotNull(TEXT("The mesh gets a mesh ID"), ID))
	{
		TestNotEqual(TEXT("Its own ID, not the path's"), ID->GetValueFromItemKey(PCGFirstEntryKey), static_cast<int64>(12345));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathSplineTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.SplineInput", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathSplineTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	TArray<FSplinePoint> Points;
	Points.Emplace(0.0f, FVector(0, 0, 0), ESplinePointType::Linear);
	Points.Emplace(1.0f, FVector(150, 0, 0), ESplinePointType::Linear);
	Points.Emplace(2.0f, FVector(300, 0, 0), ESplinePointType::Linear);
	UPCGSplineData* Spline = NewObject<UPCGSplineData>();
	Spline->Initialize(Points, false, FTransform::Identity);
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh);
	const FPCGDataCollection Output = RunExtrude(Settings, {
		{PCGDynMeshExtrudeAlongPathConstants::PathsPin, Spline},
		{PCGDynMeshExtrudeAlongPathConstants::BuilderPin, MakeBoxBuilder()}});
	const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
	if (!TestNotNull(TEXT("A mesh is made from a spline"), Mesh)) { return false; }
	const FBox Bounds = MeshBounds(*Mesh);
	TestEqual(TEXT("Spans the spline"), Bounds.Max.X - Bounds.Min.X, 300.0, 1e-3);
	TestTrue(TEXT("Closed solid"), HasNoOpenEdges(*Mesh));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathStaticMeshTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.StaticMeshFromDataAttribute", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathStaticMeshTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	// The engine cube, named by a String @Data attribute on the path.
	UPCGPointArrayData* Path = MakePoints({FVector(0, 0, 0), FVector(200, 0, 0), FVector(400, 0, 0)});
	SetExtrudeDataValue<FString>(Path, TEXT("Mesh"), TEXT("/Engine/BasicShapes/Cube.Cube"));
	UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh);
	Settings->StaticMesh.Input = EPCGUtilsInputValueType::Attribute;
	const FPCGDataCollection Output = RunExtrude(Settings, {{PCGDynMeshExtrudeAlongPathConstants::PathsPin, Path}});
	const UE::Geometry::FDynamicMesh3* Mesh = FirstMesh(Output);
	if (!TestNotNull(TEXT("A mesh is made from the Static Mesh"), Mesh)) { return false; }
	const FBox Bounds = MeshBounds(*Mesh);
	TestEqual(TEXT("Spans the path"), Bounds.Max.X - Bounds.Min.X, 400.0, 1e-3);
	TestEqual(TEXT("Fitted to Width"), Bounds.Max.Y - Bounds.Min.Y, 100.0, 1e-3);
	TestTrue(TEXT("Closed solid"), HasNoOpenEdges(*Mesh));
	TestTrue(TEXT("Faces point out"), OrientedVolume(*Mesh) > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeAlongPathValidationTest,
	"PCGUtils.DynMesh.ExtrudeAlongPath.ValidationErrorsNameTheCondition", PCGUtilsDynMeshExtrudeAlongPathTests::ExtrudeAlongPathTestFlags)
bool FPCGUtilsDynMeshExtrudeAlongPathValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshExtrudeAlongPathTests;
	using FInputs = TArray<TPair<FName, const UPCGData*>>;
	const FName PathsPin = PCGDynMeshExtrudeAlongPathConstants::PathsPin;
	const FName ProfilePin = PCGDynMeshExtrudeAlongPathConstants::ProfilePin;
	auto Line = []() { return MakePoints({FVector(0, 0, 0), FVector(100, 0, 0)}); };
	auto Expect = [this](const TCHAR* Text, UPCGDynMeshExtrudeAlongPathSettings* Settings, const FInputs& Inputs)
	{
		AddExpectedError(Text, EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		const FPCGDataCollection Output = RunExtrude(Settings, Inputs);
		TestNull(*FString::Printf(TEXT("No mesh when: %s"), Text), FirstMesh(Output));
	};
	constexpr EPCGUtilsDynMeshExtrudeAlongPathSource Profile = EPCGUtilsDynMeshExtrudeAlongPathSource::Profile;
	constexpr EPCGUtilsDynMeshExtrudeAlongPathSource Mesh = EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh;

	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->Width.Constant = 0.0;
		Expect(TEXT("Width (input 0) is 0; it must be greater than 0."), Settings, {{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->Height.Constant = 0.0;
		Expect(TEXT("Height (input 0) is 0; it must be greater than 0."), Settings, {{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->Width.Input = EPCGUtilsInputValueType::Attribute;
		Expect(TEXT("Width (input 0): attribute 'Width' was not found"), Settings, {{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	Expect(TEXT("Source is Profile but the Profile pin has no data"), MakeSettings(Profile), {{PathsPin, Line()}});
	Expect(TEXT("the profile has 1 points; at least 2 are needed."), MakeSettings(Profile),
		{{PathsPin, Line()}, {ProfilePin, MakePoints({FVector::ZeroVector})}});
	Expect(TEXT("the profile is closed and has 2 points; a closed profile needs at least 3."), MakeSettings(Profile),
		{{PathsPin, Line()}, {ProfilePin, MakePoints({FVector(0, -50, 0), FVector(0, 50, 0)})}});
	Expect(TEXT("Paths input 0 has 1 points; at least 2 are needed."), MakeSettings(Profile),
		{{PathsPin, MakePoints({FVector::ZeroVector})}, {ProfilePin, MakeSquareProfile()}});
	{
		UPCGPointArrayData* Closed = Line();
		SetExtrudeDataValue<bool>(Closed, TEXT("IsClosed"), true);
		Expect(TEXT("Paths input 0 is closed and has 2 points; a closed path needs at least 3."), MakeSettings(Profile),
			{{PathsPin, Closed}, {ProfilePin, MakeSquareProfile()}});
	}
	Expect(TEXT("Paths input 0: Source is Mesh, the Builder pin is not connected and Static Mesh is not set."), MakeSettings(Mesh),
		{{PathsPin, Line()}});
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->bReadPointTangents = true;
		Expect(TEXT("Paths input 0: point attribute 'ArriveTangent' (Arrive Tangent Attribute Name) was not found"), Settings,
			{{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->bReadPointTangents = true;
		Settings->ArriveTangentAttributeName = NAME_None;
		Expect(TEXT("Read Point Tangents is on but Arrive Tangent Attribute Name is None"), Settings,
			{{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->bReadPointTangents = true;
		Settings->LeaveTangentAttributeName = NAME_None;
		Expect(TEXT("Read Point Tangents is on but Leave Tangent Attribute Name is None"), Settings,
			{{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	{
		UPCGDynMeshExtrudeAlongPathSettings* Settings = MakeSettings(Profile);
		Settings->PlaneTolerance = -1.0;
		Expect(TEXT("Plane Tolerance is -1; it must be 0 or more."), Settings, {{PathsPin, Line()}, {ProfilePin, MakeSquareProfile()}});
	}
	return true;
}

#endif
