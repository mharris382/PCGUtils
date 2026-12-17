// Copyright Max Harris

#include "DataVisualizations/PCGUtilsGeometryCollectionDisplay.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Metadata/PCGMetadataDomain.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "Factories/PCGUtilsFractureProvider.h"
#include "Factories/PCGUtilsGeometryCollectionFactoryData.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMeshPresentation.h"
#include "GeometryCollection/GeometryCollection.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "PCGParamData.h"

namespace PCGUtilsGeometryCollectionDisplay
{
	using namespace UE::Geometry;

	namespace
	{
		namespace Hierarchy = PCGUtilsGeometryCollectionHierarchy;
		namespace Presentation = PCGUtilsGeometryCollectionMeshPresentation;
		using PCGUtilsDataDisplay::Truncate;

		/** Attribute lists are longer than a property value; give them room before cutting. */
		constexpr int32 MaxAttributeListLength = 600;

		TAutoConsoleVariable<float> CVarGCPreviewExplode(
			TEXT("pcgutils.GCPreview.Explode"),
			0.0f,
			TEXT("Editor GC preview only: moves each piece away from the collection centre by this fraction of its offset ")
			TEXT("(0 = pieces at rest, exactly what GC | To DynMesh emits; 0.5 = a clear exploded view). Read when a GC is ")
			TEXT("first inspected or debugged; re-inspect to see a change."),
			ECVF_Default);

		FLinearColor SelectedColor() { return FLinearColor(1.0f, 0.35f, 0.02f, 1.0f); }
		FLinearColor UnselectedColor() { return FLinearColor(0.55f, 0.55f, 0.55f, 1.0f); }

		FString BoneType(const FGeometryCollection& Collection, int32 Bone)
		{
			if (Hierarchy::IsPiece(Collection, Bone)) { return TEXT("Piece"); }
			if (Hierarchy::IsCluster(Collection, Bone)) { return Hierarchy::IsRoot(Collection, Bone) ? TEXT("Root Cluster") : TEXT("Cluster"); }
			if (Hierarchy::IsEmbedded(Collection, Bone)) { return TEXT("Embedded"); }
			return TEXT("Empty");
		}

		FBoneRow MakeBoneRow(const FGeometryCollection& Collection, int32 Bone)
		{
			FBoneRow Row;
			Row.Bone = Bone;
			Row.Parent = Hierarchy::GetParent(Collection, Bone);
			Row.Level = Hierarchy::GetLevel(Collection, Bone);
			Row.Type = BoneType(Collection, Bone);
			const int32 Geometry = Collection.TransformToGeometryIndex.IsValidIndex(Bone) ? Collection.TransformToGeometryIndex[Bone] : INDEX_NONE;
			if (Collection.VertexCount.IsValidIndex(Geometry)) { Row.Vertices = Collection.VertexCount[Geometry]; }
			if (Collection.FaceCount.IsValidIndex(Geometry)) { Row.Triangles = Collection.FaceCount[Geometry]; }
			const FBox Bounds = PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(Collection, Bone);
			if (Bounds.IsValid) { Row.BoundsSize = Bounds.GetSize(); }
			return Row;
		}

		FString ShortGuid(const FGuid& Guid) { return Guid.IsValid() ? Guid.ToString(EGuidFormats::Digits).Left(8) : FString(TEXT("none")); }

		/** "0: 1, 1: 1, 2: 8" - a count per hierarchy level. */
		FString DescribePerLevel(const TMap<int32, int32>& PerLevel)
		{
			TArray<int32> Levels;
			PerLevel.GetKeys(Levels);
			Levels.Sort();
			TArray<FString> Parts;
			for (const int32 Level : Levels) { Parts.Add(FString::Printf(TEXT("%d: %d"), Level, PerLevel[Level])); }
			return Parts.IsEmpty() ? FString(TEXT("none")) : FString::Join(Parts, TEXT(", "));
		}

