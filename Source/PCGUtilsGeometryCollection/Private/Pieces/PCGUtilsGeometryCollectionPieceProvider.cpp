// Copyright Max Harris

#include "Pieces/PCGUtilsGeometryCollectionPieceProvider.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsDynMeshData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Dataflow/DataflowSelection.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGUtilsGeometryCollection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsGeometryCollectionPieceProvider"

namespace PCGUtilsGeometryCollectionPieceProviderInternal
{
	using namespace UE::Geometry;

	/** Summed face normals (not normalised) per collection vertex of one geometry, from the collection's own arrays. */
	void AccumulateNormals(const FGeometryCollection& Collection, int32 GeometryIndex, TArray<FVector3d>& OutNormals)
	{
		const int32 VertexStart = Collection.VertexStart[GeometryIndex];
		const int32 VertexCount = Collection.VertexCount[GeometryIndex];
		const int32 FaceStart = Collection.FaceStart[GeometryIndex];
		const int32 FaceCount = Collection.FaceCount[GeometryIndex];
		OutNormals.Init(FVector3d::ZeroVector, VertexCount);
		for (int32 Face = FaceStart; Face < FaceStart + FaceCount; ++Face)
		{
			const FIntVector& Tri = Collection.Indices[Face];
			const FVector3d A(Collection.Vertex[Tri.X]);
			const FVector3d B(Collection.Vertex[Tri.Y]);
			const FVector3d C(Collection.Vertex[Tri.Z]);
			// Twice the area times the unit normal, so larger faces count for more.
			const FVector3d Weighted = FVector3d::CrossProduct(B - A, C - A);
			for (const int32 Vertex : { Tri.X, Tri.Y, Tri.Z })
			{
				const int32 Local = Vertex - VertexStart;
				if (Local >= 0 && Local < VertexCount)
				{
					OutNormals[Local] += Weighted;
				}
			}
		}
	}

	/** Collection vertices of one piece closer than this (bone space, cm) are one corner of its working mesh. */
	constexpr double WeldTolerance = 1.e-4;

	class FSession final : public IPCGUtilsDynMeshPieceSession
	{
	public:
		struct FPieceState
		{
			int32 Bone = INDEX_NONE;
			int32 GeometryIndex = INDEX_NONE;
			TSharedPtr<const FPCGUtilsGeometryCollectionPieceMeshView> View;
			/** The triangles handed out, by triangle ID. */
			TArray<FIndex3i> Triangles;
			bool bChanged = false;
		};

		const UPCGGeometryCollectionData* Source = nullptr;
		TSharedPtr<FGeometryCollection> Working;
		TArray<FTransform> GlobalTransforms;
		TArray<FPieceState> Pieces;
		TArray<UMaterialInterface*> Materials;
		TArray<FName> BoneAttributeNames;
		int32 InputIndex = 0;

		virtual int32 Num() const override { return Pieces.Num(); }

