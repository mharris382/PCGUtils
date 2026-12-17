// Copyright Max Harris

#include "Data/PCGUtilsPackedDynMesh.h"

#include "Async/ParallelFor.h"
#include "Data/PCGBasePointData.h"
#include "Geometry/PCGUtilsDynMeshContentHash.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"

namespace PCGUtilsPackedDynMesh
{
	namespace
	{
		using FMeshList = TArray<TObjectPtr<UPCGUtilsPackedDynMesh>>;

		/** Meshes of graphs that ran without a component, each list alive as long as the point data it was made for. */
		class FCarrierMeshes final : public FGCObject
		{
		public:
			static FCarrierMeshes& Get()
			{
				static FCarrierMeshes* Instance = new FCarrierMeshes();
				return *Instance;
			}

			void Add(const UPCGData* InCarrier, const FMeshList& InMeshes)
			{
				for (auto It = MeshesByCarrier.CreateIterator(); It; ++It)
				{
					if (!It.Key().IsValid())
					{
						It.RemoveCurrent();
					}
				}
				MeshesByCarrier.FindOrAdd(InCarrier).Append(InMeshes);
			}

			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				for (TPair<TWeakObjectPtr<const UPCGData>, FMeshList>& Pair : MeshesByCarrier)
				{
					if (Pair.Key.IsValid())
					{
						Collector.AddReferencedObjects(Pair.Value);
					}
				}
			}
			virtual FString GetReferencerName() const override { return TEXT("PCGUtilsPackedDynMesh"); }

		private:
			TMap<TWeakObjectPtr<const UPCGData>, FMeshList> MeshesByCarrier;
		};

		FPCGUtilsDynMeshContentHash HashOf(const UE::Geometry::FDynamicMesh3& InMesh)
		{
			FPCGUtilsDynMeshHasher Hasher;
			Hasher.AddMesh(InMesh);
			return Hasher.Finalize();
		}

		FName NameOf(const FPCGUtilsDynMeshContentHash& InMeshHash, const TArray<TObjectPtr<UMaterialInterface>>& InMaterials)
		{
			FPCGUtilsDynMeshHasher Hasher;
			Hasher.AddValue(InMeshHash.Low);
			Hasher.AddValue(InMeshHash.High);
			for (const TObjectPtr<UMaterialInterface>& Material : InMaterials)
			{
				Hasher.AddText(Material ? Material->GetPathName() : FString());
			}
			return FName(TEXT("PackedDynMesh_") + Hasher.Finalize().ToString());
		}
	}

	TArray<FSoftObjectPath> Store(FPCGContext* InContext, const UPCGData* InCarrier, TArray<FItem>&& InItems)
	{
		check(IsInGameThread());
		check(InContext && InCarrier);

		IPCGGraphExecutionSource* Source = InContext->ExecutionSource.Get();
		UObject* SourceObject = Cast<UObject>(Source);
		FPCGManagedResourceContainerHelper Container(Source);
		const bool bHasContainer = SourceObject && Container.IsValid();
		UObject* Outer = bHasContainer ? SourceObject : static_cast<UObject*>(GetTransientPackage());

		TArray<FPCGUtilsDynMeshContentHash> Hashes;
		Hashes.SetNum(InItems.Num());
		ParallelFor(InItems.Num(), [&InItems, &Hashes](int32 Index) { Hashes[Index] = HashOf(InItems[Index].Mesh); });

		FMeshList Stored;
		Stored.Reserve(InItems.Num());
		TSet<const UPCGUtilsPackedDynMesh*> Checked;
		for (int32 Index = 0; Index < InItems.Num(); ++Index)
		{
			FItem& Item = InItems[Index];
			const FName Name = NameOf(Hashes[Index], Item.Materials);
			UPCGUtilsPackedDynMesh* Mesh = FindObjectFast<UPCGUtilsPackedDynMesh>(Outer, Name);
			bool bFill = Mesh == nullptr;
			if (!Mesh)
			{
				Mesh = NewObject<UPCGUtilsPackedDynMesh>(Outer, Name, RF_Transient);
				Mesh->Materials = Item.Materials;
			}
			else if (!Checked.Contains(Mesh))
			{
				// From an earlier generation. Anything that holds the path could have edited it since.
				bFill = HashOf(Mesh->GetMeshRef()) != Hashes[Index];
			}
			if (bFill)
			{
				Mesh->SetMesh(MoveTemp(Item.Mesh));
			}
			Checked.Add(Mesh);
			Stored.Add(Mesh);
		}

		TArray<FSoftObjectPath> Paths;
		Paths.Reserve(Stored.Num());
		for (const TObjectPtr<UPCGUtilsPackedDynMesh>& Mesh : Stored)
		{
			Paths.Emplace(Mesh.Get());
		}

		if (bHasContainer)
		{
			UPCGUtilsPackedDynMeshResource* Resource = NewObject<UPCGUtilsPackedDynMeshResource>(SourceObject);
			Resource->Meshes = MoveTemp(Stored);
			Container.AddManagedResource(Resource);
		}
		else
		{
			FCarrierMeshes::Get().Add(InCarrier, Stored);
		}
		return Paths;
	}

	bool WritePaths(UPCGBasePointData& InOutPoints, FName InAttributeName, TConstArrayView<FSoftObjectPath> InPaths)
	{
		check(InOutPoints.GetNumPoints() == InPaths.Num());
		FPCGMetadataDomain* Domain = InOutPoints.MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		if (!Domain || Domain->HasAttribute(InAttributeName))
		{
			return false;
		}
		FPCGMetadataAttribute<FSoftObjectPath>* Attribute = Domain->CreateAttribute<FSoftObjectPath>(
			InAttributeName, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
		if (!Attribute)
		{
			return false;
		}
		auto Entries = InOutPoints.GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < InPaths.Num(); ++Index)
		{
			Domain->InitializeOnSet(Entries[Index]);
			Attribute->SetValue(Entries[Index], InPaths[Index]);
		}
		return true;
	}
}
