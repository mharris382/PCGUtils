// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "Components/SplineComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PCGDynMeshPathToMesh.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshPathToMeshTests
{
	const FVector SquareCenter(500.0, 200.0, 30.0);

	TArray<FVector> MakeSquare(double HalfSize, bool bReversed)
	{
		TArray<FVector> Square = {
			SquareCenter + FVector(-HalfSize, -HalfSize, 0), SquareCenter + FVector(HalfSize, -HalfSize, 0),
			SquareCenter + FVector(HalfSize, HalfSize, 0), SquareCenter + FVector(-HalfSize, HalfSize, 0)};
		if (bReversed)
		{
			Algo::Reverse(Square);
		}
		return Square;
	}

	/** Writes one @Data value. Call with bAddEntry on the first attribute written to a data object only. */
	template <typename T>
	void SetDataValue(UPCGData* Data, FName Name, const T& Value, bool bAddEntry)
	{
		FPCGMetadataDomain* Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		FPCGMetadataAttribute<T>* Attribute = Domain->FindOrCreateAttribute<T>(Name, T{}, false, false, true);
		if (bAddEntry) { Domain->AddEntry(); }
		Attribute->SetValue(PCGFirstEntryKey, Value);
	}

	/** A square path. bClosed unset means the path carries no IsClosed attribute at all. */
	UPCGPointArrayData* MakePath(bool bReversed, TOptional<bool> bClosed)
	{
		const TArray<FVector> Square = MakeSquare(50.0, bReversed);
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Square.Num());
		TPCGValueRange<FTransform> Transforms = Data->GetTransformValueRange();
		for (int32 Index = 0; Index < Square.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Square[Index]);
		}
		// A user attribute first, so the copy has something besides IsClosed to carry.
		SetDataValue<float>(Data, TEXT("RoomHeight"), 250.0f, /*bAddEntry=*/true);
		if (bClosed.IsSet())
		{
			SetDataValue<bool>(Data, TEXT("IsClosed"), *bClosed, /*bAddEntry=*/false);
		}
		return Data;
	}

	UPCGSplineData* MakeSpline(bool bClosed)
	{
		TArray<FSplinePoint> Points;
		const TArray<FVector> Square = MakeSquare(50.0, false);
		for (int32 Index = 0; Index < Square.Num(); ++Index)
		{
			Points.Emplace(static_cast<float>(Index), Square[Index], ESplinePointType::Linear);
		}
		UPCGSplineData* Data = NewObject<UPCGSplineData>();
		Data->Initialize(Points, bClosed, FTransform::Identity);
		SetDataValue<float>(Data, TEXT("RoomHeight"), 250.0f, /*bAddEntry=*/true);
		return Data;
	}

	FPCGDataCollection Run(UPCGSettings* Settings, TArray<const UPCGData*> Inputs)
	{
		FPCGDataCollection Input;
		for (const UPCGData* Data : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = Data;
			Tagged.Pin = PCGPinConstants::DefaultInputLabel;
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

	const UE::Geometry::FDynamicMesh3* MeshOf(const FPCGTaggedData& Tagged)
	{
		const UPCGDynamicMeshData* Data = Cast<UPCGDynamicMeshData>(Tagged.Data);
		return Data ? Data->GetDynamicMesh()->GetMeshPtr() : nullptr;
	}

	bool ReadMeshTransform(const FPCGTaggedData& Tagged, FTransform& Out)
	{
		const FPCGMetadataAttribute<FTransform>* Attribute = Tagged.Data->ConstMetadata()->GetConstTypedAttribute<FTransform>(
			FPCGAttributeIdentifier(TEXT("MeshTransform"), PCGMetadataDomainID::Data));
		if (!Attribute) { return false; }
		Out = Attribute->GetValueFromItemKey(PCGFirstEntryKey);
		return true;
	}

	bool HasDataAttribute(const FPCGTaggedData& Tagged, FName Name)
	{
		const FPCGMetadataDomain* Domain = Tagged.Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data);
		return Domain && Domain->HasAttribute(Name);
	}

	/** Every triangle's normal, in world space, agrees with Direction. */
	bool AllFacesToward(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& Frame, const FVector& Direction)
	{
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Frame.TransformVectorNoScale(Mesh.GetTriNormal(TriangleID)).Dot(Direction) <= 0.0)
			{
				return false;
			}
		}
		return Mesh.TriangleCount() > 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshFillTest,
	"PCGUtils.DynMesh.PathToMesh.ClosedPathFillsFacingUpAtCentroid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshFillTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	// The winding of an authored path is not something a user controls: both must come out facing up.
	for (const bool bReversed : {false, true})
	{
		UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
		const FPCGDataCollection Output = Run(Settings, {MakePath(bReversed, true)});
		UTEST_EQUAL("One mesh per closed path", Output.TaggedData.Num(), 1);

		const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(Output.TaggedData[0]);
		UTEST_NOT_NULL("The output is DynMesh data", Mesh);
		UTEST_EQUAL("A square fills with two triangles", Mesh->TriangleCount(), 2);

		FTransform Frame;
		UTEST_TRUE("MeshTransform is written", ReadMeshTransform(Output.TaggedData[0], Frame));
		UTEST_TRUE("The frame is the path centroid", Frame.GetLocation().Equals(SquareCenter, 1e-6));
		UTEST_TRUE("The frame has no rotation", Frame.GetRotation().Equals(FQuat::Identity, 1e-9));
		UTEST_TRUE("Vertices are relative to the frame", Mesh->GetBounds().Center().Equals(FVector3d::ZeroVector, 1e-6));
		UTEST_TRUE("Faces point up for either winding", AllFacesToward(*Mesh, Frame, FVector::UpVector));

		UTEST_TRUE("Path @Data attributes are copied", HasDataAttribute(Output.TaggedData[0], TEXT("RoomHeight")));
		UTEST_FALSE("IsClosed is not copied by default", HasDataAttribute(Output.TaggedData[0], TEXT("IsClosed")));
		const FPCGMetadataAttribute<float>* Height = Output.TaggedData[0].Data->ConstMetadata()->GetConstTypedAttribute<float>(
			FPCGAttributeIdentifier(TEXT("RoomHeight"), PCGMetadataDomainID::Data));
		UTEST_EQUAL("The copied value survives", Height->GetValueFromItemKey(PCGFirstEntryKey), 250.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshOpenTest,
	"PCGUtils.DynMesh.PathToMesh.OpenInputsFillLikeTheEngineNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshOpenTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	// The engine's Spline To Mesh treats an open curve as closed by default, and asks nothing of @Data.
	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	UTEST_EQUAL("A path marked open is filled as closed", Run(Settings, {MakePath(false, false)}).TaggedData.Num(), 1);
	UTEST_EQUAL("A path with no IsClosed is filled", Run(Settings, {MakePath(false, {})}).TaggedData.Num(), 1);
	Settings->ClosedAttributeName = NAME_None;
	UTEST_EQUAL("An empty Closed Attribute Name is not an error", Run(Settings, {MakePath(false, true)}).TaggedData.Num(), 1);

	UPCGDynMeshPathToMeshSettings* SplineSettings = NewObject<UPCGDynMeshPathToMeshSettings>();
	SplineSettings->bInputSplines = true;
	UTEST_EQUAL("An open spline is filled as closed", Run(SplineSettings, {MakeSpline(false)}).TaggedData.Num(), 1);
	UTEST_EQUAL("A closed spline makes a mesh", Run(SplineSettings, {MakeSpline(true)}).TaggedData.Num(), 1);

	// Open Curves = Offset strokes an open input into a band, as in the engine node; a closed one is still filled.
	SplineSettings->OpenCurves = EOffsetOpenCurvesMethod::Offset;
	SplineSettings->FlattenMethod = EFlattenCurveMethod::ToBestFitPlane;
	SplineSettings->CurveOffset = 5.0;
	const FPCGDataCollection Band = Run(SplineSettings, {MakeSpline(false)});
	UTEST_EQUAL("An offset open spline makes a mesh", Band.TaggedData.Num(), 1);
	const UE::Geometry::FDynamicMesh3* BandMesh = MeshOf(Band.TaggedData[0]);
	UTEST_NOT_NULL("The band is DynMesh data", BandMesh);
	// The band follows three sides of the square; the fill would cover the whole 100 x 100 square.
	const UE::Geometry::FAxisAlignedBox3d BandBounds = BandMesh->GetBounds();
	double BandArea = 0.0;
	for (const int32 TriangleID : BandMesh->TriangleIndicesItr())
	{
		BandArea += BandMesh->GetTriArea(TriangleID);
	}
	UTEST_TRUE("The band is far smaller than the filled square", BandArea < 0.5 * 100.0 * 100.0);
	UTEST_TRUE("The band still spans the square", BandBounds.Width() > 90.0);

	UPCGDynMeshPathToMeshSettings* TwoPointSettings = NewObject<UPCGDynMeshPathToMeshSettings>();
	UPCGPointArrayData* TwoPoints = MakePath(false, {});
	TwoPoints->SetNumPoints(2);
	AddExpectedMessage(TEXT("at least 3 are needed to enclose an area"), EAutomationExpectedErrorFlags::Contains, 1);
	UTEST_EQUAL("Two points cannot be filled", Run(TwoPointSettings, {TwoPoints}).TaggedData.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshInheritedDataTest,
	"PCGUtils.DynMesh.PathToMesh.InheritedDataAttributesAreCopied",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshInheritedDataTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	// Data made by an upstream node from another data inherits its @Data through a parent, rather than owning it.
	// That is the usual case in a real graph, and the engine's domain copy refused it ("Invalid parenting").
	UPCGSplineData* SourceSpline = MakeSpline(true);
	UPCGSplineData* ChildSpline = Cast<UPCGSplineData>(SourceSpline->DuplicateData(/*Context=*/nullptr, /*bInitializeMetadata=*/true));
	UTEST_NOT_NULL("The spline duplicates", ChildSpline);

	UPCGPointArrayData* SourcePath = MakePath(false, true);
	UPCGPointArrayData* ChildPath = NewObject<UPCGPointArrayData>();
	ChildPath->InitializeFromData(SourcePath);
	ChildPath->SetNumPoints(SourcePath->GetNumPoints());
	SourcePath->CopyPropertiesTo(ChildPath, 0, 0, SourcePath->GetNumPoints(), EPCGPointNativeProperties::All);

	UPCGDynMeshPathToMeshSettings* SplineSettings = NewObject<UPCGDynMeshPathToMeshSettings>();
	SplineSettings->bInputSplines = true;
	UPCGDynMeshPathToMeshSettings* PathSettings = NewObject<UPCGDynMeshPathToMeshSettings>();

	const TPair<UPCGDynMeshPathToMeshSettings*, const UPCGData*> Cases[] = {{SplineSettings, ChildSpline}, {PathSettings, ChildPath}};
	for (const TPair<UPCGDynMeshPathToMeshSettings*, const UPCGData*>& Case : Cases)
	{
		const FPCGDataCollection Output = Run(Case.Key, {Case.Value});
		UTEST_EQUAL("One mesh", Output.TaggedData.Num(), 1);
		const FPCGMetadataAttribute<float>* Height = Output.TaggedData[0].Data->ConstMetadata()->GetConstTypedAttribute<float>(
			FPCGAttributeIdentifier(TEXT("RoomHeight"), PCGMetadataDomainID::Data));
		UTEST_NOT_NULL("The inherited @Data attribute is copied", Height);
		UTEST_EQUAL("The inherited value survives", Height->GetValueFromItemKey(PCGFirstEntryKey), 250.0f);
		FTransform Frame;
		UTEST_TRUE("MeshTransform is still written", ReadMeshTransform(Output.TaggedData[0], Frame));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshFrameAttributeTest,
	"PCGUtils.DynMesh.PathToMesh.TransformAttributeFramesTheMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshFrameAttributeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	UPCGPointArrayData* Path = MakePath(false, true);
	const FTransform ComponentTransform(FRotator(0, 30, 0), FVector(100, 0, 0));
	SetDataValue<FTransform>(Path, TEXT("RelativeTransform"), ComponentTransform, /*bAddEntry=*/false);

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	const FPCGDataCollection Output = Run(Settings, {Path});
	UTEST_EQUAL("One mesh", Output.TaggedData.Num(), 1);

	FTransform Frame;
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(Output.TaggedData[0], Frame));
	UTEST_TRUE("The attribute is the frame", Frame.Equals(ComponentTransform, 1e-6));

	// The frame changes how vertices are stored, never where the mesh is.
	const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(Output.TaggedData[0]);
	FBox WorldBounds(ForceInit);
	for (const int32 VertexID : Mesh->VertexIndicesItr())
	{
		WorldBounds += Frame.TransformPosition(Mesh->GetVertex(VertexID));
	}
	UTEST_TRUE("The mesh stays on the path", WorldBounds.GetCenter().Equals(SquareCenter, 1e-4));
	UTEST_TRUE("Faces still point up in a rotated frame", AllFacesToward(*Mesh, Frame, FVector::UpVector));

	Settings->bUseTransformAttribute = false;
	const FPCGDataCollection CentroidOutput = Run(Settings, {Path});
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(CentroidOutput.TaggedData[0], Frame));
	UTEST_TRUE("With the attribute off, the centroid frames it", Frame.GetLocation().Equals(SquareCenter, 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshFacingTest,
	"PCGUtils.DynMesh.PathToMesh.FacingAndThickness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshFacingTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	for (const bool bReversed : {false, true})
	{
		UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
		Settings->UpDirection.Constant = FVector(0, 0, -3);
		FPCGDataCollection Output = Run(Settings, {MakePath(bReversed, true)});
		FTransform Frame;
		UTEST_TRUE("MeshTransform is written", ReadMeshTransform(Output.TaggedData[0], Frame));
		UTEST_TRUE("Faces follow a downward Up Direction", AllFacesToward(*MeshOf(Output.TaggedData[0]), Frame, FVector::DownVector));

		Settings->UpDirection.Constant = FVector::UpVector;
		Settings->bFlipResult = true;
		Output = Run(Settings, {MakePath(bReversed, true)});
		UTEST_TRUE("Flip makes them face away from Up Direction", AllFacesToward(*MeshOf(Output.TaggedData[0]), Frame, FVector::DownVector));

		// Thickness grows the solid toward the side the faces point.
		Settings->bFlipResult = false;
		Settings->Thickness.Constant = 40.0;
		Output = Run(Settings, {MakePath(bReversed, true)});
		const UE::Geometry::FAxisAlignedBox3d Bounds = MeshOf(Output.TaggedData[0])->GetBounds();
		UTEST_EQUAL_TOLERANCE("The solid starts at the path", Bounds.Min.Z, 0.0, 1e-6);
		UTEST_EQUAL_TOLERANCE("and rises by Thickness", Bounds.Max.Z, 40.0, 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshDataUpTest,
	"PCGUtils.DynMesh.PathToMesh.UpDirectionFromData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshDataUpTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	UPCGPointArrayData* Path = MakePath(false, true);
	SetDataValue<FVector>(Path, TEXT("Normal"), FVector::DownVector, /*bAddEntry=*/false);

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	Settings->UpDirection.Input = EPCGUtilsInputValueType::Attribute;
	const FPCGDataCollection Output = Run(Settings, {Path});
	UTEST_EQUAL("One mesh", Output.TaggedData.Num(), 1);
	FTransform Frame;
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(Output.TaggedData[0], Frame));
	UTEST_TRUE("@Data.Normal drives the facing", AllFacesToward(*MeshOf(Output.TaggedData[0]), Frame, FVector::DownVector));

	AddExpectedMessage(TEXT("Up Direction (input 0)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	UTEST_EQUAL("A path without @Data.Normal fails in @Data mode", Run(Settings, {MakePath(false, true)}).TaggedData.Num(), 0);
	return true;
}

namespace PCGUtilsDynMeshPathToMeshTests
{
	/** A square path around SquareCenter with the given half size, corner heights added to its Z. */
	UPCGPointArrayData* MakeSquarePath(double HalfSize, const TArray<double>& CornerHeights = {})
	{
		const TArray<FVector> Square = MakeSquare(HalfSize, false);
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Square.Num());
		TPCGValueRange<FTransform> Transforms = Data->GetTransformValueRange();
		for (int32 Index = 0; Index < Square.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Square[Index] + FVector(0, 0, CornerHeights.IsValidIndex(Index) ? CornerHeights[Index] : 0.0));
		}
		SetDataValue<bool>(Data, TEXT("IsClosed"), true, /*bAddEntry=*/true);
		return Data;
	}

	struct FTaggedInput
	{
		const UPCGData* Data = nullptr;
		FString Tag;
	};

	FPCGDataCollection RunTagged(UPCGSettings* Settings, const TArray<FTaggedInput>& Inputs)
	{
		FPCGDataCollection Input;
		for (const FTaggedInput& In : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = In.Data;
			Tagged.Pin = PCGPinConstants::DefaultInputLabel;
			if (!In.Tag.IsEmpty()) { Tagged.Tags.Add(In.Tag); }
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

	double AreaOf(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>* Triangles = nullptr)
	{
		double Area = 0.0;
		if (Triangles)
		{
			for (const int32 TriangleID : *Triangles) { Area += Mesh.GetTriArea(TriangleID); }
		}
		else
		{
			for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Area += Mesh.GetTriArea(TriangleID); }
		}
		return Area;
	}

	/** No zero-area triangle and no two vertices at one place joined by an edge. */
	bool HasNoDegenerateTopology(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriArea(TriangleID) < 1e-6) { return false; }
		}
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			const UE::Geometry::FIndex2i Vertices = Mesh.GetEdgeV(EdgeID);
			if (Mesh.GetVertex(Vertices.A).Equals(Mesh.GetVertex(Vertices.B), 1e-6)) { return false; }
		}
		return true;
	}

	/** The one selection on the Selections pin with this tag, or null. */
	const UPCGDynamicMeshSelectionData* SelectionOf(const FPCGDataCollection& Output, const FString& Tag)
	{
		const UPCGDynamicMeshSelectionData* Found = nullptr;
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (Tagged.Pin == PCGDynMeshPathToMeshConstants::SelectionsPin && Tagged.Tags.Contains(Tag))
			{
				if (Found) { return nullptr; }
				Found = Cast<UPCGDynamicMeshSelectionData>(Tagged.Data);
			}
		}
		return Found;
	}

	const FPCGTaggedData* MeshOutput(const FPCGDataCollection& Output)
	{
		const FPCGTaggedData* Found = nullptr;
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (Tagged.Pin == PCGPinConstants::DefaultOutputLabel)
			{
				if (Found) { return nullptr; }
				Found = &Tagged;
			}
		}
		return Found;
	}

	TArray<int32> SelectedTriangles(const UPCGDynamicMeshSelectionData* Selection)
	{
		TArray<int32> Triangles;
		for (const uint64 Encoded : Selection->GetSelection().Selection)
		{
			Triangles.Add(UE::Geometry::FGeoSelectionID(Encoded).GeometryID);
		}
		return Triangles;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshHoleTest,
	"PCGUtils.DynMesh.PathToMesh.ATaggedHolePathIsCutOutAndItsRimSelected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshHoleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	Settings->bHasHolePaths = true;
	Settings->bOutputHoleSelector = true;
	const FPCGDataCollection Output = RunTagged(Settings, {{MakeSquarePath(50.0), TEXT("Floor")}, {MakeSquarePath(10.0), TEXT("Hole")}});

	const FPCGTaggedData* MeshData = MeshOutput(Output);
	UTEST_NOT_NULL("The shape makes one mesh and the hole path none", MeshData);
	UTEST_TRUE("The mesh keeps the shape's tag", MeshData->Tags.Contains(TEXT("Floor")));
	UTEST_FALSE("The mesh does not take the hole's tag", MeshData->Tags.Contains(TEXT("Hole")));
	const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(*MeshData);
	UTEST_NOT_NULL("DynMesh output", Mesh);
	UTEST_TRUE("Area is the square less the hole", FMath::IsNearlyEqual(AreaOf(*Mesh), 100.0 * 100.0 - 20.0 * 20.0, 1.0));
	UTEST_TRUE("No degenerate topology", HasNoDegenerateTopology(*Mesh));

	FTransform Frame;
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(*MeshData, Frame));
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		const FVector Centroid = Frame.TransformPosition(Mesh->GetTriCentroid(TriangleID)) - SquareCenter;
		UTEST_FALSE("No face lies inside the hole", FMath::Abs(Centroid.X) < 9.9 && FMath::Abs(Centroid.Y) < 9.9);
	}

	const UPCGDynamicMeshSelectionData* Rim = SelectionOf(Output, TEXT("Hole"));
	UTEST_NOT_NULL("One selection tagged Hole on the Selections pin", Rim);
	UTEST_TRUE("It is a selection of this mesh", Rim->GetSourceMeshData() == MeshData->Data);
	UTEST_TRUE("It is an edge selection", Rim->GetSelection().ElementType == UE::Geometry::EGeometryElementType::Edge);
	// On a sheet a rim edge has one triangle, so one entry per edge: the four sides of the hole.
	UTEST_EQUAL("The four edges of the hole are selected", Rim->GetSelection().Selection.Num(), 4);

	// A hole path that overlaps no shape cuts nothing, and the shape comes out whole.
	UPCGPointArrayData* FarHole = MakeSquarePath(10.0);
	for (FTransform& Transform : FarHole->GetTransformValueRange()) { Transform.AddToTranslation(FVector(5000, 0, 0)); }
	AddExpectedMessage(TEXT("overlaps no shape"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FPCGDataCollection Missed = RunTagged(Settings, {{MakeSquarePath(50.0), TEXT("Floor")}, {FarHole, TEXT("Hole")}});
	const FPCGTaggedData* Whole = MeshOutput(Missed);
	UTEST_NOT_NULL("The shape still makes its mesh", Whole);
	UTEST_TRUE("Nothing was cut", FMath::IsNearlyEqual(AreaOf(*MeshOf(*Whole)), 100.0 * 100.0, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshHoleHeightsTest,
	"PCGUtils.DynMesh.PathToMesh.AShapeThatIsNotFlatKeepsItsHeightsWhenCut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshHoleHeightsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	// A saddle: opposite corners up, the others down. Do Not Flatten (the default) must keep that after a cut.
	const TArray<double> Heights = {20.0, -20.0, 20.0, -20.0};
	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	Settings->bHasHolePaths = true;
	const FPCGDataCollection Output = RunTagged(Settings, {{MakeSquarePath(50.0, Heights), FString()}, {MakeSquarePath(10.0), TEXT("Hole")}});
	const FPCGTaggedData* MeshData = MeshOutput(Output);
	UTEST_NOT_NULL("One mesh", MeshData);
	const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(*MeshData);
	FTransform Frame;
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(*MeshData, Frame));

	const TArray<FVector> Square = MakeSquare(50.0, false);
	int32 CornersFound = 0;
	bool bHoleCut = true;
	for (const int32 VertexID : Mesh->VertexIndicesItr())
	{
		const FVector World = Frame.TransformPosition(Mesh->GetVertex(VertexID));
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			if (FVector2D(World - Square[Corner]).Size() < 0.5)
			{
				UTEST_TRUE("A corner vertex is at its path point's height", FMath::IsNearlyEqual(World.Z, Square[Corner].Z + Heights[Corner], 0.5));
				++CornersFound;
			}
		}
	}
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		const FVector Centroid = Frame.TransformPosition(Mesh->GetTriCentroid(TriangleID)) - SquareCenter;
		bHoleCut &= !(FMath::Abs(Centroid.X) < 9.0 && FMath::Abs(Centroid.Y) < 9.0);
	}
	UTEST_EQUAL("All four corners are in the mesh", CornersFound, 4);
	UTEST_TRUE("The hole is cut", bHoleCut);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshInsetTest,
	"PCGUtils.DynMesh.PathToMesh.InsetLeavesABandAndSelectsTheFacesInside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshInsetTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	Settings->bInsetSurface = true;
	Settings->InsetAmount.Constant = 10.0;
	Settings->bOutputInsetSelector = true;

	// A sheet: the whole surface is inset.
	{
		const FPCGDataCollection Output = RunTagged(Settings, {{MakeSquarePath(50.0), TEXT("Floor")}});
		const FPCGTaggedData* MeshData = MeshOutput(Output);
		UTEST_NOT_NULL("One mesh", MeshData);
		const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(*MeshData);
		UTEST_TRUE("The outline is unchanged", FMath::IsNearlyEqual(AreaOf(*Mesh), 100.0 * 100.0, 1.0));
		UTEST_TRUE("No degenerate topology", HasNoDegenerateTopology(*Mesh));

		const UPCGDynamicMeshSelectionData* Inside = SelectionOf(Output, TEXT("Inset"));
		UTEST_NOT_NULL("One selection tagged Inset", Inside);
		UTEST_TRUE("It also carries the mesh's tag", Output.TaggedData.ContainsByPredicate([](const FPCGTaggedData& Tagged)
		{
			return Tagged.Pin == PCGDynMeshPathToMeshConstants::SelectionsPin && Tagged.Tags.Contains(TEXT("Floor"));
		}));
		const TArray<int32> Faces = SelectedTriangles(Inside);
		UTEST_TRUE("The faces inside are the square less a band of 10", FMath::IsNearlyEqual(AreaOf(*Mesh, &Faces), 80.0 * 80.0, 1.0));
	}

	// A solid with a hole: only the side the faces point toward is inset, and the band also runs round the hole.
	{
		Settings->Thickness.Constant = 30.0;
		Settings->bHasHolePaths = true;
		const FPCGDataCollection Output = RunTagged(Settings, {{MakeSquarePath(50.0), FString()}, {MakeSquarePath(10.0), TEXT("Hole")}});
		const FPCGTaggedData* MeshData = MeshOutput(Output);
		UTEST_NOT_NULL("One mesh", MeshData);
		const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(*MeshData);
		UTEST_TRUE("The solid is closed", Mesh->IsClosed());
		UTEST_TRUE("No degenerate topology", HasNoDegenerateTopology(*Mesh));
		FTransform Frame;
		UTEST_TRUE("MeshTransform is written", ReadMeshTransform(*MeshData, Frame));

		const UPCGDynamicMeshSelectionData* Inside = SelectionOf(Output, TEXT("Inset"));
		UTEST_NOT_NULL("One selection tagged Inset", Inside);
		const TArray<int32> Faces = SelectedTriangles(Inside);
		// Outline in by 10 (80 x 80), hole out by 10 (40 x 40).
		UTEST_TRUE("The faces inside are 80x80 less 40x40", FMath::IsNearlyEqual(AreaOf(*Mesh, &Faces), 80.0 * 80.0 - 40.0 * 40.0, 2.0));
		for (const int32 TriangleID : Faces)
		{
			UTEST_TRUE("Every inset face is on the top", Frame.TransformVectorNoScale(Mesh->GetTriNormal(TriangleID)).Z > 0.9
				&& FMath::IsNearlyEqual(Frame.TransformPosition(Mesh->GetTriCentroid(TriangleID)).Z, SquareCenter.Z + 30.0, 0.1));
		}
	}

	// Too wide an inset still makes a mesh, and says so.
	{
		Settings->Thickness.Constant = 0.0;
		Settings->bHasHolePaths = false;
		Settings->InsetAmount.Constant = 80.0;
		AddExpectedMessage(TEXT("is too wide for this shape"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		UTEST_NOT_NULL("One mesh", MeshOutput(RunTagged(Settings, {{MakeSquarePath(50.0), FString()}})));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshVertexDataTest,
	"PCGUtils.DynMesh.PathToMesh.PointColorsAndWeightsReachTheVertices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshVertexDataTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	const TArray<FVector4> CornerColors = {FVector4(1, 0, 0, 1), FVector4(0, 1, 0, 1), FVector4(0, 0, 1, 1), FVector4(1, 1, 0, 1)};
	UPCGPointArrayData* Path = MakeSquarePath(50.0);
	{
		TPCGValueRange<FVector4> Colors = Path->GetColorValueRange();
		TPCGValueRange<int64> Entries = Path->GetMetadataEntryValueRange();
		FPCGMetadataAttribute<double>* Wear = Path->MutableMetadata()->CreateAttribute<double>(TEXT("Wear"), 0.0, true, false);
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Colors[Index] = CornerColors[Index];
			Path->MutableMetadata()->InitializeOnSet(Entries[Index]);
			Wear->SetValue(Entries[Index], 0.25 * Index);
		}
	}

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	Settings->VertexWeightAttributes = {TEXT("Wear")};
	Settings->Thickness.Constant = 30.0;
	Settings->bOutputPathVertSelector = true;
	const FPCGDataCollection Output = RunTagged(Settings, {{Path, FString()}});
	const FPCGTaggedData* MeshData = MeshOutput(Output);
	UTEST_NOT_NULL("One mesh", MeshData);
	const UE::Geometry::FDynamicMesh3* Mesh = MeshOf(*MeshData);
	FTransform Frame;
	UTEST_TRUE("MeshTransform is written", ReadMeshTransform(*MeshData, Frame));

	const UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh->HasAttributes() ? Mesh->Attributes()->PrimaryColors() : nullptr;
	UTEST_NOT_NULL("The mesh has vertex colors", Colors);
	UTEST_EQUAL("One weight map", Mesh->Attributes()->NumWeightLayers(), 1);
	const UE::Geometry::FDynamicMeshWeightAttribute* Wear = Mesh->Attributes()->GetWeightLayer(0);
	UTEST_TRUE("The weight map has the attribute's name", Wear->GetName() == FName(TEXT("Wear")));

	// Every vertex of the solid, on either side, sits above or at a corner and carries that corner's values.
	const TArray<FVector> Square = MakeSquare(50.0, false);
	int32 Checked = 0;
	for (const int32 TriangleID : Mesh->TriangleIndicesItr())
	{
		const UE::Geometry::FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
		const UE::Geometry::FIndex3i Elements = Colors->GetTriangle(TriangleID);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector World = Frame.TransformPosition(Mesh->GetVertex(Triangle[Corner]));
			for (int32 Index = 0; Index < 4; ++Index)
			{
				if (FVector2D(World - Square[Index]).Size() < 0.5)
				{
					UTEST_TRUE("A vertex has its path point's color", FVector4(Colors->GetElement(Elements[Corner])).Equals(CornerColors[Index], 1e-4));
					float Weight = -1.0f;
					Wear->GetValue(Triangle[Corner], &Weight);
					UTEST_TRUE("A vertex has its path point's weight", FMath::IsNearlyEqual(Weight, 0.25f * Index, 1e-4f));
					++Checked;
				}
			}
		}
	}
	UTEST_EQUAL("Every triangle corner was at a path point", Checked, Mesh->TriangleCount() * 3);

	const UPCGDynamicMeshSelectionData* PathVerts = SelectionOf(Output, TEXT("PathVerts"));
	UTEST_NOT_NULL("One selection tagged PathVerts", PathVerts);
	UTEST_TRUE("It is a vertex selection", PathVerts->GetSelection().ElementType == UE::Geometry::EGeometryElementType::Vertex);
	UTEST_EQUAL("One vertex per path point", PathVerts->GetSelection().Selection.Num(), 4);
	for (const uint64 Encoded : PathVerts->GetSelection().Selection)
	{
		const FVector World = Frame.TransformPosition(Mesh->GetVertex(UE::Geometry::FGeoSelectionID(Encoded).GeometryID));
		UTEST_TRUE("The selected vertices are on the path's side of the solid", FMath::IsNearlyEqual(World.Z, SquareCenter.Z, 0.01));
	}

	// Off: the mesh carries neither.
	Settings->bForwardPointAttributesToVertices = false;
	const FPCGDataCollection Plain = RunTagged(Settings, {{Path, FString()}});
	const UE::Geometry::FDynamicMesh3* PlainMesh = MeshOf(*MeshOutput(Plain));
	UTEST_TRUE("No vertex colors when off", !PlainMesh->Attributes()->HasPrimaryColors());
	UTEST_EQUAL("No weight maps when off", PlainMesh->Attributes()->NumWeightLayers(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPathToMeshIgnoreOpenTest,
	"PCGUtils.DynMesh.PathToMesh.IgnoreOpenPathsSkipsThemAndThePinFollowsTheSelectionOutputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPathToMeshIgnoreOpenTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPathToMeshTests;

	UPCGDynMeshPathToMeshSettings* Settings = NewObject<UPCGDynMeshPathToMeshSettings>();
	UTEST_EQUAL("By default an open path is filled as closed", Run(Settings, {MakePath(false, false)}).TaggedData.Num(), 1);
	Settings->bIgnoreOpenPaths = true;
	UTEST_EQUAL("With Ignore Open Paths it makes no mesh, and no message", Run(Settings, {MakePath(false, false)}).TaggedData.Num(), 0);
	UTEST_EQUAL("A closed path is not affected", Run(Settings, {MakePath(false, true)}).TaggedData.Num(), 1);
	UTEST_EQUAL("A path without the flag counts as closed", Run(Settings, {MakePath(false, TOptional<bool>())}).TaggedData.Num(), 1);

	auto HasSelectionsPin = [](const UPCGDynMeshPathToMeshSettings* In)
	{
		return In->AllOutputPinProperties().ContainsByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == PCGDynMeshPathToMeshConstants::SelectionsPin; });
	};
	UTEST_FALSE("No Selections pin by default", HasSelectionsPin(Settings));
	Settings->bOutputPathVertSelector = true;
	UTEST_TRUE("A Selection Output adds the Selections pin", HasSelectionsPin(Settings));
	return true;
}

#endif
