// Copyright Max Harris

#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"

#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/InfoTypes.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynamicMeshSelectionBase.h"
#include "Engine/Engine.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Misc/OutputDeviceRedirector.h"
#include "PCGContext.h"
#include "PCGParamData.h"
#include "Settings/PCGUtilsDynMeshSettings.h"
#include "UDynamicMesh.h"
#include "UObject/UnrealType.h"
#include "VectorUtil.h"

namespace PCGUtilsDynMeshDisplay
{
	bool IsBuilderPreviewAuthored()
	{
		return GetDefault<UPCGUtilsDynMeshSettings>()->BuilderPreviewMode == EPCGUtilsDynMeshBuilderPreviewMode::AsAuthored;
	}

	FVector GetBuilderPreviewSeedSize()
	{
		// The settings clamp each axis above 0; a hand-edited ini could still hold less.
		return GetDefault<UPCGUtilsDynMeshSettings>()->BuilderPreviewSeedSize.ComponentMax(FVector(0.01));
	}

	FString DescribeBuilderPreview()
	{
		if (IsBuilderPreviewAuthored())
		{
			return TEXT("as authored, at the origin");
		}
		const FVector Size = GetBuilderPreviewSeedSize();
		return FString::Printf(TEXT("fitted to a %s x %s x %s cm preview seed at the origin"),
			*FString::SanitizeFloat(Size.X, 0), *FString::SanitizeFloat(Size.Y, 0), *FString::SanitizeFloat(Size.Z, 0));
	}

	FPCGUtilsDynMeshBuildContext MakeBuilderPreviewContext(FPCGContext* Context)
	{
		if (IsBuilderPreviewAuthored())
		{
			// Exactly what Copy Builders (No Seeds, Actor Local) builds: leaves at their authored size, unfitted.
			return PCGUtilsDynMeshBuilderRealization::MakeAuthoredBuildContext(
				Context, EPCGUtilsDynMeshBuilderSpace::ActorLocal, FText::FromString(TEXT("Builder preview")));
		}
		// Exactly what Copy Builders builds for one unrotated seed at the origin with these bounds (Convert Seeds To
		// Local Space off): every leaf's Scale To Fit, Justification and Padding apply, as they will on a real seed.
		FPCGUtilsDynMeshBuildContext BuildContext;
		BuildContext.Context = Context;
		const FVector HalfSize = GetBuilderPreviewSeedSize() * 0.5;
		BuildContext.SeedLocalBounds = FBox(-HalfSize, HalfSize);
		BuildContext.SeedIndex = 0;
		return BuildContext;
	}

	using namespace UE::Geometry;

	namespace
	{
		/** How many bound targets are drawn at most; the summary says when there were more. */
		constexpr int32 MaxBoundTargets = 16;

		/**
		 * Collects the warnings and errors logged on this thread while it exists, so a Builder that fails to build can
		 * say why in the viewport and the table. Registered as usable from any thread, so the redirector calls it
		 * synchronously on the logging thread (OutputDeviceRedirector.cpp: CanBeUsedOnMultipleThreads devices are
		 * serialized inline) and the thread check keeps other threads' logs out.
		 */
		class FCaptureLog : public FOutputDevice
		{
		public:
			FCaptureLog() : ThreadId(FPlatformTLS::GetCurrentThreadId()) { GLog->AddOutputDevice(this); }
			virtual ~FCaptureLog() override { GLog->RemoveOutputDevice(this); }

			virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
			virtual bool CanBeUsedOnAnyThread() const override { return true; }
			virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
			{
				const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
				if (Level > ELogVerbosity::Warning || FPlatformTLS::GetCurrentThreadId() != ThreadId) { return; }
				FScopeLock Lock(&Guard);
				Lines.AddUnique(Message);
			}

			TArray<FString> TakeLines()
			{
				FScopeLock Lock(&Guard);
				return MoveTemp(Lines);
			}

		private:
			const uint32 ThreadId;
			FCriticalSection Guard;
			TArray<FString> Lines;
		};

		using PCGUtilsDataDisplay::Truncate;

		FString ElementTypeName(EGeometryElementType Type)
		{
			switch (Type)
			{
			case EGeometryElementType::Vertex: return TEXT("Vertices");
			case EGeometryElementType::Edge: return TEXT("Edges");
			case EGeometryElementType::Face: return TEXT("Triangles");
			default: return TEXT("Unknown");
			}
		}

		/** The display mesh being assembled: flat-shaded, coloured per triangle corner. */
		struct FMeshWriter
		{
			FDynamicMesh3& Mesh;
			FDynamicMeshColorOverlay* Colors = nullptr;
			FDynamicMeshNormalOverlay* Normals = nullptr;
			FDynamicMeshMaterialAttribute* MaterialIDs = nullptr;
			int32 CurrentMaterialID = PCGUtilsDataDisplay::VertexColorMaterialID;

			explicit FMeshWriter(FDynamicMesh3& InMesh) : Mesh(InMesh)
			{
				if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
				Mesh.Attributes()->EnablePrimaryColors();
				Colors = Mesh.Attributes()->PrimaryColors();
				Normals = Mesh.Attributes()->PrimaryNormals();
				MaterialIDs = Mesh.Attributes()->HasMaterialID() ? Mesh.Attributes()->GetMaterialID() : nullptr;
			}

			/** Draws the triangles added after this call with the wireframe slot until UseSolid(). */
			void UseWireframe()
			{
				if (!Mesh.Attributes()->HasMaterialID()) { Mesh.Attributes()->EnableMaterialID(); }
				MaterialIDs = Mesh.Attributes()->GetMaterialID();
				CurrentMaterialID = PCGUtilsDataDisplay::WireframeMaterialID;
			}
			void UseSolid() { CurrentMaterialID = PCGUtilsDataDisplay::VertexColorMaterialID; }