		/** The collection-level Summary rows: identity, hierarchy, sizes, bounds, materials, attribute groups. */
		void AddCollectionSummary(FDisplay& Display, const UPCGGeometryCollectionData& Data)
		{
			const FGeometryCollection& Collection = Data.GetCollection();
			const int32 NumBones = Collection.NumElements(FGeometryCollection::TransformGroup);

			TMap<int32, int32> BonesPerLevel, PiecesPerLevel;
			int32 MaxLevel = INDEX_NONE;
			for (int32 Bone = 0; Bone < NumBones; ++Bone)
			{
				const int32 Level = Hierarchy::GetLevel(Collection, Bone);
				MaxLevel = FMath::Max(MaxLevel, Level);
				++BonesPerLevel.FindOrAdd(Level);
				if (Hierarchy::IsPiece(Collection, Bone)) { ++PiecesPerLevel.FindOrAdd(Level); }
			}

			Display.AddSummary(TEXT("Collection"), FString::Printf(TEXT("%s, revision %d, state %s"),
				*ShortGuid(Data.GetCollectionId()), Data.GetRevision(), *ShortGuid(Data.GetStateId())));
			Display.AddSummary(TEXT("Bones"), FString::FromInt(NumBones));
			Display.AddSummary(TEXT("Pieces"), FString::FromInt(Hierarchy::CountPieces(Collection)));
			Display.AddSummary(TEXT("Clusters"), FString::FromInt(Hierarchy::CountClusters(Collection)));
			Display.AddSummary(TEXT("Hierarchy Depth"), FString::FromInt(MaxLevel + 1));
			Display.AddSummary(TEXT("Bones Per Level"), Truncate(DescribePerLevel(BonesPerLevel)));
			Display.AddSummary(TEXT("Pieces Per Level"), Truncate(DescribePerLevel(PiecesPerLevel)));
			Display.AddSummary(TEXT("Vertices"), FString::FromInt(Collection.NumElements(FGeometryCollection::VerticesGroup)));
			Display.AddSummary(TEXT("Triangles"), FString::FromInt(Collection.NumElements(FGeometryCollection::FacesGroup)));

			const FBox Bounds = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(Collection);
			Display.AddSummary(TEXT("Bounds"), Bounds.IsValid
				? FString::Printf(TEXT("%s to %s (size %s)"), *Bounds.Min.ToCompactString(), *Bounds.Max.ToCompactString(), *Bounds.GetSize().ToCompactString())
				: FString(TEXT("none (no geometry)")));

			TArray<FString> MaterialNames;
			for (const TObjectPtr<UMaterialInterface>& Material : Data.GetMaterials()) { MaterialNames.Add(Material ? Material->GetName() : TEXT("None")); }
			Display.AddSummary(TEXT("Materials"), MaterialNames.IsEmpty() ? FString(TEXT("0"))
				: Truncate(FString::Printf(TEXT("%d: %s"), MaterialNames.Num(), *FString::Join(MaterialNames, TEXT(", ")))));

			TArray<FName> Groups = Collection.GroupNames();
			Groups.Sort(FNameLexicalLess());
			for (const FName& Group : Groups)
			{
				TArray<FName> Attributes = Collection.AttributeNames(Group);
				Attributes.Sort(FNameLexicalLess());
				TArray<FString> Names;
				for (const FName& Attribute : Attributes) { Names.Add(Attribute.ToString()); }
				Display.AddSummary(FString::Printf(TEXT("Group %s"), *Group.ToString()), Truncate(FString::Printf(TEXT("%d elements; %s"),
					Collection.NumElements(Group), *FString::Join(Names, TEXT(", "))), MaxAttributeListLength));
			}

			// PCG metadata: what stock attribute nodes wrote, per bone (Bones) and per collection (@Data).
			const UPCGMetadata* Metadata = Data.ConstMetadata();
			for (const TPair<FPCGMetadataDomainID, const TCHAR*> Domain : {
				TPair<FPCGMetadataDomainID, const TCHAR*>(PCGMetadataDomainID::Elements, TEXT("Bone Attributes")),
				TPair<FPCGMetadataDomainID, const TCHAR*>(PCGMetadataDomainID::Data, TEXT("Data Attributes"))})
			{
				const FPCGMetadataDomain* MetadataDomain = Metadata ? Metadata->GetConstMetadataDomain(Domain.Key) : nullptr;
				TArray<FName> AttributeNames;
				TArray<EPCGMetadataTypes> AttributeTypes;
				if (MetadataDomain) { MetadataDomain->GetAttributes(AttributeNames, AttributeTypes); }
				TArray<FString> Parts;
				for (int32 Index = 0; Index < AttributeNames.Num(); ++Index)
				{
					Parts.Add(FString::Printf(TEXT("%s (%s)"), *AttributeNames[Index].ToString(),
						*StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(static_cast<int64>(AttributeTypes[Index])).ToString()));
				}
				Parts.Sort();
				Display.AddSummary(Domain.Value, Parts.IsEmpty() ? FString(TEXT("none"))
					: Truncate(FString::Printf(TEXT("%d: %s"), Parts.Num(), *FString::Join(Parts, TEXT(", "))), MaxAttributeListLength));
			}
		}