		virtual bool Take(FPCGContext* Context, int32 Index, FPCGUtilsDynMeshPiece& OutPiece) override
		{
			FPieceState& State = Pieces[Index];
			OutPiece.Label = FText::Format(LOCTEXT("BoneLabel", "bone {0}"), FText::AsNumber(State.Bone));
			const FGeometryCollection& Collection = Source->GetCollection();
			State.View = Source->GetPieceMeshCache().GetOrBuild(Collection, State.GeometryIndex);
			if (!State.View || !State.View->IsValid())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoView",
					"GC input {0}, {1}: the piece's geometry (geometry index {2}) could not be read as a mesh."),
					FText::AsNumber(InputIndex), OutPiece.Label, FText::AsNumber(State.GeometryIndex)), Context);
				return false;
			}

			FDynamicMesh3 Mesh(*State.View->Mesh);
			{
				// Triangle IDs and corner order survive the weld, which is what GiveBack maps positions through.
				FMergeCoincidentMeshEdges Welder(&Mesh);
				// A cut leaves the two sides of a corner a rounding error apart, so an exact match is not enough.
				Welder.MergeVertexTolerance = WeldTolerance;
				Welder.MergeSearchTolerance = WeldTolerance * 2.0;
				Welder.bWeldAttrsOnMergedEdges = false;
				Welder.Apply();
			}
			const FTransform& BoneToCollection = GlobalTransforms[State.Bone];
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				Mesh.SetVertex(VertexID, BoneToCollection.TransformPosition(Mesh.GetVertex(VertexID)));
			}
			State.Triangles.SetNumUninitialized(Mesh.MaxTriangleID());
			for (int32 TriangleID = 0; TriangleID < Mesh.MaxTriangleID(); ++TriangleID)
			{
				State.Triangles[TriangleID] = Mesh.IsTriangle(TriangleID) ? Mesh.GetTriangle(TriangleID) : FIndex3i::Invalid();
			}

			UPCGUtilsDynMeshData* MeshData = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshData>(Context);
			MeshData->Initialize(MoveTemp(Mesh), Materials);
			WritePieceData(*MeshData, State.Bone);
			OutPiece.MeshData = MeshData;
			return true;
		}

		/** The collection's @Data, then this bone's Bones attributes, on the piece's @Data. */
		void WritePieceData(UPCGDynamicMeshData& MeshData, int32 Bone) const
		{
			const UPCGMetadata* SourceMetadata = Source->ConstMetadata();
			UPCGMetadata* TargetMetadata = MeshData.MutableMetadata();
			FPCGMetadataDomain* Target = TargetMetadata ? TargetMetadata->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
			if (!SourceMetadata || !Target)
			{
				return;
			}
			if (const FPCGMetadataDomain* SourceData = SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Data))
			{
				Target->InitializeAsCopy(FPCGMetadataDomainInitializeParams(SourceData));
			}
			if (Target->GetItemCountForChild() == 0)
			{
				Target->AddEntry();
			}
			const FPCGMetadataDomain* Bones = PCGUtilsGeometryCollectionBones::GetBonesDomain(*Source);
			if (!Bones)
			{
				return;
			}
			for (const FName Name : BoneAttributeNames)
			{
				const FPCGMetadataAttributeBase* SourceAttribute = Bones->GetConstAttribute(Name);
				if (!SourceAttribute)
				{
					continue;
				}
				// The bone's value replaces a collection value of the same name (Open warned about it).
				if (Target->HasAttribute(Name))
				{
					Target->DeleteAttribute(Name);
				}
				if (FPCGMetadataAttributeBase* TargetAttribute =
					Target->CopyAttribute(SourceAttribute, Name, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false))
				{
					PCGUtilsGeometryCollectionBones::CopyValue(*SourceAttribute, Bone, *TargetAttribute, PCGFirstEntryKey);
				}
			}
		}

		virtual bool GiveBack(FPCGContext* Context, int32 Index, const FPCGUtilsDynMeshPiece& Piece, FText& OutError) override
		{
			FPieceState& State = Pieces[Index];
			const UDynamicMesh* MeshObject = Piece.MeshData ? Piece.MeshData->GetDynamicMesh() : nullptr;
			const FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
			if (!Mesh)
			{
				OutError = FText::Format(LOCTEXT("NoMeshBack", "{0}: the operation left no mesh for this piece."), Piece.Label);
				return false;
			}

			// Rule 1: the triangles are the ones handed out. Moved vertices cannot open an edge; changed triangles can,
			// and writing them back is not supported yet.
			if (Mesh->MaxTriangleID() != State.Triangles.Num())
			{
				OutError = FText::Format(LOCTEXT("TriangleCountChanged",
					"{0}: the operation changed the piece's triangles (triangle IDs up to {1} were handed out, {2} came back). Only operations that move vertices can run on a GC."),
					Piece.Label, FText::AsNumber(State.Triangles.Num()), FText::AsNumber(Mesh->MaxTriangleID()));
				return false;
			}
			for (int32 TriangleID = 0; TriangleID < State.Triangles.Num(); ++TriangleID)
			{
				const FIndex3i Now = Mesh->IsTriangle(TriangleID) ? Mesh->GetTriangle(TriangleID) : FIndex3i::Invalid();
				if (Now != State.Triangles[TriangleID])
				{
					OutError = FText::Format(LOCTEXT("TriangleChanged",
						"{0}: the operation changed triangle {1} of the piece (it was removed or now joins other vertices). Only operations that move vertices can run on a GC."),
						Piece.Label, FText::AsNumber(TriangleID));
					return false;
				}
			}
			// Rule 2: every position is a number.
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FVector3d Position = Mesh->GetVertex(VertexID);
				if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || !FMath::IsFinite(Position.Z))
				{
					OutError = FText::Format(LOCTEXT("NotFinite",
						"{0}: the operation left vertex {1} of the piece at a position that is not a finite number."),
						Piece.Label, FText::AsNumber(VertexID));
					return false;
				}
			}

			FGeometryCollection& Collection = *Working;
			const FPCGUtilsGeometryCollectionPieceMeshView& View = *State.View;
			const FDynamicMesh3& ViewMesh = *View.Mesh;
			const FTransform& BoneToCollection = GlobalTransforms[State.Bone];

			// Which way the collection's stored normals face relative to its triangle winding, measured before anything
			// moves, so the recomputed normals face the same way.
			TArray<FVector3d> Normals;
			AccumulateNormals(Collection, State.GeometryIndex, Normals);
			const int32 VertexStart = Collection.VertexStart[State.GeometryIndex];
			double Agreement = 0.0;
			for (int32 Local = 0; Local < Normals.Num(); ++Local)
			{
				Agreement += FVector3d::DotProduct(Normals[Local].GetSafeNormal(), FVector3d(Collection.Normal[VertexStart + Local]));
			}
			const double Facing = Agreement < 0.0 ? -1.0 : 1.0;

			// Corner by corner: the working triangle has the view triangle's ID and corner order, and each view corner is
			// one collection vertex. Every collection vertex of a welded corner so receives the welded position.
			bool bMoved = false;
			for (int32 TriangleID = 0; TriangleID < State.Triangles.Num(); ++TriangleID)
			{
				if (!ViewMesh.IsTriangle(TriangleID) || !Mesh->IsTriangle(TriangleID))
				{
					continue;
				}
				const FIndex3i ViewTriangle = ViewMesh.GetTriangle(TriangleID);
				const FIndex3i WorkingTriangle = State.Triangles[TriangleID];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 CollectionVertex = View.GetCollectionVertexIndex(ViewTriangle[Corner]);
					if (CollectionVertex == INDEX_NONE)
					{
						continue;
					}
					const FVector3f Position(BoneToCollection.InverseTransformPosition(Mesh->GetVertex(WorkingTriangle[Corner])));
					if (!Position.Equals(Collection.Vertex[CollectionVertex], 1.e-5f))
					{
						Collection.Vertex[CollectionVertex] = Position;
						bMoved = true;
					}
				}
			}
			if (!bMoved)
			{
				return true;
			}

			AccumulateNormals(Collection, State.GeometryIndex, Normals);
			for (int32 Local = 0; Local < Normals.Num(); ++Local)
			{
				const int32 Vertex = VertexStart + Local;
				const FVector3f OldNormal = Collection.Normal[Vertex];
				const FVector3f OldU = Collection.TangentU[Vertex];
				const FVector3f OldV = Collection.TangentV[Vertex];
				const FVector3d Summed = Normals[Local] * Facing;
				if (Summed.SquaredLength() < UE_DOUBLE_SMALL_NUMBER)
				{
					// A vertex on no face, or only on faces with no area: keep what it had.
					continue;
				}
				const FVector3f Normal(Summed.GetUnsafeNormal());
				const float Handedness = FVector3f::DotProduct(FVector3f::CrossProduct(OldNormal, OldU), OldV) < 0.0f ? -1.0f : 1.0f;
				FVector3f U = OldU - Normal * FVector3f::DotProduct(OldU, Normal);
				if (!U.Normalize())
				{
					FVector3f Unused;
					Normal.FindBestAxisVectors(U, Unused);
				}
				Collection.Normal[Vertex] = Normal;
				Collection.TangentU[Vertex] = U;
				Collection.TangentV[Vertex] = FVector3f::CrossProduct(Normal, U) * Handedness;
			}
			State.bChanged = true;
			return true;
		}

		virtual const UPCGData* Publish(FPCGContext* Context) override
		{
			FPCGUtilsGeometryCollectionMutationResult Mutation;
			for (const FPieceState& State : Pieces)
			{
				if (State.bChanged)
				{
					Mutation.bGeometryChanged = true;
					Mutation.DirtyGeometryIndices.Add(State.GeometryIndex);
				}
			}
			if (!Mutation.bGeometryChanged)
			{
				return Source;
			}
			UE_LOG(LogPCGUtilsGeometryCollection, Verbose, TEXT("GC input %d: %d of %d chosen pieces changed; publishing a revision."),
				InputIndex, Mutation.DirtyGeometryIndices.Num(), Pieces.Num());
			return PCGUtilsGeometryCollectionRevisionPublisher::PublishRevision(Context, Source, Working.ToSharedRef(), Mutation);
		}
	};
}