			int32 AddTriangle(const FVector3d& A, const FVector3d& B, const FVector3d& C, const FLinearColor& Color)
			{
				const int32 VA = Mesh.AppendVertex(A);
				const int32 VB = Mesh.AppendVertex(B);
				const int32 VC = Mesh.AppendVertex(C);
				const int32 Triangle = Mesh.AppendTriangle(VA, VB, VC);
				if (Triangle < 0) { return Triangle; }
				if (MaterialIDs) { MaterialIDs->SetValue(Triangle, CurrentMaterialID); }
				const FVector4f Color4(Color.R, Color.G, Color.B, Color.A);
				Colors->SetTriangle(Triangle, FIndex3i(Colors->AppendElement(Color4), Colors->AppendElement(Color4), Colors->AppendElement(Color4)));
				FVector3f Normal = FVector3f(VectorUtil::Normal(A, B, C));
				if (Normal.IsNearlyZero()) { Normal = FVector3f::UpVector; }
				if (Normals)
				{
					Normals->SetTriangle(Triangle, FIndex3i(Normals->AppendElement(Normal), Normals->AppendElement(Normal), Normals->AppendElement(Normal)));
				}
				return Triangle;
			}

			/** An oriented box: Origin at its centre, Axes orthonormal, HalfExtents along each axis. */
			void AddBox(const FVector3d& Origin, const FVector3d Axes[3], const FVector3d& HalfExtents, const FLinearColor& Color)
			{
				FVector3d Corners[8];
				for (int32 Index = 0; Index < 8; ++Index)
				{
					Corners[Index] = Origin
						+ Axes[0] * HalfExtents.X * ((Index & 1) ? 1.0 : -1.0)
						+ Axes[1] * HalfExtents.Y * ((Index & 2) ? 1.0 : -1.0)
						+ Axes[2] * HalfExtents.Z * ((Index & 4) ? 1.0 : -1.0);
				}
				static constexpr int32 Faces[6][4] = { {0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5} };
				for (const auto& Face : Faces)
				{
					const FVector3d FaceCentre = (Corners[Face[0]] + Corners[Face[1]] + Corners[Face[2]] + Corners[Face[3]]) * 0.25;
					const bool bOutward = VectorUtil::Normal(Corners[Face[0]], Corners[Face[1]], Corners[Face[2]]).Dot(FaceCentre - Origin) >= 0.0;
					const int32 A = Face[0], B = bOutward ? Face[1] : Face[3], C = Face[2], D = bOutward ? Face[3] : Face[1];
					AddTriangle(Corners[A], Corners[B], Corners[C], Color);
					AddTriangle(Corners[A], Corners[C], Corners[D], Color);
				}
			}

			void AddEdgeMarker(const FVector3d& A, const FVector3d& B, double Radius, const FLinearColor& Color)
			{
				const FVector3d Along = B - A;
				const double Length = Along.Length();
				if (Length <= UE_DOUBLE_SMALL_NUMBER) { return; }
				FVector3d Axes[3];
				Axes[0] = Along / Length;
				VectorUtil::MakePerpVectors(Axes[0], Axes[1], Axes[2]);
				AddBox((A + B) * 0.5, Axes, FVector3d(Length * 0.5 + Radius, Radius, Radius), Color);
			}

			void AddVertexMarker(const FVector3d& Position, double Radius, const FLinearColor& Color)
			{
				const FVector3d Axes[3] = { FVector3d::UnitX(), FVector3d::UnitY(), FVector3d::UnitZ() };
				AddBox(Position, Axes, FVector3d(Radius * 2.0), Color);
			}
		};

		/** Half thickness of an edge marker (a vertex marker is twice this each way). See AddMesh. */
		double SelectionMarkerRadius(const FDynamicMesh3& Mesh, double DiagonalLength)
		{
			// Median of up to 4096 evenly spaced edges: cheap on big meshes, and one long sliver edge cannot inflate it.
			TArray<double> Lengths;
			const int32 Stride = FMath::Max(1, Mesh.EdgeCount() / 4096);
			int32 Index = 0;
			for (const int32 EdgeID : Mesh.EdgeIndicesItr())
			{
				if (Index++ % Stride != 0) { continue; }
				FVector3d A, B;
				Mesh.GetEdgeV(EdgeID, A, B);
				const double Length = FVector3d::Distance(A, B);
				if (Length > UE_DOUBLE_SMALL_NUMBER) { Lengths.Add(Length); }
			}
			const double Scale = FMath::Max(0.01, static_cast<double>(GetDefault<UPCGUtilsDynMeshSettings>()->SelectionMarkerScale));
			const double Upper = FMath::Max(DiagonalLength * 0.004, 0.05);
			if (Lengths.IsEmpty()) { return Upper * Scale; }
			const int32 Middle = Lengths.Num() / 2;
			Lengths.Sort();
			return FMath::Max(FMath::Min(Lengths[Middle] * 0.04, Upper), 0.01) * Scale;
		}

		FVector3d VertexNormal(const FDynamicMesh3& Mesh, int32 VertexID)
		{
			FVector3d Sum = FVector3d::Zero();
			Mesh.EnumerateVertexTriangles(VertexID, [&Mesh, &Sum](int32 TriangleID) { Sum += Mesh.GetTriNormal(TriangleID); });
			return Sum.GetSafeNormal();
		}