		/** Writes one flat colour on every triangle in [Start, End) through the primary colour overlay. */
		void ColourTriangles(FDynamicMesh3& Mesh, int32 Start, int32 End, const FLinearColor& Color)
		{
			FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
			const FVector4f Color4(Color.R, Color.G, Color.B, Color.A);
			for (int32 TriangleID = Start; TriangleID < End; ++TriangleID)
			{
				if (!Mesh.IsTriangle(TriangleID)) { continue; }
				Colors->SetTriangle(TriangleID, FIndex3i(Colors->AppendElement(Color4), Colors->AppendElement(Color4), Colors->AppendElement(Color4)));
			}
		}

		/**
		 * The preview mesh: the pieces exactly as GC | To DynMesh (Combined, defaults) emits them, coloured by
		 * ColorFor(bone). Respects the piece and triangle caps; returns the ranges drawn.
		 */
		void BuildPreviewMesh(FDisplay& Display, const UPCGGeometryCollectionData& Data, TFunctionRef<FLinearColor(int32)> ColorFor,
			TArray<Presentation::FCombinedPieceRange>& OutRanges)
		{
			const FGeometryCollection& Collection = Data.GetCollection();
			TArray<int32> Pieces;
			Hierarchy::GatherPieces(Collection, Pieces);
			Display.TotalPieces = Pieces.Num();

			// The caps are applied on the collection's own face counts, before anything is converted, so a huge
			// collection costs no more than the capped part.
			TArray<int32> Drawn;
			int64 Triangles = 0;
			for (const int32 Bone : Pieces)
			{
				if (Drawn.Num() >= MaxPreviewPieces || Triangles >= MaxPreviewTriangles) { break; }
				const int32 Geometry = Collection.TransformToGeometryIndex[Bone];
				Triangles += Collection.FaceCount.IsValidIndex(Geometry) ? Collection.FaceCount[Geometry] : 0;
				Drawn.Add(Bone);
			}

			// GC | To DynMesh's defaults: hidden faces skipped, welded, isolated vertices dropped, collection space.
			const Presentation::FPresentationOptions Options;
			TArray<FDynamicMesh3> Meshes;
			TArray<Presentation::FCombinedPieceRange> Identities;
			Presentation::PresentCollectionPieces(Data, Drawn, Options, /*bPieceLocal=*/false, Meshes, Identities);

			const float Explode = FMath::Max(CVarGCPreviewExplode.GetValueOnAnyThread(), 0.0f);
			if (Explode > 0.0f)
			{
				const FBox Bounds = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(Collection);
				const FVector3d Centre = Bounds.IsValid ? FVector3d(Bounds.GetCenter()) : FVector3d::Zero();
				for (FDynamicMesh3& Mesh : Meshes)
				{
					MeshTransforms::Translate(Mesh, (Mesh.GetBounds(true).Center() - Centre) * Explode);
				}
			}

			TArray<const FDynamicMesh3*> Pointers;
			for (const FDynamicMesh3& Mesh : Meshes) { Pointers.Add(&Mesh); }
			Presentation::CombinePieces(Pointers, Identities, Display.DisplayMesh, OutRanges);
			if (Display.DisplayMesh.TriangleCount() == 0) { return; }

			if (!Display.DisplayMesh.HasAttributes()) { Display.DisplayMesh.EnableAttributes(); }
			Display.DisplayMesh.Attributes()->EnablePrimaryColors();
			Display.DisplayMesh.Attributes()->PrimaryColors()->ClearElements();
			for (const Presentation::FCombinedPieceRange& Range : OutRanges)
			{
				ColourTriangles(Display.DisplayMesh, Range.TriangleStart, Range.TriangleEnd, ColorFor(Range.TransformIndex));
			}
			Display.bHasMesh = true;
			Display.ShownPieces = OutRanges.Num();
			Display.ShownTriangles = Display.DisplayMesh.TriangleCount();
		}

