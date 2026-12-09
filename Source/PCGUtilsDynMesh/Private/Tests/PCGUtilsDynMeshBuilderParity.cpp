// Copyright Max Harris

#include "Tests/PCGUtilsDynMeshBuilderParity.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBuilderParity
{
	namespace
	{
		using namespace UE::Geometry;

		const TCHAR* SeedTagPrefix = TEXT("ParitySeed_");

		FString SeedTag(int32 Index) { return FString::Printf(TEXT("%s%d"), SeedTagPrefix, Index); }

		int32 SeedIndexFromTags(const TSet<FString>& Tags)
		{
			for (const FString& Tag : Tags)
			{
				if (Tag.StartsWith(SeedTagPrefix))
				{
					return FCString::Atoi(*Tag.RightChop(FCString::Strlen(SeedTagPrefix)));
				}
			}
			return INDEX_NONE;
		}

		FName MainInputPin(const UPCGSettings* Settings)
		{
			const FPCGDataTypeIdentifier Mesh(EPCGDataType::DynamicMesh);
			for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
			{
				if (Pin.AllowedTypes.Intersects(Mesh)) { return Pin.Label; }
			}
			return NAME_None;
		}

		/** The process base's Selector pin, or Realize Selection's Selectors pin: the first input typed Selector. */
		FName SelectorInputPin(const UPCGSettings* Settings)
		{
			const FPCGDataTypeIdentifier Selector(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
			for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
			{
				if (Pin.AllowedTypes.Intersects(Selector)) { return Pin.Label; }
			}
			return PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		}

		FName MainOutputPin(const UPCGSettings* Settings)
		{
			const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();
			return Pins.IsEmpty() ? NAME_None : Pins[0].Label;
		}

		/** Runs one node once. Builder and concrete inputs both go on its main pin, tags kept. */
		FPCGDataCollection RunElement(UPCGSettings* Settings, const TArray<FPCGTaggedData>& MainInputs,
			const UPCGUtilsDynMeshSelectionFactoryData* Selector, const TArray<FPCGTaggedData>& ExtraInputs = {},
			UPCGComponent* ExecutionSource = nullptr)
		{
			FPCGDataCollection Input;
			const FName MainPin = MainInputPin(Settings);
			for (const FPCGTaggedData& Main : MainInputs)
			{
				FPCGTaggedData& Tagged = Input.TaggedData.Add_GetRef(Main);
				Tagged.Pin = MainPin;
			}
			if (Selector)
			{
				FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
				Tagged.Data = Selector;
				Tagged.Pin = SelectorInputPin(Settings);
			}
			Input.TaggedData.Append(ExtraInputs);
			Input.TaggedData.Emplace_GetRef().Data = Settings;
			const FPCGElementPtr Element = Settings->GetElement();
			TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, ExecutionSource, nullptr)));
			Context->AsyncState.bIsRunningOnMainThread = true;
			Context->AsyncState.NumAvailableTasks = 1;
			for (int32 Attempt = 0; Attempt < 16; ++Attempt)
			{
				if (Element->Execute(Context.Get())) { return Context->OutputData; }
			}
			return {};
		}

		UPCGPointArrayData* MakeSeeds(const TArray<FTransform>& Transforms, const FBox& Bounds)
		{
			UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
			Seeds->SetNumPoints(Transforms.Num(), /*bInitializeValues=*/false);
			Seeds->AllocateProperties(EPCGPointNativeProperties::All);
			FPCGPointValueRanges Ranges(Seeds, false);
			for (int32 Index = 0; Index < Transforms.Num(); ++Index)
			{
				FPCGPoint Point{};
				Point.Transform = Transforms[Index];
				Point.SetLocalBounds(Bounds);
				Ranges.SetFromPoint(Index, Point);
			}
			return Seeds;
		}

		/**
		 * Realize Builders, per seed, as the node runs it (seed positions taken as they are, no target actor). With
		 * bOneDataset all seeds are one point dataset; otherwise each seed is its own dataset tagged with its index.
		 * Returns one mesh per seed index (null where the seed produced nothing).
		 */
		TArray<const UPCGDynamicMeshData*> Realize(const UPCGUtilsDynMeshBuilderFactoryData* Builder,
			const TArray<FTransform>& Transforms, const FBox& Bounds, bool bOneDataset, TArray<FPCGTaggedData>* OutTagged = nullptr,
			const FOptions* NoSeedsOptions = nullptr)
		{
			TArray<const UPCGDynamicMeshData*> Meshes;
			Meshes.Init(nullptr, Transforms.Num());
			FPCGContext Context;
			if (NoSeedsOptions)
			{
				// One implicit seed: the No Seeds output, tagged as seed 0 so the realised-first run can track it.
				Context.ExecutionSource = NoSeedsOptions->ExecutionSource;
				FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
				BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
				BuilderInput.Data = Builder;
				PCGUtilsDynMeshBuilderRealization::RealizeWithoutSeeds(&Context, NoSeedsOptions->Space,
					EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Builder parity")));
				for (FPCGTaggedData& Output : Context.OutputData.TaggedData)
				{
					Output.Tags.Add(SeedTag(0));
					if (Meshes.IsValidIndex(0)) { Meshes[0] = Cast<UPCGDynamicMeshData>(Output.Data); }
					if (OutTagged) { OutTagged->Add(Output); }
				}
				return Meshes;
			}
			if (bOneDataset)
			{
				FPCGTaggedData& Seeds = Context.InputData.TaggedData.Emplace_GetRef();
				Seeds.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
				Seeds.Data = MakeSeeds(Transforms, Bounds);
			}
			else
			{
				for (int32 Index = 0; Index < Transforms.Num(); ++Index)
				{
					FPCGTaggedData& Seeds = Context.InputData.TaggedData.Emplace_GetRef();
					Seeds.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
					Seeds.Data = MakeSeeds({ Transforms[Index] }, Bounds);
					Seeds.Tags.Add(SeedTag(Index));
				}
			}
			FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
			BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
			BuilderInput.Data = Builder;
			PCGUtilsDynMeshBuilderRealization::Realize(&Context, /*bConvertSeedsToLocalSpace=*/false,
				EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Builder parity")));

			const TArray<FPCGTaggedData>& Outputs = Context.OutputData.TaggedData;
			if (bOneDataset)
			{
				// One output per seed that built, in seed order. Only usable when every seed built.
				if (Outputs.Num() == Transforms.Num())
				{
					for (int32 Index = 0; Index < Outputs.Num(); ++Index) { Meshes[Index] = Cast<UPCGDynamicMeshData>(Outputs[Index].Data); }
				}
				return Meshes;
			}
			for (const FPCGTaggedData& Output : Outputs)
			{
				const int32 Index = SeedIndexFromTags(Output.Tags);
				if (Meshes.IsValidIndex(Index)) { Meshes[Index] = Cast<UPCGDynamicMeshData>(Output.Data); }
				if (OutTagged) { OutTagged->Add(Output); }
			}
			return Meshes;
		}

		const UPCGDynamicMeshData* MeshOf(const UPCGData* Data)
		{
			if (const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data)) { return Selection->GetSourceMeshData(); }
			return Cast<UPCGDynamicMeshData>(Data);
		}

		const FDynamicMesh3* GeometryOf(const UPCGDynamicMeshData* Data)
		{
			const UDynamicMesh* Object = Data ? Data->GetDynamicMesh() : nullptr;
			return Object ? Object->GetMeshPtr() : nullptr;
		}

		const UPCGUtilsDynMeshSelectionFactoryData* ResultSelector(const FPCGDataCollection& Output)
		{
			const TArray<FPCGTaggedData> Values = Output.GetInputsByPin(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
			return Values.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshSelectionFactoryData>(Values[0].Data);
		}

		struct FTri
		{
			FVector3d V[3];
			FVector3d Centroid;
			int32 Group = 0;
			int32 ID = INDEX_NONE;
		};

		TArray<FTri> Triangles(const FDynamicMesh3& Mesh, const TSet<int32>* Only = nullptr)
		{
			TArray<FTri> Result;
			for (const int32 ID : Mesh.TriangleIndicesItr())
			{
				if (Only && !Only->Contains(ID)) { continue; }
				FTri& Tri = Result.Emplace_GetRef();
				Mesh.GetTriVertices(ID, Tri.V[0], Tri.V[1], Tri.V[2]);
				Tri.Centroid = (Tri.V[0] + Tri.V[1] + Tri.V[2]) / 3.0;
				Tri.Group = Mesh.HasTriangleGroups() ? Mesh.GetTriangleGroup(ID) : 0;
				Tri.ID = ID;
			}
			return Result;
		}

		bool SameTriangle(const FTri& A, const FTri& B, double Tolerance)
		{
			// Same corners in the same cyclic order: winding counts, the starting corner does not.
			for (int32 Shift = 0; Shift < 3; ++Shift)
			{
				if (A.V[0].Equals(B.V[Shift], Tolerance) && A.V[1].Equals(B.V[(Shift + 1) % 3], Tolerance) &&
					A.V[2].Equals(B.V[(Shift + 2) % 3], Tolerance)) { return true; }
			}
			return false;
		}

		/** Matches every A triangle to a distinct equal B triangle. OutAToB[i] is the B index or INDEX_NONE. */
		int32 MatchTriangles(const TArray<FTri>& A, const TArray<FTri>& B, double Tolerance, TArray<int32>& OutAToB)
		{
			const double Cell = FMath::Max(Tolerance * 10.0, 0.01);
			auto Key = [Cell](const FVector3d& P) { return FIntVector(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell), FMath::FloorToInt(P.Z / Cell)); };
			TMultiMap<FIntVector, int32> Grid;
			for (int32 Index = 0; Index < B.Num(); ++Index) { Grid.Add(Key(B[Index].Centroid), Index); }
			TBitArray<> Used(false, B.Num());
			OutAToB.Init(INDEX_NONE, A.Num());
			int32 Unmatched = 0;
			for (int32 Index = 0; Index < A.Num(); ++Index)
			{
				const FIntVector Center = Key(A[Index].Centroid);
				for (int32 X = -1; X <= 1 && OutAToB[Index] == INDEX_NONE; ++X)
				for (int32 Y = -1; Y <= 1 && OutAToB[Index] == INDEX_NONE; ++Y)
				for (int32 Z = -1; Z <= 1 && OutAToB[Index] == INDEX_NONE; ++Z)
				{
					TArray<int32> Candidates;
					Grid.MultiFind(Center + FIntVector(X, Y, Z), Candidates);
					for (const int32 Candidate : Candidates)
					{
						if (!Used[Candidate] && SameTriangle(A[Index], B[Candidate], Tolerance))
						{
							Used[Candidate] = true;
							OutAToB[Index] = Candidate;
							break;
						}
					}
				}
				Unmatched += OutAToB[Index] == INDEX_NONE ? 1 : 0;
			}
			return Unmatched;
		}

		/**
		 * Triangles with an exact twin in the same mesh (a mirrored bottom landing on the top, say). Position matching
		 * pairs twins arbitrarily, so their PolyGroups cannot be compared one for one.
		 */
		TBitArray<> CoincidentTriangles(const TArray<FTri>& Tris, double Tolerance)
		{
			TBitArray<> Coincident(false, Tris.Num());
			const double Cell = FMath::Max(Tolerance * 10.0, 0.01);
			auto Key = [Cell](const FVector3d& P) { return FIntVector(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell), FMath::FloorToInt(P.Z / Cell)); };
			TMultiMap<FIntVector, int32> Grid;
			for (int32 Index = 0; Index < Tris.Num(); ++Index) { Grid.Add(Key(Tris[Index].Centroid), Index); }
			for (int32 Index = 0; Index < Tris.Num(); ++Index)
			{
				const FIntVector Center = Key(Tris[Index].Centroid);
				for (int32 X = -1; X <= 1 && !Coincident[Index]; ++X)
				for (int32 Y = -1; Y <= 1 && !Coincident[Index]; ++Y)
				for (int32 Z = -1; Z <= 1 && !Coincident[Index]; ++Z)
				{
					TArray<int32> Candidates;
					Grid.MultiFind(Center + FIntVector(X, Y, Z), Candidates);
					for (const int32 Candidate : Candidates)
					{
						if (Candidate != Index && SameTriangle(Tris[Index], Tris[Candidate], Tolerance)) { Coincident[Index] = true; break; }
					}
				}
			}
			return Coincident;
		}

		/** Same vertex positions at the same IDs and the same triangles at the same IDs (stricter than CompareMeshes). */
		bool SameElementOrder(const FDynamicMesh3& A, const FDynamicMesh3& B, double Tolerance)
		{
			if (A.MaxVertexID() != B.MaxVertexID() || A.MaxTriangleID() != B.MaxTriangleID()) { return false; }
			for (int32 V = 0; V < A.MaxVertexID(); ++V)
			{
				if (A.IsVertex(V) != B.IsVertex(V)) { return false; }
				if (A.IsVertex(V) && !A.GetVertex(V).Equals(B.GetVertex(V), Tolerance)) { return false; }
			}
			for (int32 T = 0; T < A.MaxTriangleID(); ++T)
			{
				if (A.IsTriangle(T) != B.IsTriangle(T)) { return false; }
				if (A.IsTriangle(T) && A.GetTriangle(T) != B.GetTriangle(T)) { return false; }
			}
			return true;
		}

		int32 OpenEdges(const FDynamicMesh3& Mesh)
		{
			int32 Count = 0;
			for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0; }
			return Count;
		}

		bool EvaluateElements(const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGDynamicMeshData* Data,
			EGeometryElementType ElementType, TSet<int32>& OutFaces)
		{
			const FDynamicMesh3* Mesh = GeometryOf(Data);
			if (!Selector || !Mesh) { return false; }
			FPCGUtilsDynMeshSelectionDomain Domain;
			Domain.ElementType = ElementType;
			FPCGUtilsDynMeshSelectionEvaluationContext Context(Data, *Mesh, Domain);
			FGeometrySelection Selection;
			if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Context, nullptr, Selection)) { return false; }
			for (const uint64 Encoded : Selection.Selection)
			{
				const uint32 GeometryID = FGeoSelectionID(Encoded).GeometryID;
				if (ElementType == EGeometryElementType::Edge)
				{
					// An edge selection stores a triangle and one of its three edges, not the edge ID.
					const FMeshTriEdgeID TriEdge(GeometryID);
					if (Mesh->IsTriangle(TriEdge.TriangleID)) { OutFaces.Add(Mesh->GetTriEdge(TriEdge.TriangleID, TriEdge.TriEdgeIndex)); }
					continue;
				}
				OutFaces.Add(GeometryID);
			}
			return true;
		}

		bool EvaluateFaces(const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGDynamicMeshData* Data, TSet<int32>& OutFaces)
		{
			return EvaluateElements(Selector, Data, EGeometryElementType::Face, OutFaces);
		}

		/**
		 * Selected elements as position-only "triangles", so MatchTriangles compares them across meshes: a vertex is its
		 * point three times, an edge its endpoints in a fixed order plus its midpoint, a face its corners.
		 */
		TArray<FTri> ElementShapes(const FDynamicMesh3& Mesh, EGeometryElementType ElementType, const TSet<int32>& IDs)
		{
			if (ElementType == EGeometryElementType::Face) { return Triangles(Mesh, &IDs); }
			TArray<FTri> Result;
			for (const int32 ID : IDs)
			{
				FTri& Tri = Result.Emplace_GetRef();
				Tri.ID = ID;
				if (ElementType == EGeometryElementType::Vertex)
				{
					if (!Mesh.IsVertex(ID)) { Result.Pop(); continue; }
					Tri.V[0] = Tri.V[1] = Tri.V[2] = Mesh.GetVertex(ID);
				}
				else
				{
					if (!Mesh.IsEdge(ID)) { Result.Pop(); continue; }
					const FIndex2i V = Mesh.GetEdgeV(ID);
					FVector3d A = Mesh.GetVertex(V.A), B = Mesh.GetVertex(V.B);
					// Endpoints in a fixed order, deciding on the first axis where they differ by more than float noise.
					const double Noise = 1.e-4;
					const bool bSwap = FMath::Abs(A.X - B.X) > Noise ? A.X > B.X : (FMath::Abs(A.Y - B.Y) > Noise ? A.Y > B.Y : A.Z > B.Z);
					if (bSwap) { Swap(A, B); }
					Tri.V[0] = A; Tri.V[1] = B; Tri.V[2] = (A + B) * 0.5;
				}
				Tri.Centroid = (Tri.V[0] + Tri.V[1] + Tri.V[2]) / 3.0;
			}
			return Result;
		}

		/** The colour at one corner of a triangle: the colour overlay's element, else the vertex colour. */
		bool CornerColor(const FDynamicMesh3& Mesh, int32 TriangleID, int32 Corner, FVector4f& OutColor)
		{
			if (Mesh.HasAttributes() && Mesh.Attributes()->HasPrimaryColors())
			{
				const FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
				const FIndex3i Elements = Colors->GetTriangle(TriangleID);
				if (Elements[Corner] < 0) { return false; }
				OutColor = Colors->GetElement(Elements[Corner]);
				return true;
			}
			if (Mesh.HasVertexColors())
			{
				const FVector3f Color = Mesh.GetVertexColor(Mesh.GetTriangle(TriangleID)[Corner]);
				OutColor = FVector4f(Color.X, Color.Y, Color.Z, 1.0f);
				return true;
			}
			return false;
		}

		/** Compares the corner colours of every matched triangle pair. */
		void CompareColors(const FDynamicMesh3& A, const FDynamicMesh3& B, double Tolerance, TArray<FString>& OutDifferences)
		{
			const TArray<FTri> TrisA = Triangles(A), TrisB = Triangles(B);
			TArray<int32> AToB;
			MatchTriangles(TrisA, TrisB, Tolerance, AToB);
			const TBitArray<> TwinA = CoincidentTriangles(TrisA, Tolerance);
			int32 Differing = 0, Missing = 0, Compared = 0;
			FString First;
			for (int32 Index = 0; Index < TrisA.Num(); ++Index)
			{
				if (AToB[Index] == INDEX_NONE || TwinA[Index]) { continue; }
				const FTri& TA = TrisA[Index];
				const FTri& TB = TrisB[AToB[Index]];
				int32 Shift = 0;
				for (; Shift < 3; ++Shift) { if (TA.V[0].Equals(TB.V[Shift], Tolerance)) { break; } }
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					FVector4f ColorA, ColorB;
					const bool bA = CornerColor(A, TA.ID, Corner, ColorA);
					const bool bB = CornerColor(B, TB.ID, (Corner + Shift) % 3, ColorB);
					++Compared;
					if (bA != bB) { ++Missing; continue; }
					if (bA && !ColorA.Equals(ColorB, 1.e-3f))
					{
						if (First.IsEmpty())
						{
							First = FString::Printf(TEXT("first at (%s): Builder %s, realised first %s"), *TA.V[Corner].ToString(),
								*FLinearColor(ColorA).ToString(), *FLinearColor(ColorB).ToString());
						}
						++Differing;
					}
				}
			}
			if (Missing > 0) { OutDifferences.Add(FString::Printf(TEXT("%d of %d corners have a colour in only one mesh"), Missing, Compared)); }
			if (Differing > 0) { OutDifferences.Add(FString::Printf(TEXT("%d of %d corner colours differ, %s"), Differing, Compared, *First)); }
		}

		const UPCGUtilsDynMeshSelectionFactoryData* TaggedSelector(const FPCGDataCollection& Output, FName Pin, const FString& Tag)
		{
			for (const FPCGTaggedData& Value : Output.GetInputsByPin(Pin))
			{
				if (Tag.IsEmpty() || Value.Tags.Contains(Tag))
				{
					if (const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Value.Data)) { return Selector; }
				}
			}
			return nullptr;
		}

		FString DescribeSelector(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
		{
			if (!Selector) { return TEXT("none"); }
			FString Name = Selector->GetClass()->GetName();
			Name.RemoveFromStart(TEXT("PCGDynMesh"));
			Name.RemoveFromStart(TEXT("PCGUtilsDynMesh"));
			Name.RemoveFromEnd(TEXT("FactoryData"));
			Name.RemoveFromEnd(TEXT("SelectionFactory"));
			Name.RemoveFromEnd(TEXT("Selection"));
			// AND / OR / NOT live in PCGUtilsSelectors; they name themselves and list their operands.
			const FString Composition = Selector->GetCompositionLabel();
			if (!Composition.IsEmpty())
			{
				TArray<const UPCGUtilsDynMeshSelectionFactoryData*> ChildSelectors;
				Selector->GetChildSelectors(ChildSelectors);
				TArray<FString> Children;
				for (const UPCGUtilsDynMeshSelectionFactoryData* Child : ChildSelectors) { Children.Add(DescribeSelector(Child)); }
				Name = FString::Printf(TEXT("%s(%s)"), *Composition, *FString::Join(Children, TEXT(", ")));
			}
			return Selector->bInvertSelection ? TEXT("Inverted ") + Name : Name;
		}
	}

	TArray<FTransform> DefaultSeeds()
	{
		return {
			FTransform::Identity,
			FTransform(FRotator(0.0, 37.0, 0.0), FVector(300.0, -120.0, 40.0)),
			FTransform(FRotator(15.0, -70.0, 10.0), FVector(-150.0, 260.0, -30.0), FVector(1.5, 0.8, 1.2)),
		};
	}

	FString DescribeStep(const FStep& Step)
	{
		if (!Step.Label.IsEmpty()) { return Step.Label; }
		FString Title = Step.Settings ? Step.Settings->GetDefaultNodeTitle().ToString() : TEXT("(null)");
		Title.RemoveFromStart(TEXT("DynMesh | "));
		const FString Selector = Step.SelectorFromResultOfStep != INDEX_NONE
			? FString::Printf(TEXT("Result of step %d"), Step.SelectorFromResultOfStep + 1) : DescribeSelector(Step.Selector);
		return FString::Printf(TEXT("%s [%s]"), *Title, *Selector);
	}

	bool FReport::Matches() const
	{
		for (const FSeedResult& Seed : Seeds) { if (!Seed.Differences.IsEmpty()) { return false; } }
		return true;
	}

	bool FReport::BothEmpty() const
	{
		for (const FSeedResult& Seed : Seeds)
		{
			if (Seed.bImmediateProduced || (Seed.bBuilderProduced && !Seed.bFailedSeedEmittedEmpty)) { return false; }
		}
		return true;
	}

	FString FReport::Summary() const
	{
		TArray<FString> Lines;
		for (int32 Index = 0; Index < Seeds.Num(); ++Index)
		{
			const FSeedResult& Seed = Seeds[Index];
			if (Seed.Differences.IsEmpty()) { continue; }
			Lines.Add(FString::Printf(TEXT("seed %d (Builder %d tris, realised first %d tris): %s"), Index,
				Seed.BuilderTriangles, Seed.ImmediateTriangles, *FString::Join(Seed.Differences, TEXT("; "))));
		}
		return Lines.IsEmpty() ? TEXT("match") : FString::Join(Lines, TEXT(" | "));
	}

	bool CompareMeshes(const FDynamicMesh3& A, const FDynamicMesh3& B, double Tolerance, TArray<FString>& OutDifferences)
	{
		const int32 Before = OutDifferences.Num();
		if (A.VertexCount() != B.VertexCount())
		{
			OutDifferences.Add(FString::Printf(TEXT("vertex count %d vs %d"), A.VertexCount(), B.VertexCount()));
		}
		if (A.TriangleCount() != B.TriangleCount())
		{
			OutDifferences.Add(FString::Printf(TEXT("triangle count %d vs %d"), A.TriangleCount(), B.TriangleCount()));
		}
		const int32 OpenA = OpenEdges(A), OpenB = OpenEdges(B);
		if (OpenA != OpenB) { OutDifferences.Add(FString::Printf(TEXT("open edges %d vs %d"), OpenA, OpenB)); }

		const TArray<FTri> TrisA = Triangles(A), TrisB = Triangles(B);
		TArray<int32> AToB;
		const int32 Unmatched = MatchTriangles(TrisA, TrisB, Tolerance, AToB);
		if (Unmatched > 0)
		{
			OutDifferences.Add(FString::Printf(TEXT("%d of %d Builder triangles have no equal triangle in the realised-first mesh"), Unmatched, TrisA.Num()));
		}
		if (A.HasTriangleGroups() || B.HasTriangleGroups())
		{
			TMap<int32, int32> GroupAToB, GroupBToA;
			int32 Conflicts = 0;
			const TBitArray<> TwinA = CoincidentTriangles(TrisA, Tolerance), TwinB = CoincidentTriangles(TrisB, Tolerance);
			for (int32 Index = 0; Index < TrisA.Num(); ++Index)
			{
				if (AToB[Index] == INDEX_NONE || TwinA[Index] || TwinB[AToB[Index]]) { continue; }
				const int32 GA = TrisA[Index].Group, GB = TrisB[AToB[Index]].Group;
				const int32* MappedB = GroupAToB.Find(GA);
				const int32* MappedA = GroupBToA.Find(GB);
				if ((MappedB && *MappedB != GB) || (MappedA && *MappedA != GA)) { ++Conflicts; continue; }
				GroupAToB.Add(GA, GB);
				GroupBToA.Add(GB, GA);
			}
			if (Conflicts > 0) { OutDifferences.Add(FString::Printf(TEXT("PolyGroup partition differs on %d triangles"), Conflicts)); }
		}
		return OutDifferences.Num() == Before;
	}

	namespace
	{
		const UPCGUtilsDynMeshSelectionFactoryData* SelectorFor(const FStep& Step, int32 StepIndex,
			const TArray<FPCGDataCollection>& Outputs, const TCHAR* RunName, TArray<FString>* Notes)
		{
			if (Step.SelectorFromResultOfStep == INDEX_NONE) { return Step.Selector; }
			const FName Pin = Step.SelectorSourcePin.IsNone() ? PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin : Step.SelectorSourcePin;
			const UPCGUtilsDynMeshSelectionFactoryData* Result = Outputs.IsValidIndex(Step.SelectorFromResultOfStep)
				? TaggedSelector(Outputs[Step.SelectorFromResultOfStep], Pin, Step.SelectorSourceTag) : nullptr;
			if (!Result && Notes)
			{
				Notes->Add(FString::Printf(TEXT("%s: step %d has no Result to feed step %d"), RunName, Step.SelectorFromResultOfStep + 1, StepIndex + 1));
			}
			return Result;
		}

		const UPCGUtilsDynMeshBuilderFactoryData* BuildChainInternal(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps,
			TArray<FPCGDataCollection>& OutOutputs, TArray<FString>* Notes, UPCGComponent* ExecutionSource = nullptr)
		{
			const UPCGUtilsDynMeshBuilderFactoryData* Chain = Leaf;
			for (int32 StepIndex = 0; StepIndex < Steps.Num() && Chain; ++StepIndex)
			{
				const FStep& Step = Steps[StepIndex];
				FPCGTaggedData In;
				In.Data = Chain;
				TArray<FPCGTaggedData> Extra = Step.ExtraInputs;
				Extra.Append(Step.ExtraBuilderInputs);
				const FPCGDataCollection Output = RunElement(Step.Settings, { In }, SelectorFor(Step, StepIndex, OutOutputs, TEXT("Builder"), Notes), Extra, ExecutionSource);
				const TArray<FPCGTaggedData> Main = Output.GetInputsByPin(MainOutputPin(Step.Settings));
				Chain = Main.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshBuilderFactoryData>(Main[0].Data);
				OutOutputs.Add(Output);
				if (!Chain && Notes) { Notes->Add(FString::Printf(TEXT("Builder: step %d emitted no Builder"), StepIndex + 1)); }
			}
			return Chain;
		}
	}

	const UPCGDynamicMeshData* RealizeWithoutSeeds(const UPCGUtilsDynMeshBuilderFactoryData* Builder,
		EPCGUtilsDynMeshBuilderSpace Space, UPCGComponent* ExecutionSource)
	{
		FOptions Options;
		Options.bNoSeeds = true;
		Options.Space = Space;
		Options.ExecutionSource = ExecutionSource;
		const TArray<const UPCGDynamicMeshData*> Meshes = Realize(Builder, { FTransform::Identity }, FBox(), false, nullptr, &Options);
		return Meshes.IsEmpty() ? nullptr : Meshes[0];
	}

	FPCGDataCollection RunNode(UPCGSettings* Settings, const TArray<FPCGTaggedData>& MainInputs,
		const TArray<FPCGTaggedData>& ExtraInputs, UPCGComponent* ExecutionSource)
	{
		return RunElement(Settings, MainInputs, nullptr, ExtraInputs, ExecutionSource);
	}

	const UPCGUtilsDynMeshBuilderFactoryData* BuildChain(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps,
		TArray<const UPCGUtilsDynMeshSelectionFactoryData*>* OutResultSelectors, UPCGComponent* ExecutionSource)
	{
		TArray<FPCGDataCollection> Outputs;
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChainInternal(Leaf, Steps, Outputs, nullptr, ExecutionSource);
		if (OutResultSelectors)
		{
			OutResultSelectors->Reset();
			for (const FPCGDataCollection& Output : Outputs) { OutResultSelectors->Add(ResultSelector(Output)); }
		}
		return Chain;
	}

	FReport Run(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps, const FOptions& Options)
	{
		FReport Report;
		TArray<FString> StepNames;
		for (const FStep& Step : Steps) { StepNames.Add(DescribeStep(Step)); }
		Report.Chain = TEXT("Leaf -> ") + FString::Join(StepNames, TEXT(" -> "));

		const TArray<FTransform> Transforms = Options.bNoSeeds ? TArray<FTransform>{ FTransform::Identity }
			: Options.SeedTransforms.IsEmpty() ? DefaultSeeds() : Options.SeedTransforms;
		const FOptions* NoSeeds = Options.bNoSeeds ? &Options : nullptr;
		Report.Seeds.SetNum(Transforms.Num());
		if (!Leaf) { Report.Notes.Add(TEXT("no leaf Builder")); return Report; }

		// As a Builder: one deferred chain, realised at the end.
		TArray<FPCGDataCollection> BuilderOutputs;
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChainInternal(Leaf, Steps, BuilderOutputs, &Report.Notes, Options.ExecutionSource);
		const TArray<const UPCGDynamicMeshData*> BuilderMeshes = Chain
			? Realize(Chain, Transforms, Options.SeedBounds, /*bOneDataset=*/false, nullptr, NoSeeds) : TArray<const UPCGDynamicMeshData*>();

		// Realised first: the same nodes on the realised meshes, every seed an input of one node run.
		TArray<FPCGDataCollection> ImmediateOutputs;
		TArray<FPCGTaggedData> Current;
		Realize(Leaf, Transforms, Options.SeedBounds, /*bOneDataset=*/false, &Current, NoSeeds);
		for (int32 StepIndex = 0; StepIndex < Steps.Num() && !Current.IsEmpty(); ++StepIndex)
		{
			const FStep& Step = Steps[StepIndex];
			TArray<FPCGTaggedData> Extra = Step.ExtraInputs;
			for (const FPCGTaggedData& BuilderInput : Step.ExtraBuilderInputs)
			{
				const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(BuilderInput.Data);
				for (const UPCGDynamicMeshData* Mesh : Builder ? Realize(Builder, Transforms, Options.SeedBounds, /*bOneDataset=*/false, nullptr, NoSeeds) : TArray<const UPCGDynamicMeshData*>())
				{
					if (!Mesh) { continue; }
					FPCGTaggedData& Tagged = Extra.Emplace_GetRef(BuilderInput);
					Tagged.Data = Mesh;
				}
			}
			const FPCGDataCollection Output = RunElement(Step.Settings, Current, SelectorFor(Step, StepIndex, ImmediateOutputs, TEXT("Realised first"), &Report.Notes), Extra, Options.ExecutionSource);
			Current = Output.GetInputsByPin(MainOutputPin(Step.Settings));
			ImmediateOutputs.Add(Output);
		}
		TArray<const UPCGDynamicMeshData*> ImmediateMeshes;
		ImmediateMeshes.Init(nullptr, Transforms.Num());
		for (const FPCGTaggedData& Output : Current)
		{
			const int32 Index = SeedIndexFromTags(Output.Tags);
			if (ImmediateMeshes.IsValidIndex(Index)) { ImmediateMeshes[Index] = MeshOf(Output.Data); }
		}

		for (int32 Index = 0; Index < Transforms.Num(); ++Index)
		{
			FSeedResult& Seed = Report.Seeds[Index];
			const UPCGDynamicMeshData* BuilderData = BuilderMeshes.IsValidIndex(Index) ? BuilderMeshes[Index] : nullptr;
			const UPCGDynamicMeshData* ImmediateData = ImmediateMeshes[Index];
			const FDynamicMesh3* BuilderMesh = GeometryOf(BuilderData);
			const FDynamicMesh3* ImmediateMesh = GeometryOf(ImmediateData);
			Seed.bBuilderProduced = BuilderMesh != nullptr;
			Seed.bImmediateProduced = ImmediateMesh != nullptr;
			Seed.BuilderTriangles = BuilderMesh ? BuilderMesh->TriangleCount() : 0;
			Seed.ImmediateTriangles = ImmediateMesh ? ImmediateMesh->TriangleCount() : 0;
			if (!BuilderMesh || !ImmediateMesh)
			{
				if (BuilderMesh && !ImmediateMesh && BuilderMesh->VertexCount() == 0 && BuilderMesh->TriangleCount() == 0)
				{
					// Realize Builders (Per Seed) keeps one output per seed, so a seed whose chain failed (and logged
					// why) yields an empty mesh where the realised node drops its input. Same geometry: none.
					Seed.bFailedSeedEmittedEmpty = true;
					continue;
				}
				if (BuilderMesh != ImmediateMesh)
				{
					Seed.Differences.Add(BuilderMesh ? TEXT("only the Builder produced a mesh") : TEXT("only realising first produced a mesh"));
				}
				continue;
			}
			CompareMeshes(*BuilderMesh, *ImmediateMesh, Options.Tolerance, Seed.Differences);
			Seed.bSameElementOrder = SameElementOrder(*BuilderMesh, *ImmediateMesh, Options.Tolerance);
			if (Options.bCompareVertexColors) { CompareColors(*BuilderMesh, *ImmediateMesh, Options.Tolerance, Seed.Differences); }

			for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex)
			{
				for (const FString& Tag : Options.CompareSelectorOutputTags)
				{
					const UPCGUtilsDynMeshSelectionFactoryData* BuilderSelector = BuilderOutputs.IsValidIndex(StepIndex)
						? TaggedSelector(BuilderOutputs[StepIndex], Options.SelectorOutputPin, Tag) : nullptr;
					const UPCGUtilsDynMeshSelectionFactoryData* ImmediateSelector = ImmediateOutputs.IsValidIndex(StepIndex)
						? TaggedSelector(ImmediateOutputs[StepIndex], Options.SelectorOutputPin, Tag) : nullptr;
					if (!BuilderSelector && !ImmediateSelector) { continue; }
					if (!BuilderSelector || !ImmediateSelector)
					{
						Seed.Differences.Add(FString::Printf(TEXT("step %d %s Selector emitted %s"), StepIndex + 1, *Tag,
							BuilderSelector ? TEXT("only as a Builder") : TEXT("only realised first")));
						continue;
					}
					for (const EGeometryElementType ElementType : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
					{
						const TCHAR* DomainName = ElementType == EGeometryElementType::Vertex ? TEXT("Vertex") : ElementType == EGeometryElementType::Edge ? TEXT("Edge") : TEXT("Face");
						TSet<int32> InBuilder, InImmediate;
						if (!EvaluateElements(BuilderSelector, BuilderData, ElementType, InBuilder) ||
							!EvaluateElements(ImmediateSelector, ImmediateData, ElementType, InImmediate))
						{
							Seed.Differences.Add(FString::Printf(TEXT("step %d %s Selector (%s) could not be evaluated"), StepIndex + 1, *Tag, DomainName));
							continue;
						}
						Seed.SelectedCounts.Add(FString::Printf(TEXT("step %d %s %s"), StepIndex + 1, *Tag, DomainName), InBuilder.Num());
						TArray<int32> AToB;
						const int32 Unmatched = MatchTriangles(ElementShapes(*BuilderMesh, ElementType, InBuilder),
							ElementShapes(*ImmediateMesh, ElementType, InImmediate), Options.Tolerance, AToB);
						if (Unmatched > 0 || InBuilder.Num() != InImmediate.Num())
						{
							Seed.Differences.Add(FString::Printf(TEXT("step %d %s Selector (%s) selects %d as a Builder, %d realised first (%d unmatched)"),
								StepIndex + 1, *Tag, DomainName, InBuilder.Num(), InImmediate.Num(), Unmatched));
						}
					}
				}
			}

			for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex)
			{
				const UPCGUtilsDynMeshSelectionFactoryData* BuilderResult = BuilderOutputs.IsValidIndex(StepIndex) ? ResultSelector(BuilderOutputs[StepIndex]) : nullptr;
				const UPCGUtilsDynMeshSelectionFactoryData* ImmediateResult = ImmediateOutputs.IsValidIndex(StepIndex) ? ResultSelector(ImmediateOutputs[StepIndex]) : nullptr;
				if (!BuilderResult && !ImmediateResult) { continue; }
				if (!BuilderResult || !ImmediateResult)
				{
					Seed.Differences.Add(FString::Printf(TEXT("step %d Result pin emitted in only one run"), StepIndex + 1));
					continue;
				}
				TSet<int32> FacesA, FacesB;
				if (!EvaluateFaces(BuilderResult, BuilderData, FacesA) || !EvaluateFaces(ImmediateResult, ImmediateData, FacesB))
				{
					Seed.Differences.Add(FString::Printf(TEXT("step %d Result selection could not be evaluated"), StepIndex + 1));
					continue;
				}
				TArray<int32> AToB;
				const int32 Unmatched = MatchTriangles(Triangles(*BuilderMesh, &FacesA), Triangles(*ImmediateMesh, &FacesB), Options.Tolerance, AToB);
				if (Unmatched > 0 || FacesA.Num() != FacesB.Num())
				{
					Seed.Differences.Add(FString::Printf(TEXT("step %d Result selects %d faces as a Builder, %d realised first (%d unmatched)"),
						StepIndex + 1, FacesA.Num(), FacesB.Num(), Unmatched));
				}
			}
		}

		if (Options.bCheckSharedSeedRealize && Chain && !Options.bNoSeeds)
		{
			const TArray<const UPCGDynamicMeshData*> Shared = Realize(Chain, Transforms, Options.SeedBounds, /*bOneDataset=*/true);
			for (int32 Index = 0; Index < Transforms.Num(); ++Index)
			{
				const FDynamicMesh3* Alone = GeometryOf(BuilderMeshes.IsValidIndex(Index) ? BuilderMeshes[Index] : nullptr);
				const FDynamicMesh3* Together = GeometryOf(Shared[Index]);
				if (!Alone) { continue; }
				TArray<FString> SharedDifferences;
				if (!Together) { SharedDifferences.Add(TEXT("missing")); }
				else { CompareMeshes(*Together, *Alone, Options.Tolerance, SharedDifferences); }
				if (!SharedDifferences.IsEmpty())
				{
					Report.Seeds[Index].Differences.Add(TEXT("realised with the other seeds in one Seeds dataset it differs from realised alone: ") +
						FString::Join(SharedDifferences, TEXT(", ")));
				}
			}
		}
		return Report;
	}
}

#endif
