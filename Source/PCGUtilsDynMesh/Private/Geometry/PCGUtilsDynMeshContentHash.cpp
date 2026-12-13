// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshContentHash.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGData.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshContentHashPrivate
{
	// One overload per attribute type, each adding the value's exact content (never a rounded string).
	template <typename T>
	typename TEnableIf<std::is_arithmetic_v<T>>::Type AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const T& Value)
	{
		Hasher.AddValue(Value);
	}
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FVector2D& Value) { Hasher.AddValue(Value.X); Hasher.AddValue(Value.Y); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FVector& Value) { Hasher.AddVector(Value); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FVector4& Value)
	{
		Hasher.AddValue(Value.X); Hasher.AddValue(Value.Y); Hasher.AddValue(Value.Z); Hasher.AddValue(Value.W);
	}
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FQuat& Value) { Hasher.AddQuat(Value); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FRotator& Value)
	{
		Hasher.AddValue(Value.Pitch); Hasher.AddValue(Value.Yaw); Hasher.AddValue(Value.Roll);
	}
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FTransform& Value) { Hasher.AddTransform(Value); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FString& Value) { Hasher.AddText(Value); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FName& Value) { Hasher.AddText(Value.ToString()); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FSoftObjectPath& Value) { Hasher.AddText(Value.ToString()); }
	void AddAttributeValue(FPCGUtilsDynMeshHasher& Hasher, const FSoftClassPath& Value) { Hasher.AddText(Value.ToString()); }
}

FPCGUtilsDynMeshHasher::FPCGUtilsDynMeshHasher()
	: FArchiveCrc32()
{
}

void FPCGUtilsDynMeshHasher::Serialize(void* Data, int64 Num)
{
	if (Data && Num > 0)
	{
		Builder.Update(Data, static_cast<uint64>(Num));
	}
}

FArchive& FPCGUtilsDynMeshHasher::operator<<(FName& Name)
{
	AddText(Name.ToString());
	return *this;
}

FArchive& FPCGUtilsDynMeshHasher::operator<<(UObject*& Object)
{
	if (Object && ContentRoot && Object->IsIn(ContentRoot))
	{
		// An inline sub-object: its path changes whenever PCG duplicates the settings to apply overrides, and its
		// path says nothing about what is in it. Hash what it is and what it holds.
		AddValue(static_cast<uint8>(1));
		AddText(Object->GetClass()->GetPathName());
		if (!VisitedContent.Contains(Object))
		{
			VisitedContent.Add(Object);
			Object->Serialize(*this);
		}
		return *this;
	}
	// By path, as FArchiveCrc32 does for an object outside its root: stable across runs for assets.
	AddValue(static_cast<uint8>(0));
	AddText(GetPathNameSafe(Object));
	return *this;
}

void FPCGUtilsDynMeshHasher::AddText(FStringView Text)
{
	const int32 Length = Text.Len();
	Builder.Update(&Length, sizeof(Length));
	if (Length > 0)
	{
		Builder.Update(Text.GetData(), static_cast<uint64>(Length) * sizeof(TCHAR));
	}
}

void FPCGUtilsDynMeshHasher::AddVector(const FVector& Value)
{
	AddValue(Value.X); AddValue(Value.Y); AddValue(Value.Z);
}

void FPCGUtilsDynMeshHasher::AddQuat(const FQuat& Value)
{
	AddValue(Value.X); AddValue(Value.Y); AddValue(Value.Z); AddValue(Value.W);
}

void FPCGUtilsDynMeshHasher::AddTransform(const FTransform& Value)
{
	AddVector(Value.GetTranslation());
	AddQuat(Value.GetRotation());
	AddVector(Value.GetScale3D());
}

void FPCGUtilsDynMeshHasher::AddMesh(const UE::Geometry::FDynamicMesh3& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshHasher::AddMesh);
	// Writing a mesh to an archive reads it and changes nothing; the engine's own DynMesh CRC does the same through a
	// non-const reference. Serializing covers every attribute layer the mesh has, which a hand-written walk would not.
	const_cast<UE::Geometry::FDynamicMesh3&>(Mesh).Serialize(*this);

	// Serializing closes the gaps left by deleted elements, so two meshes of one shape with different element IDs
	// would serialize the same. IDs matter to everything that addresses a mesh by ID (selections, points by vertex
	// ID), so a mesh with gaps also adds which IDs it uses.
	AddValue(Mesh.MaxVertexID());
	AddValue(Mesh.MaxTriangleID());
	if (!Mesh.IsCompactV())
	{
		for (const int32 VertexID : Mesh.VertexIndicesItr()) { AddValue(VertexID); }
	}
	if (!Mesh.IsCompactT())
	{
		for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { AddValue(TriangleID); }
	}
}