		void AddPreviewSummary(FDisplay& Display)
		{
			const float Explode = FMath::Max(CVarGCPreviewExplode.GetValueOnAnyThread(), 0.0f);
			Display.AddSummary(TEXT("Preview"), Explode > 0.0f
				? FString::Printf(TEXT("Leaf pieces, exploded x%.2f (pcgutils.GCPreview.Explode)"), Explode)
				: FString(TEXT("Leaf pieces at rest in collection space, as GC | To DynMesh emits them (Combined, defaults)")));
			Display.AddSummary(TEXT("Shown Pieces"), FString::Printf(TEXT("%d of %d"), Display.ShownPieces, Display.TotalPieces));
			Display.AddSummary(TEXT("Shown Triangles"), FString::FromInt(Display.ShownTriangles));
			Display.AddSummary(TEXT("Preview Cap"), FString::Printf(TEXT("%d pieces or %d triangles"), MaxPreviewPieces, MaxPreviewTriangles));
		}

		FString CapNote(const FDisplay& Display)
		{
			return Display.ShownPieces < Display.TotalPieces
				? FString::Printf(TEXT(" (capped: %d of %d pieces drawn)"), Display.ShownPieces, Display.TotalPieces)
				: FString();
		}

		/** Empty or failed collections: a clear status and no mesh. True when there is something to draw. */
		bool CheckCollection(FDisplay& Display, const UPCGGeometryCollectionData* Data)
		{
			if (!Data || !Data->HasCollection())
			{
				Display.AddSummary(TEXT("Status"), TEXT("No collection"));
				Display.StatusLine = FString::Printf(TEXT("%s data with no collection: the node that made it failed or emitted nothing."), *Display.Kind);
				return false;
			}
			if (Data->NumTransforms() == 0)
			{
				Display.AddSummary(TEXT("Status"), TEXT("Empty"));
				Display.StatusLine = FString::Printf(TEXT("%s: empty collection (no bones)."), *Display.Kind);
				return false;
			}
			return true;
		}

		void BuildCollectionDisplay(FDisplay& Display, const UPCGGeometryCollectionData* Data)
		{
			Display.Kind = TEXT("GC");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			if (!CheckCollection(Display, Data)) { return; }
			const FGeometryCollection& Collection = Data->GetCollection();
			AddCollectionSummary(Display, *Data);

			TArray<Presentation::FCombinedPieceRange> Ranges;
			BuildPreviewMesh(Display, *Data, [](int32 Bone) { return GetPieceColor(Bone); }, Ranges);
			AddPreviewSummary(Display);

			const int32 NumBones = Data->NumTransforms();
			Display.Source = Data;
			for (int32 Bone = 0; Bone < NumBones && Bone < MaxBoneRows; ++Bone) { Display.Bones.Add(MakeBoneRow(Collection, Bone)); }
			Display.AddSummary(TEXT("Bone Rows"), NumBones > MaxBoneRows
				? FString::Printf(TEXT("%d of %d (capped at %d)"), MaxBoneRows, NumBones, MaxBoneRows)
				: FString::FromInt(NumBones));

			if (!Display.bHasMesh)
			{
				Display.AddSummary(TEXT("Status"), TEXT("No pieces"));
				Display.StatusLine = FString::Printf(TEXT("GC: %d bones, no pieces with geometry to draw."), NumBones);
				return;
			}
			Display.AddSummary(TEXT("Status"), TEXT("Shown"));
			Display.StatusLine = FString::Printf(TEXT("GC: %d pieces, %d bones, %d triangles, one colour per piece%s."),
				Display.TotalPieces, NumBones, Display.ShownTriangles, *CapNote(Display));
		}