FPCGDataTypeIdentifier FPCGUtilsGeometryCollectionPieceProvider::GetDataTypes() const
{
	return FPCGDataTypeIdentifier(FPCGGeometryCollectionDataTypeInfo::AsId());
}

FPCGDataTypeIdentifier FPCGUtilsGeometryCollectionPieceProvider::GetPieceSelectorTypes() const
{
	return FPCGDataTypeIdentifier(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId());
}

bool FPCGUtilsGeometryCollectionPieceProvider::HandlesData(const UPCGData* Data) const
{
	return Data && Data->IsA<UPCGGeometryCollectionData>();
}

bool FPCGUtilsGeometryCollectionPieceProvider::IsPieceSelector(const UPCGData* Data) const
{
	return Data && Data->IsA<UPCGUtilsGeometryCollectionSelectionFactoryData>();
}

TSharedPtr<IPCGUtilsDynMeshPieceSession> FPCGUtilsGeometryCollectionPieceProvider::Open(FPCGContext* Context, const UPCGData* Input,
	TConstArrayView<const UPCGData*> PieceSelectors, int32 InputIndex) const
{
	using namespace PCGUtilsGeometryCollectionPieceProviderInternal;

	const UPCGGeometryCollectionData* Source = Cast<UPCGGeometryCollectionData>(Input);
	if (!Source || !Source->HasCollection())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoCollection",
			"GC input {0}: the data holds no Geometry Collection."), FText::AsNumber(InputIndex)), Context);
		return nullptr;
	}
	if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *Source, InputIndex))
	{
		return nullptr;
	}
	const FGeometryCollection& Collection = Source->GetCollection();

	// The pieces to run on: every piece, or the pieces under the bones the selectors choose.
	TArray<int32> PieceBones;
	if (PieceSelectors.IsEmpty())
	{
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, PieceBones);
	}
	else
	{
		TArray<TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData>> Factories;
		for (const UPCGData* Selector : PieceSelectors)
		{
			if (const UPCGUtilsGeometryCollectionSelectionFactoryData* Factory = Cast<UPCGUtilsGeometryCollectionSelectionFactoryData>(Selector))
			{
				Factories.Add(Factory);
			}
		}
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext Evaluation(*Source, Collection);
		FDataflowTransformSelection Selection;
		if (!PCGUtilsGeometryCollectionSelectionFactories::EvaluateAndUnion(Factories, Evaluation, Context, Selection))
		{
			return nullptr;
		}
		TSet<int32> Unique;
		for (const int32 Bone : Selection.AsArrayValidated(Collection))
		{
			TArray<int32> Under;
			PCGUtilsGeometryCollectionHierarchy::GatherPiecesUnder(Collection, Bone, Under);
			Unique.Append(Under);
		}
		PieceBones = Unique.Array();
		PieceBones.Sort();
	}

	const TSharedRef<FSession> Session = MakeShared<FSession>();
	Session->Source = Source;
	Session->InputIndex = InputIndex;
	Session->Working = Source->CreateMutableCopy();
	PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Collection, Session->GlobalTransforms);
	for (const TObjectPtr<UMaterialInterface>& Material : Source->GetMaterials())
	{
		Session->Materials.Add(Material);
	}
	Session->BoneAttributeNames = PCGUtilsGeometryCollectionBones::GetUserAttributeNames(*Source);
	for (const int32 Bone : PieceBones)
	{
		if (!Session->GlobalTransforms.IsValidIndex(Bone) || !Collection.TransformToGeometryIndex.GetConstArray().IsValidIndex(Bone))
		{
			continue;
		}
		const int32 GeometryIndex = Collection.TransformToGeometryIndex[Bone];
		if (GeometryIndex == INDEX_NONE)
		{
			continue;
		}
		FSession::FPieceState& State = Session->Pieces.AddDefaulted_GetRef();
		State.Bone = Bone;
		State.GeometryIndex = GeometryIndex;
	}

	// A name on both domains: the piece's @Data can hold one of them. Say which.
	if (const UPCGMetadata* Metadata = Source->ConstMetadata())
	{
		if (const FPCGMetadataDomain* DataDomain = Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data))
		{
			for (const FName Name : Session->BoneAttributeNames)
			{
				if (DataDomain->HasAttribute(Name))
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NameOnBothDomains",
						"GC input {0}: attribute '{1}' exists on both @Data and Bones. A mesh node reads one value per piece, and uses the bone's value; rename one of them to read the collection's."),
						FText::AsNumber(InputIndex), FText::FromName(Name)), Context);
				}
			}
		}
	}
	return Session;
}

#undef LOCTEXT_NAMESPACE