		/**
		 * Adds Source to the display: every triangle in the base colour, the selected ones tinted, selected edges and
		 * vertices drawn as small boxes. Selected elements become rows of the Elements table. With bWireframeUnselected
		 * (bound Selectors) the unselected triangles are drawn as a faint wireframe instead of solid grey, so the
		 * selection is the only solid thing in view.
		 */
		void AddMesh(FDisplay& Display, const FDynamicMesh3& Source, const FGeometrySelection* Selection, int32 MeshIndex,
			bool bWireframeUnselected = false)
		{
			FMeshWriter Writer(Display.DisplayMesh);
			Display.bHasMesh = true;

			TSet<int32> SelectedTriangles, SelectedEdges, SelectedVertices;
			if (Selection)
			{
				for (const uint64 Encoded : Selection->Selection)
				{
					const FGeoSelectionID ID(Encoded);
					switch (Selection->ElementType)
					{
					case EGeometryElementType::Face:
						if (Selection->TopologyType == EGeometryTopologyType::Polygroup)
						{
							// A polygroup face selection names the group; draw every triangle in it.
							for (const int32 TriangleID : Source.TriangleIndicesItr())
							{
								if (Source.HasTriangleGroups() && Source.GetTriangleGroup(TriangleID) == static_cast<int32>(ID.TopologyID)) { SelectedTriangles.Add(TriangleID); }
							}
						}
						else if (Source.IsTriangle(static_cast<int32>(ID.GeometryID)))
						{
							SelectedTriangles.Add(static_cast<int32>(ID.GeometryID));
						}
						break;
					case EGeometryElementType::Edge:
					{
						// One edge appears once per side; FMeshTriEdgeID resolves either side to the same mesh edge.
						const FMeshTriEdgeID TriEdge(ID.GeometryID);
						const int32 TriangleID = static_cast<int32>(TriEdge.TriangleID);
						if (Source.IsTriangle(TriangleID)) { SelectedEdges.Add(Source.GetTriEdge(TriangleID, static_cast<int32>(TriEdge.TriEdgeIndex))); }
						break;
					}
					case EGeometryElementType::Vertex:
						if (Source.IsVertex(static_cast<int32>(ID.GeometryID))) { SelectedVertices.Add(static_cast<int32>(ID.GeometryID)); }
						break;
					default:
						break;
					}
				}
			}

			// Marker size follows the mesh's own detail: a fraction of the median edge length, so a marker stays inside the
			// triangles it marks on a dense mesh. The bounds-based size it replaced (0.4% of the diagonal) is the upper limit.
			const FAxisAlignedBox3d Bounds = Source.GetBounds(true);
			const double Radius = SelectionMarkerRadius(Source, Bounds.DiagonalLength());

			for (const int32 TriangleID : Source.TriangleIndicesItr())
			{
				FVector3d A, B, C;
				Source.GetTriVertices(TriangleID, A, B, C);
				const bool bSelected = SelectedTriangles.Contains(TriangleID);
				if (bWireframeUnselected && !bSelected) { Writer.UseWireframe(); }
				Writer.AddTriangle(A, B, C, bSelected ? GetSelectedFaceColor() : GetBaseColor());
				Writer.UseSolid();
				++Display.ShownTriangles;
				Display.WireframeTriangles += bWireframeUnselected && !bSelected ? 1 : 0;
			}

			TArray<int32> SortedTriangles = SelectedTriangles.Array();
			SortedTriangles.Sort();
			for (const int32 TriangleID : SortedTriangles)
			{
				Display.Elements.Add({ MeshIndex, TriangleID, FVector(Source.GetTriCentroid(TriangleID)), FVector(Source.GetTriNormal(TriangleID)) });
			}
			Display.HighlightedTriangles += SortedTriangles.Num();

			TArray<int32> SortedEdges = SelectedEdges.Array();
			SortedEdges.Sort();
			for (const int32 EdgeID : SortedEdges)
			{
				FVector3d A, B;
				Source.GetEdgeV(EdgeID, A, B);
				Writer.AddEdgeMarker(A, B, Radius, GetSelectedEdgeVertexColor());
				const FIndex2i Triangles = Source.GetEdgeT(EdgeID);
				FVector3d Normal = Source.GetTriNormal(Triangles.A);
				if (Triangles.B >= 0) { Normal = (Normal + Source.GetTriNormal(Triangles.B)).GetSafeNormal(); }
				Display.Elements.Add({ MeshIndex, EdgeID, FVector((A + B) * 0.5), FVector(Normal) });
			}
			Display.HighlightedEdges += SortedEdges.Num();

			TArray<int32> SortedVertices = SelectedVertices.Array();
			SortedVertices.Sort();
			for (const int32 VertexID : SortedVertices)
			{
				const FVector3d Position = Source.GetVertex(VertexID);
				Writer.AddVertexMarker(Position, Radius, GetSelectedEdgeVertexColor());
				Display.Elements.Add({ MeshIndex, VertexID, FVector(Position), FVector(VertexNormal(Source, VertexID)) });
			}
			Display.HighlightedVertices += SortedVertices.Num();
		}

		int32 CountDomainElements(const FDynamicMesh3& Mesh, EGeometryElementType Type)
		{
			switch (Type)
			{
			case EGeometryElementType::Vertex: return Mesh.VertexCount();
			case EGeometryElementType::Edge: return Mesh.EdgeCount();
			default: return Mesh.TriangleCount();
			}
		}

		int32 CountSelected(const FDisplay& Display, EGeometryElementType Type)
		{
			switch (Type)
			{
			case EGeometryElementType::Vertex: return Display.HighlightedVertices;
			case EGeometryElementType::Edge: return Display.HighlightedEdges;
			default: return Display.HighlightedTriangles;
			}
		}

		FString DescribeComposition(const UPCGUtilsDynMeshSelectionFactoryData* Selector, int32 Depth = 0);