		FString DescribeGeometryCollectionObject(const UObject* Object)
		{
			if (!Object) { return TEXT("None"); }
			return DescribeClass(Object->GetClass());
		}

		void BuildFactoryDisplay(FDisplay& Display, const UPCGUtilsGeometryCollectionFactoryData* Factory)
		{
			const bool bSelector = Factory->IsA<UPCGUtilsGeometryCollectionSelectionFactoryData>();
			const UPCGUtilsFractureResultSelectionFactoryData* Result = Cast<UPCGUtilsFractureResultSelectionFactoryData>(Factory);
			Display.Kind = Result ? TEXT("GC Selector (Fracture Result)") : bSelector ? TEXT("GC Selector (Rule)") : TEXT("Fracture Operation");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.AddSummary(TEXT("Rule"), DescribeClass(Factory->GetClass()));
			static const FName Skipped[] = { TEXT("DataDependencies"), GET_MEMBER_NAME_CHECKED(UPCGUtilsFractureResultSelectionFactoryData, BoneIds) };
			PCGUtilsDataDisplay::AddReflectedProperties(Display, Factory, UPCGUtilsGeometryCollectionFactoryData::StaticClass(), Skipped,
				[](const UObject* Object) { return DescribeGeometryCollectionObject(Object); });
			if (Result)
			{
				Display.AddSummary(TEXT("Lineage"), ShortGuid(Result->CollectionId));
				Display.AddSummary(TEXT("Created Bones"), FString::FromInt(Result->BoneIds.Num()));
				Display.StatusLine = FString::Printf(TEXT("Fracture Result: %d bones created by one GC | Fracture, resolved by bone id when a node uses it."),
					Result->BoneIds.Num());
				return;
			}
			Display.StatusLine = bSelector
				? FString::Printf(TEXT("A %s rule: GC Selectors are resolved inside the node that uses them. Inspect that node's GC output to see the result."),
					*DescribeClass(Factory->GetClass()))
				: FString::Printf(TEXT("A %s fracture operation: applied by GC | Fracture. Inspect its GC output to see the pieces."),
					*DescribeClass(Factory->GetClass()));
		}
	}

