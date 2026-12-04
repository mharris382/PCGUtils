#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Elements/PCGPathOffset.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

namespace PCGPathOffsetTests
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

class FExecute : public FPCGPathOffsetElement
{
public:
	using FPCGPathOffsetElement::ExecuteInternal;
};

/** Points at Positions; element attributes Weight (float, interpolates) = Weights[i] and Label (string) = "P<i>". */
UPCGPointArrayData* MakePath(const TArray<FVector>& Positions, TOptional<bool> Closed = {}, const TArray<float>& Weights = {})
{
	auto* Points = NewObject<UPCGPointArrayData>();
	Points->SetNumPoints(Positions.Num());
	Points->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::MetadataEntry);
	auto* Elements = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
	auto* Weight = Elements->CreateAttribute<float>(TEXT("Weight"), -1.0f, /*bAllowsInterpolation=*/true);
	auto* Label = Elements->CreateAttribute<FString>(TEXT("Label"), TEXT("Default"), false);
	auto* DataDomain = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	const PCGMetadataEntryKey DataKey = DataDomain->AddEntry();
	DataDomain->CreateAttribute<int32>(TEXT("Owner"), 0, false)->SetValue(DataKey, 7);
	if (Closed.IsSet())
	{
		DataDomain->CreateAttribute<bool>(TEXT("IsClosed"), false, false)->SetValue(DataKey, Closed.GetValue());
	}
	auto Keys = Points->GetMetadataEntryValueRange();
	auto Transforms = Points->GetTransformValueRange();
	for (int32 I = 0; I < Positions.Num(); ++I)
	{
		Keys[I] = Elements->AddEntry();
		Weight->SetValue(Keys[I], Weights.IsValidIndex(I) ? Weights[I] : static_cast<float>(I));
		Label->SetValue(Keys[I], FString::Printf(TEXT("P%d"), I));
		Transforms[I] = FTransform(Positions[I]);
	}
	return Points;
}

TArray<FVector> Square(double Size, bool bClockwise = false)
{
	TArray<FVector> Out = {FVector(0, 0, 0), FVector(Size, 0, 0), FVector(Size, Size, 0), FVector(0, Size, 0)};
	if (bClockwise)
	{
		Algo::Reverse(Out);
	}
	return Out;
}

struct FRun
{
	FPCGContext Context;
	TArray<const UPCGPointArrayData*> Outputs;
	TArray<FPCGTaggedData> Tagged;
};

void Run(FRun& Result, UPCGPathOffsetSettings* Settings, const TArray<UPCGData*>& Inputs)
{
	Result.Context.InputData.TaggedData.Emplace_GetRef().Data = Settings;
	for (UPCGData* Input : Inputs)
	{
		FPCGTaggedData& In = Result.Context.InputData.TaggedData.Emplace_GetRef();
		In.Data = Input;
		In.Pin = PCGPinConstants::DefaultInputLabel;
		In.Tags.Add(TEXT("KeepMe"));
	}
	FExecute().ExecuteInternal(&Result.Context);
	for (const FPCGTaggedData& Out : Result.Context.OutputData.TaggedData)
	{
		Result.Tagged.Add(Out);
		Result.Outputs.Add(Cast<UPCGPointArrayData>(Out.Data));
	}
}

TArray<FVector> Positions(const UPCGBasePointData* Data)
{
	TArray<FVector> Out;
	for (const FTransform& T : Data->GetConstTransformValueRange())
	{
		Out.Add(T.GetLocation());
	}
	return Out;
}

FBox Bounds(const TArray<FVector>& Points)
{
	return FBox(Points);
}

double SignedAreaXY(const TArray<FVector>& Points)
{
	double Area = 0.0;
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		const FVector& A = Points[I];
		const FVector& B = Points[(I + 1) % Points.Num()];
		Area += A.X * B.Y - B.X * A.Y;
	}
	return 0.5 * Area;
}

/** Distance from P to the boundary of the axis-aligned square [0, Size]^2 (P outside or on it). */
double DistanceToSquare(const FVector& P, double Size)
{
	const double DX = FMath::Max3(-P.X, 0.0, P.X - Size);
	const double DY = FMath::Max3(-P.Y, 0.0, P.Y - Size);
	return FMath::Sqrt(DX * DX + DY * DY);
}