void FPCGUtilsDynMeshHasher::AddSelection(const UE::Geometry::FGeometrySelection& Selection)
{
	AddValue(static_cast<uint8>(Selection.ElementType));
	AddValue(static_cast<uint8>(Selection.TopologyType));
	AddValue(Selection.Selection.Num());
	for (const uint64 EncodedID : Selection.Selection)
	{
		AddValue(EncodedID);
	}
}

void FPCGUtilsDynMeshHasher::AddDataAttributes(const UPCGData& Data, TConstArrayView<FName> ExcludedNames)
{
	const UPCGMetadata* Metadata = Data.ConstMetadata();
	const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
	if (!Domain)
	{
		AddValue(static_cast<int32>(INDEX_NONE));
		return;
	}

	TArray<FName> Names;
	TArray<EPCGMetadataTypes> Types;
	Domain->GetAttributes(Names, Types);
	Names.RemoveAll([&ExcludedNames](const FName& Name) { return ExcludedNames.Contains(Name); });
	// Name order, so the order attributes were created in cannot change the hash.
	Names.Sort([](const FName& A, const FName& B) { return A.ToString() < B.ToString(); });

	AddValue(Names.Num());
	for (const FName& Name : Names)
	{
		const FPCGMetadataAttributeBase* Attribute = Domain->GetConstAttribute(Name);
		if (!Attribute)
		{
			continue;
		}
		AddText(Name.ToString());
		const int16 TypeId = Attribute->GetTypeId();
		AddValue(TypeId);
		PCGMetadataAttribute::CallbackWithRightType(static_cast<uint16>(TypeId), [this, Attribute](auto Dummy) -> bool
		{
			using ValueType = decltype(Dummy);
			// The data domain holds one value per attribute: the first entry (the default when there is no entry).
			PCGUtilsDynMeshContentHashPrivate::AddAttributeValue(*this,
				static_cast<const FPCGMetadataAttribute<ValueType>*>(Attribute)->GetValueFromItemKey(PCGFirstEntryKey));
			return true;
		});
	}
}

void FPCGUtilsDynMeshHasher::AddMeshData(const UPCGDynamicMeshData& MeshData, TConstArrayView<FName> ExcludedDataAttributeNames)
{
	const UDynamicMesh* MeshObject = MeshData.GetDynamicMesh();
	const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
	AddValue(static_cast<uint8>(Mesh ? 1 : 0));
	if (Mesh)
	{
		AddMesh(*Mesh);
	}

	const TArray<TObjectPtr<UMaterialInterface>>& Materials = MeshData.GetMaterials();
	AddValue(Materials.Num());
	for (const TObjectPtr<UMaterialInterface>& Material : Materials)
	{
		AddText(GetPathNameSafe(Material.Get()));
	}

	AddDataAttributes(MeshData, ExcludedDataAttributeNames);
}

void FPCGUtilsDynMeshHasher::AddInputData(const UPCGData* Data, TConstArrayView<FName> ExcludedDataAttributeNames)
{
	if (!Data)
	{
		AddValue(static_cast<uint8>(0));
		return;
	}
	if (const UPCGDynamicMeshSelectionData* SelectionData = Cast<const UPCGDynamicMeshSelectionData>(Data))
	{
		AddValue(static_cast<uint8>(1));
		if (const UPCGDynamicMeshData* SourceMeshData = SelectionData->GetSourceMeshData())
		{
			AddMeshData(*SourceMeshData, ExcludedDataAttributeNames);
		}
		AddSelection(SelectionData->GetSelection());
		return;
	}
	if (const UPCGDynamicMeshData* MeshData = Cast<const UPCGDynamicMeshData>(Data))
	{
		AddValue(static_cast<uint8>(2));
		AddMeshData(*MeshData, ExcludedDataAttributeNames);
		return;
	}

	AddValue(static_cast<uint8>(3));
	AddText(Data->GetClass()->GetPathName());
	// The data's own CRC, asked for in full: a content CRC for the types that have one, and otherwise one made from the
	// object's unique ID, so data with no content to read only matches the very same object.
	AddValue(Data->GetOrComputeCrc(/*bFullDataCrc=*/true).GetValue());
}

FPCGUtilsDynMeshContentHash FPCGUtilsDynMeshHasher::Finalize() const
{
	const FXxHash128 Hash = Builder.Finalize();
	FPCGUtilsDynMeshContentHash Result;
	Result.Low = Hash.HashLow;
	Result.High = Hash.HashHigh;
	return Result;
}