	FDisplay BuildSelectionDisplay(const UPCGGeometryCollectionData* Data, TConstArrayView<int32> SelectedBones)
	{
		FDisplay Display;
		Display.Kind = TEXT("GC Selection");
		Display.AddSummary(TEXT("Kind"), Display.Kind);
		if (!CheckCollection(Display, Data)) { return Display; }
		const FGeometryCollection& Collection = Data->GetCollection();

		TSet<int32> Selected, HighlightedPieces;
		int32 SelectedClusters = 0;
		for (const int32 Bone : SelectedBones)
		{
			if (!Hierarchy::IsValidBone(Collection, Bone) || Selected.Contains(Bone)) { continue; }
			Selected.Add(Bone);
			SelectedClusters += Hierarchy::IsCluster(Collection, Bone) ? 1 : 0;
			TArray<int32> Under;
			Hierarchy::GatherPiecesUnder(Collection, Bone, Under);
			HighlightedPieces.Append(Under);
		}
		Display.SelectedBones = Selected.Num();

		TArray<Presentation::FCombinedPieceRange> Ranges;
		BuildPreviewMesh(Display, *Data, [&HighlightedPieces](int32 Bone) { return HighlightedPieces.Contains(Bone) ? SelectedColor() : UnselectedColor(); }, Ranges);
		for (const Presentation::FCombinedPieceRange& Range : Ranges)
		{
			if (!HighlightedPieces.Contains(Range.TransformIndex)) { continue; }
			++Display.HighlightedPieces;
			for (int32 TriangleID = Range.TriangleStart; TriangleID < Range.TriangleEnd; ++TriangleID) { Display.HighlightedTriangles += Display.DisplayMesh.IsTriangle(TriangleID) ? 1 : 0; }
		}

		Display.AddSummary(TEXT("Selected Bones"), FString::Printf(TEXT("%d of %d"), Display.SelectedBones, Data->NumTransforms()));
		Display.AddSummary(TEXT("Selected Pieces"), FString::Printf(TEXT("%d of %d"), HighlightedPieces.Num(), Hierarchy::CountPieces(Collection)));
		Display.AddSummary(TEXT("Selected Clusters"), FString::FromInt(SelectedClusters));
		AddCollectionSummary(Display, *Data);
		AddPreviewSummary(Display);

		TArray<int32> Sorted = Selected.Array();
		Sorted.Sort();
		Display.Source = Data;
		for (int32 Index = 0; Index < Sorted.Num() && Index < MaxBoneRows; ++Index)
		{
			FBoneRow& Row = Display.Bones.Add_GetRef(MakeBoneRow(Collection, Sorted[Index]));
			Row.bSelected = true;
		}
		Display.AddSummary(TEXT("Bone Rows"), Sorted.Num() > MaxBoneRows
			? FString::Printf(TEXT("%d of %d selected (capped at %d)"), MaxBoneRows, Sorted.Num(), MaxBoneRows)
			: FString::FromInt(Sorted.Num()));

		Display.StatusLine = FString::Printf(TEXT("GC Selection: %d bones selected, %d of %d pieces highlighted (orange)%s."),
			Display.SelectedBones, Display.HighlightedPieces, Display.TotalPieces, *CapNote(Display));
		return Display;
	}

	FDisplay BuildDisplay(const UPCGData* Data)
	{
		FDisplay Display;
		if (const UPCGGeometryCollectionData* Collection = Cast<UPCGGeometryCollectionData>(Data))
		{
			BuildCollectionDisplay(Display, Collection);
		}
		else if (const UPCGUtilsGeometryCollectionFactoryData* Factory = Cast<UPCGUtilsGeometryCollectionFactoryData>(Data))
		{
			BuildFactoryDisplay(Display, Factory);
		}
		else
		{
			Display.Kind = Data ? Data->GetClass()->GetName() : TEXT("None");
			Display.AddSummary(TEXT("Kind"), Display.Kind);
			Display.StatusLine = TEXT("Nothing to show for this data.");
		}
		return Display;
	}

	FLinearColor GetPieceColor(int32 BoneIndex)
	{
		// Golden-ratio hue steps: neighbouring bones land far apart on the wheel, and the same bone index always
		// gets the same colour. Hues near the selection orange (15-40 degrees) are pushed past it.
		double Hue = FMath::Frac(static_cast<double>(FMath::Max(BoneIndex, 0)) * 0.6180339887498949) * 360.0;
		if (Hue >= 15.0 && Hue < 40.0) { Hue += 25.0; }
		const double Saturation = (BoneIndex % 2 == 0) ? 0.55 : 0.75;
		const double Value = (BoneIndex % 3 == 0) ? 0.95 : 0.8;
		return FLinearColor(static_cast<float>(Hue), static_cast<float>(Saturation), static_cast<float>(Value)).HSVToLinearRGB();
	}