		FString DescribeObject(const UObject* Object)
		{
			if (!Object) { return TEXT("None"); }
			if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Object)) { return DescribeBuilderChain(Builder); }
			if (const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Object)) { return DescribeComposition(Selector); }
			return DescribeClass(Object->GetClass());
		}

		/** "Rule" rows: every property a Selector declares (its base included), as text. */
		void AddRuleProperties(FDisplay& Display, const UPCGUtilsDynMeshSelectionFactoryData* Factory)
		{
			static const FName Skipped[] = { TEXT("DataDependencies"), GET_MEMBER_NAME_CHECKED(UPCGDynMeshResultSelectionFactoryData, BoundTargets) };
			PCGUtilsDataDisplay::AddReflectedProperties(Display, Factory, UPCGUtilsDynMeshSelectionFactoryData::StaticClass(), Skipped,
				[](const UObject* Object) { return DescribeObject(Object); });
		}

		/**
		 * "AND(By Normal [bound], In Bounds inverted)": a Selector tree as the graph composed it. Children are the
		 * Selectors a factory holds (AND / OR / NOT's operands, a decorator's child).
		 */
		FString DescribeComposition(const UPCGUtilsDynMeshSelectionFactoryData* Selector, int32 Depth)
		{
			if (!Selector) { return TEXT("None"); }
			if (Depth > 16) { return TEXT("..."); }
			if (const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(Selector))
			{
				return DescribeComposition(Bound->Inner, Depth + 1) + TEXT(" [bound]");
			}
			// AND / OR / NOT (PCGUtilsSelectors) name themselves.
			FString Name = Selector->GetCompositionLabel();
			if (Name.IsEmpty())
			{
				Name = DescribeClass(Selector->GetClass());
			}
			TArray<FString> Children;
			for (TFieldIterator<FProperty> It(Selector->GetClass()); It; ++It)
			{
				const void* ValuePtr = It->ContainerPtrToValuePtr<void>(Selector);
				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(*It))
				{
					if (const UPCGUtilsDynMeshSelectionFactoryData* Child = Cast<UPCGUtilsDynMeshSelectionFactoryData>(ObjectProperty->GetObjectPropertyValue(ValuePtr)))
					{
						Children.Add(DescribeComposition(Child, Depth + 1));
					}
				}
				else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(*It); ArrayProperty && ArrayProperty->Inner->IsA<FObjectPropertyBase>())
				{
					const FObjectPropertyBase* Inner = CastFieldChecked<FObjectPropertyBase>(ArrayProperty->Inner);
					FScriptArrayHelper Helper(ArrayProperty, ValuePtr);
					for (int32 Index = 0; Index < Helper.Num(); ++Index)
					{
						if (const UPCGUtilsDynMeshSelectionFactoryData* Child = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index))))
						{
							Children.Add(DescribeComposition(Child, Depth + 1));
						}
					}
				}
			}
			if (!Children.IsEmpty()) { Name += TEXT("(") + FString::Join(Children, TEXT(", ")) + TEXT(")"); }
			if (Selector->SelectionDomain != EPCGUtilsDynMeshSelectorDomain::Auto)
			{
				Name += TEXT(" in ") + StaticEnum<EPCGUtilsDynMeshSelectorDomain>()->GetDisplayNameTextByValue(static_cast<int64>(Selector->SelectionDomain)).ToString();
			}
			if (Selector->bInvertSelection) { Name += TEXT(" inverted"); }
			return Name;
		}

		/**
		 * The element type a bound rule is drawn in: its fixed Selection Domain, else a single-domain rule's own type
		 * (edges for By Face Angle), else triangles. The Summary lists the counts for all three either way.
		 */
		EGeometryElementType GetDisplayElementType(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
		{
			const UPCGUtilsDynMeshSelectionFactoryData* Rule = PCGUtilsDynMeshBoundSelectors::Unwrap(Selector);
			EGeometryElementType Type;
			if (Rule && Rule->GetFixedElementType(Type)) { return Type; }
			if (const UPCGUtilsDynMeshDomainSelectionFactoryData* Domain = Cast<UPCGUtilsDynMeshDomainSelectionFactoryData>(Rule))
			{
				Type = Domain->GetNativeElementType();
				if (Type == EGeometryElementType::Vertex || Type == EGeometryElementType::Edge) { return Type; }
			}
			return EGeometryElementType::Face;
		}

		void BuildSelectionDisplay(FDisplay& Display, const UPCGDynamicMeshSelectionData* SelectionData)
		{
			Display.Kind = TEXT("DynMesh Selection");
			const FGeometrySelection& Selection = SelectionData->GetSelection();
			const UPCGDynamicMeshData* MeshData = SelectionData->GetSourceMeshData();
			const UDynamicMesh* Dynamic = MeshData ? MeshData->GetDynamicMesh() : nullptr;
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.AddSummary(TEXT("Element Type"), ElementTypeName(Selection.ElementType));
			Display.AddSummary(TEXT("Topology"), Selection.TopologyType == EGeometryTopologyType::Polygroup ? TEXT("PolyGroup") : TEXT("Triangle"));
			if (!Dynamic)
			{
				Display.AddSummary(TEXT("Selected"), FString::FromInt(Selection.Selection.Num()));
				Display.StatusLine = TEXT("DynMesh Selection without a mesh: nothing to draw.");
				return;
			}
			const FDynamicMesh3& Mesh = Dynamic->GetMeshRef();
			AddMesh(Display, Mesh, &Selection, 0);
			const int32 Selected = CountSelected(Display, Selection.ElementType);
			const int32 Total = CountDomainElements(Mesh, Selection.ElementType);
			Display.AddSummary(TEXT("Selected"), FString::FromInt(Selected));
			Display.AddSummary(TEXT("Total"), FString::FromInt(Total));
			Display.AddSummary(TEXT("Mesh Vertices"), FString::FromInt(Mesh.VertexCount()));
			Display.AddSummary(TEXT("Mesh Triangles"), FString::FromInt(Mesh.TriangleCount()));
			Display.StatusLine = FString::Printf(TEXT("DynMesh Selection: %d of %d %s selected (orange)."), Selected, Total, *ElementTypeName(Selection.ElementType).ToLower());
		}

		void BuildBuilderDisplay(FDisplay& Display, const UPCGUtilsDynMeshBuilderFactoryData* Builder)
		{
			Display.Kind = TEXT("DynMesh Builder");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.AddSummary(TEXT("Chain"), Truncate(DescribeBuilderChain(Builder)));
			Display.AddSummary(TEXT("Preview"), IsBuilderPreviewAuthored()
				? TEXT("As authored, no seed: Scale To Fit, Justification and Padding are ignored (Project Settings > PCG Utils DynMesh > Builder Preview)")
				: TEXT("One unrotated seed at the origin with the Builder Preview Seed Size as its bounds (Project Settings > PCG Utils DynMesh)"));
			const FBuilderPreview Preview = BuildBuilderPreview(Builder);
			if (!Preview.bBuilt)
			{
				Display.AddSummary(TEXT("Status"), TEXT("Failed"));
				Display.AddSummary(TEXT("Message"), Truncate(FString::Join(Preview.Messages, TEXT(" | "))));
				Display.StatusLine = Preview.Messages.IsEmpty() ? TEXT("Builder preview failed.") : Preview.Messages[0];
				return;
			}
			const FDynamicMesh3& Mesh = Preview.MeshData->GetDynamicMesh()->GetMeshRef();
			const FGeometrySelection* Selection = Preview.SelectionData ? &Preview.SelectionData->GetSelection() : nullptr;
			AddMesh(Display, Mesh, Selection, 0);
			Display.AddSummary(TEXT("Status"), TEXT("Built"));
			Display.AddSummary(TEXT("Mesh Vertices"), FString::FromInt(Mesh.VertexCount()));
			Display.AddSummary(TEXT("Mesh Triangles"), FString::FromInt(Mesh.TriangleCount()));
			if (Selection)
			{
				Display.AddSummary(TEXT("Active Selection"), FString::Printf(TEXT("%d %s"), CountSelected(Display, Selection->ElementType), *ElementTypeName(Selection->ElementType).ToLower()));
				Display.StatusLine = FString::Printf(TEXT("Builder preview (%s): %d triangles, active selection %d %s (orange)."),
					*DescribeBuilderPreview(), Mesh.TriangleCount(), CountSelected(Display, Selection->ElementType), *ElementTypeName(Selection->ElementType).ToLower());
			}
			else
			{
				Display.AddSummary(TEXT("Active Selection"), TEXT("None"));
				Display.StatusLine = FString::Printf(TEXT("Builder preview (%s): %d triangles. Downstream data is unchanged."), *DescribeBuilderPreview(), Mesh.TriangleCount());
			}
		}

		/** The Selector applied to one mesh, as Realize Selection would apply it (triangles, whole mesh). */
		bool EvaluateOn(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* MeshData, FGeometrySelection& OutSelection, TArray<FString>& OutMessages,
			EGeometryElementType ElementType = EGeometryElementType::Face)
		{
			const UDynamicMesh* Dynamic = MeshData ? MeshData->GetDynamicMesh() : nullptr;
			if (!Dynamic) { return false; }
			const FDynamicMesh3& Mesh = Dynamic->GetMeshRef();
			FCaptureLog Capture;
			FPCGContext Context;
			const FPCGDynamicMeshSelectionCandidates Candidates(Mesh, nullptr);
			const UPCGUtilsDynMeshSelectionFactoryData* Factories[] = { Factory };
			const bool bOk = PCGBuildDynMeshSelection::EvaluateSelectors(Factories, ElementType, MeshData, Mesh, Candidates, &Context, OutSelection);
			OutMessages.Append(Capture.TakeLines());
			return bOk;
		}

		int32 CountPassing(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* MeshData, EGeometryElementType Type, TArray<FString>& OutMessages);

		void BuildBoundSelectorDisplay(FDisplay& Display, const UPCGDynMeshResultSelectionFactoryData* Bound)
		{
			Display.Kind = TEXT("DynMesh Selector (Bound)");
			const UPCGDynMeshRegionLayerSelectionFactoryData* Region = Cast<UPCGDynMeshRegionLayerSelectionFactoryData>(Bound);
			// A named Selection Output (or a legacy outline / rim) is drawn in its own element type: edges for an outline.
			const EGeometryElementType ShownType = Region ? Region->GetNaturalElementType() : EGeometryElementType::Face;
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			if (Region && !Region->SourceNode.IsEmpty()) { Display.AddSummary(TEXT("Node"), Region->SourceNode); }
			if (Region && !Region->OutputLabel.IsNone()) { Display.AddSummary(TEXT("Output"), Region->OutputLabel.ToString()); }
			if (Region) { Display.AddSummary(TEXT("Layer"), Truncate(Region->GroupLayerName.ToString())); }
			if (Region && Region->bUseRule) { Display.AddSummary(TEXT("Layer Rule"), Truncate(Region->Rule.Describe())); }
			Display.AddSummary(TEXT("Rule"), DescribeClass(Bound->GetClass()));
			AddRuleProperties(Display, Bound);
			Display.AddSummary(TEXT("Shown As"), ElementTypeName(ShownType));
			Display.AddSummary(TEXT("Bound Meshes"), FString::FromInt(Bound->BoundTargets.Num()));

			TArray<FString> Messages;
			int32 Drawn = 0;
			bool bBuiltOneBuilder = false;
			TStrongObjectPtr<const UPCGDynamicMeshData> FirstMesh;
			for (int32 TargetIndex = 0; TargetIndex < Bound->BoundTargets.Num() && Drawn < MaxBoundTargets; ++TargetIndex)
			{
				const UPCGData* Target = Bound->BoundTargets[TargetIndex];
				TStrongObjectPtr<const UPCGDynamicMeshData> MeshData;
				// A DynMesh Selection output stands for its mesh.
				if (const UPCGDynamicMeshData* Realised = Cast<UPCGDynamicMeshData>(PCGUtilsDynMeshBoundSelectors::NormalizeTarget(Target)))
				{
					MeshData.Reset(Realised);
				}
				else if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Target))
				{
					// Building is the costly part: one Builder is enough to show where the region falls.
					if (bBuiltOneBuilder) { continue; }
					bBuiltOneBuilder = true;
					FBuilderPreview Preview = BuildBuilderPreview(Builder);
					if (!Preview.bBuilt) { Messages.Append(Preview.Messages); continue; }
					MeshData.Reset(Preview.MeshData.Get());
				}
				if (!MeshData) { continue; }
				FGeometrySelection Selection;
				Selection.InitializeTypes(ShownType, EGeometryTopologyType::Triangle);
				if (!EvaluateOn(Bound, MeshData.Get(), Selection, Messages, ShownType)) { continue; }
				AddMesh(Display, MeshData->GetDynamicMesh()->GetMeshRef(), &Selection, TargetIndex, /*bWireframeUnselected=*/true);
				if (!FirstMesh) { FirstMesh = MeshData; }
				++Drawn;
			}
			if (FirstMesh && Region)
			{
				for (const EGeometryElementType Type : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
				{
					const int32 Count = CountPassing(Bound, FirstMesh.Get(), Type, Messages);
					const FDynamicMesh3& Mesh = FirstMesh->GetDynamicMesh()->GetMeshRef();
					Display.AddSummary(FString::Printf(TEXT("Selected %s"), *ElementTypeName(Type)), Count < 0 ? FString(TEXT("not supported"))
						: FString::Printf(TEXT("%d of %d"), Count, CountDomainElements(Mesh, Type)));
				}
			}
			const int32 Selected = CountSelected(Display, ShownType);
			Display.AddSummary(TEXT("Selected"), FString::FromInt(Selected));
			Display.AddSummary(TEXT("Shown Triangles"), FString::FromInt(Display.ShownTriangles));
			if (!Messages.IsEmpty()) { Display.AddSummary(TEXT("Message"), Truncate(FString::Join(Messages, TEXT(" | ")))); }
			if (Drawn == 0)
			{
				Display.StatusLine = Messages.IsEmpty()
					? FString(TEXT("Bound Selector: the node emitted no mesh to show it on."))
					: TEXT("Bound Selector: could not show it on the node's output: ") + Messages[0];
				return;
			}
			const bool bFromBuilder = bBuiltOneBuilder && !Bound->BoundTargets.ContainsByPredicate([](const UPCGData* Data) { return Data && Data->IsA<UPCGDynamicMeshData>(); });
			const FString What = Region && !Region->OutputLabel.IsNone() ? FString::Printf(TEXT("Bound Selector '%s'"), *Region->OutputLabel.ToString()) : FString(TEXT("Bound Selector"));
			Display.StatusLine = FString::Printf(TEXT("%s: %d %s selected (orange) on %d mesh%s%s%s."), *What,
				Selected, *ElementTypeName(ShownType).ToLower(), Drawn, Drawn == 1 ? TEXT("") : TEXT("es"),
				bFromBuilder ? *FString::Printf(TEXT(" (Builder preview, %s)"), *DescribeBuilderPreview()) : TEXT(""),
				Bound->BoundTargets.Num() > Drawn ? *FString::Printf(TEXT("; %d more not drawn"), Bound->BoundTargets.Num() - Drawn) : TEXT(""));
		}

		/** Counts the elements of one type a Selector picks on a mesh, as a node consuming that type would. -1 if it cannot. */
		int32 CountPassing(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* MeshData, EGeometryElementType Type, TArray<FString>& OutMessages)
		{
			const UDynamicMesh* Dynamic = MeshData ? MeshData->GetDynamicMesh() : nullptr;
			if (!Dynamic || !Factory) { return -1; }
			const FDynamicMesh3& Mesh = Dynamic->GetMeshRef();
			FCaptureLog Capture;
			FPCGContext Context;
			FPCGUtilsDynMeshSelectionDomain Domain;
			Domain.ElementType = Type;
			if (!Factory->SupportsDomain(Domain)) { return -1; }
			const FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(MeshData, Mesh, Domain);
			int32 Count = -1;
			FGeometrySelection Selection;
			if (PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Factory, Evaluation, &Context, Selection))
			{
				Count = 0;
				if (!Selection.IsEmpty())
				{
					FGeometryScriptMeshSelection Script;
					Script.SetSelection(Selection);
					TArray<int32> IDs;
					Script.ConvertToMeshIndexArray(Mesh, IDs, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
					Count = TSet<int32>(IDs).Num();
				}
			}
			OutMessages.Append(Capture.TakeLines());
			return Count;
		}

		void BuildBoundRuleDisplay(FDisplay& Display, const UPCGDynMeshBoundSelectionFactoryData* Bound)
		{
			Display.Kind = TEXT("DynMesh Selector (Bound)");
			const UPCGUtilsDynMeshSelectionFactoryData* Rule = PCGUtilsDynMeshBoundSelectors::Unwrap(Bound);
			const TArray<const UPCGData*> Targets = PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Bound);
			const EGeometryElementType ShownType = GetDisplayElementType(Bound);
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.AddSummary(TEXT("Bound By"), Bound->BoundBy.IsEmpty() ? FString(TEXT("Bind")) : Bound->BoundBy);
			Display.AddSummary(TEXT("Bound To"), Truncate(PCGUtilsDynMeshBoundSelectors::DescribeTargets(Targets)));
			Display.AddSummary(TEXT("Composition"), Truncate(DescribeComposition(Rule)));
			Display.AddSummary(TEXT("Rule"), DescribeClass(Rule ? Rule->GetClass() : nullptr));
			if (Rule) { AddRuleProperties(Display, Rule); }
			Display.AddSummary(TEXT("Shown As"), ElementTypeName(ShownType));
			Display.AddSummary(TEXT("Bound Meshes"), FString::FromInt(Targets.Num()));

			TArray<FString> Messages;
			int32 Drawn = 0;
			bool bBuiltOneBuilder = false;
			bool bDrewRealised = false;
			TStrongObjectPtr<const UPCGDynamicMeshData> FirstMesh;
			for (int32 TargetIndex = 0; TargetIndex < Targets.Num() && Drawn < MaxBoundTargets; ++TargetIndex)
			{
				const UPCGData* Target = Targets[TargetIndex];
				TStrongObjectPtr<const UPCGDynamicMeshData> MeshData;
				if (const UPCGDynamicMeshData* Realised = Cast<UPCGDynamicMeshData>(Target))
				{
					MeshData.Reset(Realised);
					bDrewRealised = true;
				}
				else if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Target))
				{
					// Building is the costly part: one Builder is enough to show where the selection falls.
					if (bBuiltOneBuilder) { continue; }
					bBuiltOneBuilder = true;
					FBuilderPreview Preview = BuildBuilderPreview(Builder);
					if (!Preview.bBuilt) { Messages.Append(Preview.Messages); continue; }
					MeshData.Reset(Preview.MeshData.Get());
				}
				if (!MeshData) { continue; }
				FGeometrySelection Selection;
				Selection.InitializeTypes(ShownType, EGeometryTopologyType::Triangle);
				if (!EvaluateOn(Bound, MeshData.Get(), Selection, Messages, ShownType)) { continue; }
				AddMesh(Display, MeshData->GetDynamicMesh()->GetMeshRef(), &Selection, TargetIndex, /*bWireframeUnselected=*/true);
				if (!FirstMesh) { FirstMesh = MeshData; }
				++Drawn;
			}

			// What a vertex, edge or triangle consumer would get on the first mesh shown: the same rule, three element types.
			if (FirstMesh)
			{
				for (const EGeometryElementType Type : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
				{
					const int32 Count = CountPassing(Bound, FirstMesh.Get(), Type, Messages);
					const FDynamicMesh3& Mesh = FirstMesh->GetDynamicMesh()->GetMeshRef();
					Display.AddSummary(FString::Printf(TEXT("Selected %s"), *ElementTypeName(Type)), Count < 0 ? FString(TEXT("not supported"))
						: FString::Printf(TEXT("%d of %d"), Count, CountDomainElements(Mesh, Type)));
				}
			}
			Display.AddSummary(TEXT("Selected"), FString::FromInt(CountSelected(Display, ShownType)));
			Display.AddSummary(TEXT("Shown Triangles"), FString::FromInt(Display.ShownTriangles));
			if (!Messages.IsEmpty()) { Display.AddSummary(TEXT("Message"), Truncate(FString::Join(Messages, TEXT(" | ")))); }
			if (Drawn == 0)
			{
				Display.StatusLine = Messages.IsEmpty()
					? FString(TEXT("Bound Selector: bound to nothing that can be shown."))
					: TEXT("Bound Selector: could not show it on its mesh: ") + Messages[0];
				return;
			}
			Display.StatusLine = FString::Printf(TEXT("Bound Selector (%s): %d %s selected (%s) on %d mesh%s%s%s."),
				*(Bound->BoundBy.IsEmpty() ? FString(TEXT("Bind")) : Bound->BoundBy),
				CountSelected(Display, ShownType), *ElementTypeName(ShownType).ToLower(),
				ShownType == EGeometryElementType::Face ? TEXT("orange") : TEXT("yellow"),
				Drawn, Drawn == 1 ? TEXT("") : TEXT("es"),
				bBuiltOneBuilder && !bDrewRealised ? *FString::Printf(TEXT(" (Builder preview, %s)"), *DescribeBuilderPreview()) : TEXT(""),
				Targets.Num() > Drawn ? *FString::Printf(TEXT("; %d more not drawn"), Targets.Num() - Drawn) : TEXT(""));
		}

		void BuildRuleDisplay(FDisplay& Display, const UPCGUtilsDynMeshSelectionFactoryData* Factory)
		{
			Display.Kind = TEXT("DynMesh Selector (Rule)");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.AddSummary(TEXT("Rule"), DescribeClass(Factory->GetClass()));
			AddRuleProperties(Display, Factory);
			Display.StatusLine = FString::Printf(TEXT("A %s rule: not applied to a mesh yet. Inspect the output of a node that uses it to see what it selects."),
				*DescribeClass(Factory->GetClass()));
		}
	}

	FBuilderPreview BuildBuilderPreview(const UPCGUtilsDynMeshBuilderFactoryData* Builder)
	{
		FBuilderPreview Preview;
		if (!Builder)
		{
			Preview.Messages.Add(TEXT("No Builder to preview."));
			return Preview;
		}

		FCaptureLog Capture;
		FPCGContext Context;
		bool bBuilt = false;
		FPCGUtilsDynMeshBuildResult Result;
		if (const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder->CreateOperation(&Context))
		{
			bBuilt = Operation->Build(MakeBuilderPreviewContext(&Context), Result) && Result.IsValid();
		}
		else
		{
			Preview.Messages.Add(TEXT("The Builder could not prepare its operation."));
		}

		const TArray<FString> Logged = Capture.TakeLines();
		const UDynamicMesh* Dynamic = bBuilt && Result.MeshData ? Result.MeshData->GetDynamicMesh() : nullptr;
		if (!Dynamic || Dynamic->GetMeshRef().TriangleCount() == 0)
		{
			if (Preview.Messages.IsEmpty())
			{
				Preview.Messages.Add(Dynamic ? TEXT("The Builder built an empty mesh for the preview.") : TEXT("The Builder produced no mesh for the preview."));
			}
			Preview.Messages.Append(Logged);
			return Preview;
		}
		Preview.bBuilt = true;
		Preview.MeshData.Reset(Result.MeshData);
		Preview.SelectionData.Reset(Result.SelectionData);
		return Preview;
	}

	FDisplay BuildDisplay(const UPCGData* Data)
	{
		FDisplay Display;
		if (const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data))
		{
			BuildSelectionDisplay(Display, Selection);
		}
		else if (const UPCGDynMeshResultSelectionFactoryData* Bound = Cast<UPCGDynMeshResultSelectionFactoryData>(Data))
		{
			BuildBoundSelectorDisplay(Display, Bound);
		}
		else if (const UPCGDynMeshBoundSelectionFactoryData* BoundRule = Cast<UPCGDynMeshBoundSelectionFactoryData>(Data))
		{
			BuildBoundRuleDisplay(Display, BoundRule);
		}
		else if (const UPCGUtilsDynMeshSelectionFactoryData* Rule = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Data))
		{
			BuildRuleDisplay(Display, Rule);
		}
		else if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Data))
		{
			BuildBuilderDisplay(Display, Builder);
		}
		else
		{
			Display.Kind = Data ? Data->GetClass()->GetName() : TEXT("None");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.StatusLine = TEXT("Nothing to show for this data.");
		}
		return Display;
	}

	FLinearColor GetBaseColor() { return FLinearColor(0.55f, 0.55f, 0.55f, 1.0f); }
	FLinearColor GetSelectedFaceColor() { return FLinearColor(1.0f, 0.35f, 0.02f, 1.0f); }
	FLinearColor GetSelectedEdgeVertexColor() { return FLinearColor(1.0f, 0.85f, 0.0f, 1.0f); }

	UPCGParamData* MakeTable(const FDisplay& Display)
	{
		UPCGParamData* Table = PCGUtilsDataDisplay::MakeSummaryTable(Display);
		if (UPCGMetadata* Metadata = Table->MutableMetadata())
		{
			FPCGMetadataAttribute<int32>* MeshIndex = Metadata->CreateAttribute<int32>(TEXT("Mesh"), 0, false, true);
			FPCGMetadataAttribute<int32>* ElementID = Metadata->CreateAttribute<int32>(TEXT("ElementID"), INDEX_NONE, false, true);
			FPCGMetadataAttribute<FVector>* Position = Metadata->CreateAttribute<FVector>(TEXT("Position"), FVector::ZeroVector, false, true);
			FPCGMetadataAttribute<FVector>* Normal = Metadata->CreateAttribute<FVector>(TEXT("Normal"), FVector::ZeroVector, false, true);
			for (const FElementRow& Row : Display.Elements)
			{
				const PCGMetadataEntryKey Key = Metadata->AddEntry();
				if (MeshIndex) { MeshIndex->SetValue(Key, Row.MeshIndex); }
				if (ElementID) { ElementID->SetValue(Key, Row.ElementID); }
				if (Position) { Position->SetValue(Key, Row.Position); }
				if (Normal) { Normal->SetValue(Key, Row.Normal); }
			}
		}
		return Table;
	}

	UMaterialInterface* GetDisplayMaterial() { return PCGUtilsDataDisplay::GetDisplayMaterial(); }

	UPCGDynamicMeshData* MakeDisplayData(const FDisplay& Display) { return PCGUtilsDataDisplay::MakeDisplayData(Display.DisplayMesh); }

	FString DescribeClass(const UClass* Class)
	{
		if (!Class) { return TEXT("None"); }
		FString Name = Class->GetName();
		for (const TCHAR* Prefix : { TEXT("PCGUtilsDynMesh"), TEXT("PCGDynMesh"), TEXT("PCGDynamicMesh"), TEXT("PCGUtils"), TEXT("PCG") })
		{
			if (Name.RemoveFromStart(Prefix)) { break; }
		}
		for (const TCHAR* Suffix : { TEXT("SelectionFactoryData"), TEXT("BuilderFactoryData"), TEXT("FactoryData") })
		{
			if (Name.RemoveFromEnd(Suffix)) { break; }
		}
		if (Name == TEXT("Result")) { return TEXT("Result region (PolyGroup)"); }
		return FName::NameToDisplayString(Name, false);
	}

	FString DescribeBuilderChain(const UPCGUtilsDynMeshBuilderFactoryData* Builder)
	{
		TArray<FString> Parts;
		for (int32 Depth = 0; Builder && Depth < 64; ++Depth)
		{
			if (const UPCGUtilsDynMeshProcessBuilderFactoryData* Process = Cast<UPCGUtilsDynMeshProcessBuilderFactoryData>(Builder))
			{
				Parts.Insert(Process->ProcessLabel.IsNone() ? FString(TEXT("Process")) : Process->ProcessLabel.ToString(), 0);
				Builder = Process->ChildBuilder;
			}
			else
			{
				Parts.Insert(DescribeClass(Builder->GetClass()), 0);
				break;
			}
		}
		return FString::Join(Parts, TEXT(" -> "));
	}
}