template <typename T>
TOptional<T> ReadData(const UPCGData* Data, FName Name)
{
	const FPCGMetadataDomain* Domain = Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data);
	const FPCGMetadataAttribute<T>* Attribute = Domain ? Domain->GetConstTypedAttribute<T>(Name) : nullptr;
	if (!Attribute)
	{
		return {};
	}
	return Attribute->GetValueFromItemKey(Domain->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey);
}

template <typename T>
T ReadPoint(const UPCGBasePointData* Data, FName Name, int32 Index)
{
	const FPCGMetadataAttribute<T>* Attribute = Data->ConstMetadata()->GetConstTypedAttribute<T>(Name);
	check(Attribute);
	return Attribute->GetValueFromItemKey(Data->GetConstMetadataEntryValueRange()[Index]);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetSquareMitreTest, "PCGUtils.Path.Offset.SquareMitreGrowsEachSideByTwiceDistance", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetSquareMitreTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	for (const bool bClockwise : {false, true})
	{
		const TCHAR* Winding = bClockwise ? TEXT("clockwise") : TEXT("counter-clockwise");
		UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
		Settings->Distance.Constant = 10.0;
		FRun Result;
		Run(Result, Settings, {MakePath(Square(100.0, bClockwise), true)});
		if (!TestEqual(*FString::Printf(TEXT("%s: one output"), Winding), Result.Outputs.Num(), 1) || !Result.Outputs[0]) { continue; }
		const TArray<FVector> Points = Positions(Result.Outputs[0]);
		TestEqual(*FString::Printf(TEXT("%s: four mitred corners"), Winding), Points.Num(), 4);
		const FBox Box = Bounds(Points);
		TestEqual(*FString::Printf(TEXT("%s: grows outward whatever the winding (min)"), Winding), Box.Min, FVector(-10, -10, 0), 1e-6);
		TestEqual(*FString::Printf(TEXT("%s: grows outward whatever the winding (max)"), Winding), Box.Max, FVector(110, 110, 0), 1e-6);
		TestEqual(*FString::Printf(TEXT("%s: side is 100 + 2 x 10"), Winding), Box.GetSize().X, 120.0, 1e-6);
		TestEqual(*FString::Printf(TEXT("%s: output keeps the input's winding"), Winding), SignedAreaXY(Points) < 0.0, bClockwise);
		TestTrue(*FString::Printf(TEXT("%s: tag kept"), Winding), Result.Tagged[0].Tags.Contains(TEXT("KeepMe")));
		TestEqual(*FString::Printf(TEXT("%s: IsClosed written true"), Winding), ReadData<bool>(Result.Outputs[0], TEXT("IsClosed")).Get(false), true);
	}
	// Inward the same way: a 100 square shrunk by 10 is the 10..90 square.
	UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
	Settings->Distance.Constant = -10.0;
	Settings->ClosedMode = EPCGUtilsPathClosedMode::Closed;
	FRun Result;
	Run(Result, Settings, {MakePath(Square(100.0, true))});
	if (TestEqual(TEXT("Inset: one output"), Result.Outputs.Num(), 1) && Result.Outputs[0])
	{
		const FBox Box = Bounds(Positions(Result.Outputs[0]));
		TestEqual(TEXT("Inset min"), Box.Min, FVector(10, 10, 0), 1e-6);
		TestEqual(TEXT("Inset max"), Box.Max, FVector(90, 90, 0), 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetRoundTest, "PCGUtils.Path.Offset.RoundCornersAreArcsOfRadiusDistance", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetRoundTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
	Settings->Distance.Constant = 10.0;
	Settings->Join = EPCGUtilsPathOffsetJoin::Round;
	Settings->RoundSegmentsPerQuarter = 8;
	FRun Result;
	Run(Result, Settings, {MakePath(Square(100.0), true)});
	if (!TestEqual(TEXT("One output"), Result.Outputs.Num(), 1) || !Result.Outputs[0]) { return false; }
	const TArray<FVector> Points = Positions(Result.Outputs[0]);
	double Worst = 0.0;
	int32 InCorner = 0;
	for (const FVector& P : Points)
	{
		Worst = FMath::Max(Worst, FMath::Abs(DistanceToSquare(P, 100.0) - 10.0));
		InCorner += (P.X > 100.0 + 1e-6 && P.Y > 100.0 + 1e-6) ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("Every point is 10 from the square: on an edge's offset line or a corner arc (worst error %g)"), Worst), Worst < 1e-3);
	TestTrue(FString::Printf(TEXT("8 segments per quarter: at least 7 points strictly inside each corner arc (%d in the top-right)"), InCorner), InCorner >= 7);
	TestTrue(FString::Printf(TEXT("And not many more (%d in the top-right)"), InCorner), InCorner <= 9);
	const FBox Box = Bounds(Points);
	TestEqual(TEXT("Bounds still grow by 10 (min)"), Box.Min, FVector(-10, -10, 0), 1e-3);
	TestEqual(TEXT("Bounds still grow by 10 (max)"), Box.Max, FVector(110, 110, 0), 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetEmptyTest, "PCGUtils.Path.Offset.InsetPastHalfWidthEmitsNothingAndWarns", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetEmptyTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
	Settings->Distance.Constant = -60.0;
	AddExpectedMessage(TEXT("input 1: offsetting by -60 left nothing"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	FRun Result;
	// Input 0 is fine (a 200 square shrinks to 80); input 1 (a 100 square) vanishes.
	Run(Result, Settings, {MakePath(Square(200.0), true), MakePath(Square(100.0), true)});
	TestEqual(TEXT("Only the surviving input emits"), Result.Outputs.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetSplitTest, "PCGUtils.Path.Offset.DumbbellInsetSplitsIntoTwoPaths", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetSplitTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	// Two 100 squares joined by a 20 wide neck. Shrinking by 15 pinches the neck off.
	const TArray<FVector> Dumbbell = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 40, 0), FVector(200, 40, 0), FVector(200, 0, 0),
		FVector(300, 0, 0), FVector(300, 100, 0), FVector(200, 100, 0), FVector(200, 60, 0), FVector(100, 60, 0), FVector(100, 100, 0), FVector(0, 100, 0)};
	UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
	Settings->Distance.Constant = -15.0;
	Settings->bOutputPieceIndex = true;
	FRun Result;
	Run(Result, Settings, {MakePath(Dumbbell, true)});
	if (!TestEqual(TEXT("Two paths"), Result.Outputs.Num(), 2)) { return false; }
	TArray<FBox> Boxes;
	TArray<int32> Pieces;
	for (const UPCGPointArrayData* Out : Result.Outputs)
	{
		if (!TestNotNull(TEXT("Point output"), Out)) { return false; }
		Boxes.Add(Bounds(Positions(Out)));
		Pieces.Add(ReadData<int32>(Out, TEXT("PieceIndex")).Get(-1));
		TestEqual(TEXT("Each piece closed"), ReadData<bool>(Out, TEXT("IsClosed")).Get(false), true);
		TestEqual(TEXT("Each piece keeps @Data.Owner"), ReadData<int32>(Out, TEXT("Owner")).Get(-1), 7);
	}
	Boxes.Sort([](const FBox& A, const FBox& B) { return A.Min.X < B.Min.X; });
	Pieces.Sort();
	TestEqual(TEXT("Left square shrunk (min)"), Boxes[0].Min, FVector(15, 15, 0), 1e-6);
	TestEqual(TEXT("Left square shrunk (max)"), Boxes[0].Max, FVector(85, 85, 0), 1e-6);
	TestEqual(TEXT("Right square shrunk (min)"), Boxes[1].Min, FVector(215, 15, 0), 1e-6);
	TestEqual(TEXT("Right square shrunk (max)"), Boxes[1].Max, FVector(285, 85, 0), 1e-6);
	TestEqual(TEXT("Piece indices 0 and 1"), Pieces, TArray<int32>({0, 1}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetInheritanceTest, "PCGUtils.Path.Offset.AttributesInterpolateAndDataSurvives", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetInheritanceTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	// A triangle shrunk by 10: the two bottom corners of the result sit above the bottom edge (point 0 to point 1), so
	// their nearest source place is part way along it. Weight runs 0 at point 0 to 10 at point 1, so there it is x / 20.
	const TArray<FVector> Triangle = {FVector(0, 0, 0), FVector(200, 0, 0), FVector(100, 100, 0)};
	for (const EPCGUtilsPathOffsetInheritance Mode : {EPCGUtilsPathOffsetInheritance::Interpolate, EPCGUtilsPathOffsetInheritance::Nearest, EPCGUtilsPathOffsetInheritance::None})
	{
		const FString Name = UEnum::GetDisplayValueAsText(Mode).ToString();
		UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
		Settings->Distance.Constant = -10.0;
		Settings->Inheritance = Mode;
		FRun Result;
		Run(Result, Settings, {MakePath(Triangle, true, {0.0f, 10.0f, 20.0f})});
		if (!TestEqual(*(Name + TEXT(": one output")), Result.Outputs.Num(), 1) || !Result.Outputs[0]) { continue; }
		const UPCGPointArrayData* Out = Result.Outputs[0];
		TestTrue(*(Name + TEXT(": tag kept")), Result.Tagged[0].Tags.Contains(TEXT("KeepMe")));
		TestEqual(*(Name + TEXT(": @Data.Owner kept")), ReadData<int32>(Out, TEXT("Owner")).Get(-1), 7);
		const TArray<FVector> Points = Positions(Out);
		TestEqual(*(Name + TEXT(": three corners")), Points.Num(), 3);
		int32 Checked = 0;
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector& P = Points[Index];
			if (P.Y > 50.0)
			{
				continue; // The top corner.
			}
			++Checked;
			const float Weight = ReadPoint<float>(Out, TEXT("Weight"), Index);
			const FString Label = ReadPoint<FString>(Out, TEXT("Label"), Index);
			const bool bNearStart = P.X < 100.0;
			switch (Mode)
			{
			case EPCGUtilsPathOffsetInheritance::Interpolate:
				TestEqual(*FString::Printf(TEXT("%s: Weight at x %.3f blends to x / 20"), *Name, P.X), static_cast<double>(Weight), P.X / 20.0, 1e-3);
				TestEqual(*(Name + TEXT(": Label (a string) comes from the nearer point")), Label, FString(bNearStart ? TEXT("P0") : TEXT("P1")));
				break;
			case EPCGUtilsPathOffsetInheritance::Nearest:
				TestEqual(*(Name + TEXT(": Weight from the nearer point")), Weight, bNearStart ? 0.0f : 10.0f);
				TestEqual(*(Name + TEXT(": Label from the nearer point")), Label, FString(bNearStart ? TEXT("P0") : TEXT("P1")));
				break;
			default:
				TestEqual(*(Name + TEXT(": Weight is the attribute default")), Weight, -1.0f);
				TestEqual(*(Name + TEXT(": Label is the attribute default")), Label, FString(TEXT("Default")));
				break;
			}
		}
		TestEqual(*(Name + TEXT(": both bottom corners checked")), Checked, 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetTiltedTest, "PCGUtils.Path.Offset.TiltedPathStaysOnItsPlane", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetTiltedTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	// A 100 square tilted 30 degrees about X: in-plane axes X and (0, cos 30, sin 30), normal (0, -sin 30, cos 30).
	const double C = FMath::Cos(FMath::DegreesToRadians(30.0)), S = FMath::Sin(FMath::DegreesToRadians(30.0));
	const FVector AxisV(0, C, S), PlaneN(0, -S, C);
	TArray<FVector> Tilted;
	for (const FVector& P : Square(100.0))
	{
		Tilted.Add(FVector(P.X, 0, 0) + AxisV * P.Y + FVector(0, 0, 40));
	}
	for (const EPCGUtilsPathOffsetPlane Plane : {EPCGUtilsPathOffsetPlane::FitToPoints, EPCGUtilsPathOffsetPlane::Normal})
	{
		const FString Name = UEnum::GetDisplayValueAsText(Plane).ToString();
		UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
		Settings->Distance.Constant = 10.0;
		Settings->Plane = Plane;
		Settings->PlaneNormal = Plane == EPCGUtilsPathOffsetPlane::Normal ? PlaneN * 3.0 : FVector::UpVector;
		FRun Result;
		Run(Result, Settings, {MakePath(Tilted, true)});
		if (!TestEqual(*(Name + TEXT(": one output")), Result.Outputs.Num(), 1) || !Result.Outputs[0]) { continue; }
		const TArray<FVector> Points = Positions(Result.Outputs[0]);
		TestEqual(*(Name + TEXT(": four corners")), Points.Num(), 4);
		double OffPlane = 0.0, MinU = 1e9, MaxU = -1e9, MinV = 1e9, MaxV = -1e9;
		for (const FVector& P : Points)
		{
			const FVector Local = P - FVector(0, 0, 40);
			OffPlane = FMath::Max(OffPlane, FMath::Abs(FVector::DotProduct(Local, PlaneN)));
			MinU = FMath::Min(MinU, Local.X); MaxU = FMath::Max(MaxU, Local.X);
			const double V = FVector::DotProduct(Local, AxisV);
			MinV = FMath::Min(MinV, V); MaxV = FMath::Max(MaxV, V);
		}
		TestTrue(*FString::Printf(TEXT("%s: every point on the tilted plane (worst %g)"), *Name, OffPlane), OffPlane < 1e-6);
		TestEqual(*(Name + TEXT(": grows 10 along X (min)")), MinU, -10.0, 1e-6);
		TestEqual(*(Name + TEXT(": grows 10 along X (max)")), MaxU, 110.0, 1e-6);
		TestEqual(*(Name + TEXT(": grows 10 up the slope (min)")), MinV, -10.0, 1e-6);
		TestEqual(*(Name + TEXT(": grows 10 up the slope (max)")), MaxV, 110.0, 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetOpenTest, "PCGUtils.Path.Offset.OpenPathParallelRightOfTravelAndOutline", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetOpenTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	// Along +X to (100, 0), then +Y to (100, 100), rising 50 on the second leg. Right of +X travel is +Y.
	const TArray<FVector> L = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 100, 50)};
	auto Parallel = [&](double Distance) -> TArray<FVector>
	{
		UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
		Settings->Distance.Constant = Distance;
		FRun Result;
		Run(Result, Settings, {MakePath(L)});
		return Result.Outputs.Num() == 1 && Result.Outputs[0] ? Positions(Result.Outputs[0]) : TArray<FVector>();
	};
	const TArray<FVector> Right = Parallel(10.0);
	if (TestEqual(TEXT("Right: three points"), Right.Num(), 3))
	{
		TestEqual(TEXT("Right: start is 10 to the right of +X travel (+Y)"), Right[0], FVector(0, 10, 0), 1e-6);
		TestEqual(TEXT("Right: inner corner where the offset legs cross"), Right[1], FVector(90, 10, 0), 1e-6);
		TestEqual(TEXT("Right: end is 10 to the right of +Y travel (-X), at the end's height"), Right[2], FVector(90, 100, 50), 1e-6);
	}
	const TArray<FVector> Left = Parallel(-10.0);
	if (TestEqual(TEXT("Left: three points"), Left.Num(), 3))
	{
		TestEqual(TEXT("Left: start"), Left[0], FVector(0, -10, 0), 1e-6);
		TestEqual(TEXT("Left: outer corner mitred"), Left[1], FVector(110, -10, 0), 1e-6);
		TestEqual(TEXT("Left: end"), Left[2], FVector(110, 100, 50), 1e-6);
	}

	for (const EPCGUtilsPathOffsetOutlineEnds Ends : {EPCGUtilsPathOffsetOutlineEnds::Butt, EPCGUtilsPathOffsetOutlineEnds::Round})
	{
		const FString Name = UEnum::GetDisplayValueAsText(Ends).ToString();
		UPCGPathOffsetSettings* Settings = NewObject<UPCGPathOffsetSettings>();
		Settings->Distance.Constant = 10.0;
		Settings->OpenPathMode = EPCGUtilsPathOffsetOpenMode::Outline;
		Settings->OutlineEnds = Ends;
		FRun Result;
		Run(Result, Settings, {MakePath({FVector(0, 0, 0), FVector(100, 0, 0)}, false)});
		if (!TestEqual(*(Name + TEXT(": one outline")), Result.Outputs.Num(), 1) || !Result.Outputs[0]) { continue; }
		const FBox Box = Bounds(Positions(Result.Outputs[0]));
		const double EndReach = Ends == EPCGUtilsPathOffsetOutlineEnds::Butt ? 0.0 : 10.0;
		TestEqual(*(Name + TEXT(": outline min")), Box.Min, FVector(-EndReach, -10, 0), 1e-3);
		TestEqual(*(Name + TEXT(": outline max")), Box.Max, FVector(100 + EndReach, 10, 0), 1e-3);
		TestEqual(*(Name + TEXT(": the outline is marked closed, overriding the input's false")), ReadData<bool>(Result.Outputs[0], TEXT("IsClosed")).Get(false), true);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPathOffsetValidationTest, "PCGUtils.Path.Offset.Validation", PCGPathOffsetTests::Flags)
bool FPCGPathOffsetValidationTest::RunTest(const FString&)
{
	using namespace PCGPathOffsetTests;
	auto Expect = [this](const TCHAR* Message, UPCGPathOffsetSettings* Settings, UPCGData* Input)
	{
		AddExpectedError(Message, EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		FRun Result;
		Run(Result, Settings, {Input});
		TestEqual(*FString::Printf(TEXT("No output after: %s"), Message), Result.Outputs.Num(), 0);
	};
	auto Make = []() { return NewObject<UPCGPathOffsetSettings>(); };
	{
		UPCGPathOffsetSettings* S = Make(); S->MitreLimit = 0.5;
		Expect(TEXT("Mitre Limit is 0.5; it must be 1 or more."), S, MakePath(Square(100), true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->RoundSegmentsPerQuarter = 0;
		Expect(TEXT("Round Segments Per Quarter is 0; it must be 1 or more."), S, MakePath(Square(100), true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->PlaneNormal = FVector::ZeroVector;
		Expect(TEXT("; it must be a finite, non-zero vector."), S, MakePath(Square(100), true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->ClosedAttributeName = NAME_None;
		Expect(TEXT("Closed Attribute Name is None while Closed Mode is From Attribute"), S, MakePath(Square(100), true));
	}
	{
		UPCGPathOffsetSettings* S = Make();
		UPCGPointArrayData* Path = MakePath(Square(100));
		FPCGMetadataDomain* DataDomain = Path->Metadata->GetMetadataDomain(PCGMetadataDomainID::Data);
		DataDomain->CreateAttribute<int32>(TEXT("IsClosed"), 0, false)->SetValue(PCGFirstEntryKey, 1);
		Expect(TEXT("input 0: @Data.IsClosed (Closed Attribute Name) is"), S, Path);
	}
	{
		UPCGPathOffsetSettings* S = Make();
		Expect(TEXT("input 0 is closed and has 2 points; a closed path needs at least 3."), S, MakePath({FVector(0, 0, 0), FVector(100, 0, 0)}, true));
	}
	{
		UPCGPathOffsetSettings* S = Make();
		Expect(TEXT("input 0 is open and has 1 points; an open path needs at least 2."), S, MakePath({FVector(0, 0, 0)}, false));
	}
	{
		UPCGPathOffsetSettings* S = Make();
		Expect(TEXT("input 0 is closed but encloses no area in the offset plane"), S,
			MakePath({FVector(0, 0, 0), FVector(100, 0, 0), FVector(50, 0, 30)}, true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->Plane = EPCGUtilsPathOffsetPlane::FitToPoints;
		Expect(TEXT("input 0: Plane is Fit To Points but its 3 points are in a line"), S,
			MakePath({FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)}, true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->Distance.Input = EPCGUtilsInputValueType::Attribute;
		Expect(TEXT("Distance (input 0): "), S, MakePath(Square(100), true));
	}
	{
		UPCGPathOffsetSettings* S = Make(); S->Distance.Constant = TNumericLimits<double>::Max() * 2.0;
		Expect(TEXT("Distance (input 0) is "), S, MakePath(Square(100), true));
	}
	{
		// Distance 0 is not an error: the input passes through untouched.
		UPCGPathOffsetSettings* S = Make(); S->Distance.Constant = 0.0;
		UPCGPointArrayData* Path = MakePath(Square(100), true);
		FRun Result;
		Run(Result, S, {Path});
		TestTrue(TEXT("Distance 0 forwards the input"), Result.Outputs.Num() == 1 && Result.Outputs[0] == Path);
	}
	return true;
}

#endif