	UPCGParamData* MakeTable(const FDisplay& Display)
	{
		UPCGParamData* Table = PCGUtilsDataDisplay::MakeSummaryTable(Display);
		if (UPCGMetadata* Metadata = Table->MutableMetadata())
		{
			FPCGMetadataAttribute<int32>* Bone = Metadata->CreateAttribute<int32>(TEXT("Bone"), INDEX_NONE, false, true);
			FPCGMetadataAttribute<int32>* Parent = Metadata->CreateAttribute<int32>(TEXT("Parent"), INDEX_NONE, false, true);
			FPCGMetadataAttribute<int32>* Level = Metadata->CreateAttribute<int32>(TEXT("Level"), INDEX_NONE, false, true);
			FPCGMetadataAttribute<FString>* Type = Metadata->CreateAttribute<FString>(TEXT("Type"), FString(), false, true);
			FPCGMetadataAttribute<int32>* Vertices = Metadata->CreateAttribute<int32>(TEXT("Vertices"), 0, false, true);
			FPCGMetadataAttribute<int32>* Triangles = Metadata->CreateAttribute<int32>(TEXT("Triangles"), 0, false, true);
			FPCGMetadataAttribute<FVector>* BoundsSize = Metadata->CreateAttribute<FVector>(TEXT("BoundsSize"), FVector::ZeroVector, false, true);
			TArray<PCGMetadataEntryKey> RowKeys;
			for (const FBoneRow& Row : Display.Bones)
			{
				const PCGMetadataEntryKey Key = Metadata->AddEntry();
				RowKeys.Add(Key);
				if (Bone) { Bone->SetValue(Key, Row.Bone); }
				if (Parent) { Parent->SetValue(Key, Row.Parent); }
				if (Level) { Level->SetValue(Key, Row.Level); }
				if (Type) { Type->SetValue(Key, Row.Type); }
				if (Vertices) { Vertices->SetValue(Key, Row.Vertices); }
				if (Triangles) { Triangles->SetValue(Key, Row.Triangles); }
				if (BoundsSize) { BoundsSize->SetValue(Key, Row.BoundsSize); }
			}

			// One column per Bones attribute (the guard included: it shows which bone each entry belongs to). A name
			// that collides with a fixed column is shown as Bone_<Name>.
			const UPCGGeometryCollectionData* Source = Display.Source.Get();
			const FPCGMetadataDomain* Bones = Source ? PCGUtilsGeometryCollectionBones::GetBonesDomain(*Source) : nullptr;
			FPCGMetadataDomain* TableDomain = Metadata->GetDefaultMetadataDomain();
			if (Bones && TableDomain && PCGUtilsGeometryCollectionBones::NumEntries(*Source) == Source->NumTransforms())
			{
				TArray<FName> Names;
				TArray<EPCGMetadataTypes> Types;
				Bones->GetAttributes(Names, Types);
				Names.Sort(FNameLexicalLess());
				for (const FName Name : Names)
				{
					const FPCGMetadataAttributeBase* SourceAttribute = Bones->GetConstAttribute(Name);
					const FName Column = TableDomain->HasAttribute(Name) ? FName(*FString::Printf(TEXT("Bone_%s"), *Name.ToString())) : Name;
					FPCGMetadataAttributeBase* Target = SourceAttribute
						? TableDomain->CopyAttribute(SourceAttribute, Column, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false)
						: nullptr;
					if (!Target) { continue; }
					for (int32 Index = 0; Index < Display.Bones.Num(); ++Index)
					{
						PCGUtilsGeometryCollectionBones::CopyValue(*SourceAttribute, Display.Bones[Index].Bone, *Target, RowKeys[Index]);
					}
				}
			}
		}
		return Table;
	}

	FString DescribeClass(const UClass* Class)
	{
		if (!Class) { return TEXT("None"); }
		FString Name = Class->GetName();
		for (const TCHAR* Prefix : { TEXT("PCGUtilsGeometryCollection"), TEXT("PCGGeometryCollection"), TEXT("PCGUtils"), TEXT("PCG") })
		{
			if (Name.RemoveFromStart(Prefix)) { break; }
		}
		for (const TCHAR* Suffix : { TEXT("SelectionFactoryData"), TEXT("FractureFactoryData"), TEXT("FactoryData") })
		{
			if (Name.RemoveFromEnd(Suffix)) { break; }
		}
		if (Name == TEXT("FractureResult")) { return TEXT("Fracture Result"); }
		return FName::NameToDisplayString(Name, false);
	}
}
