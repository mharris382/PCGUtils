// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Hash/xxhash.h"
#include "Serialization/ArchiveCrc32.h"

class UPCGData;
class UPCGDynamicMeshData;
namespace UE::Geometry
{
	class FDynamicMesh3;
	struct FGeometrySelection;
}

/** A 128-bit hash of content. Equal content gives an equal hash; a collision between different content is not a practical concern. */
struct PCGKITCHENDYNMESHCORE_API FPCGUtilsDynMeshContentHash
{
	uint64 Low = 0;
	uint64 High = 0;

	bool operator==(const FPCGUtilsDynMeshContentHash& Other) const { return Low == Other.Low && High == Other.High; }
	bool operator!=(const FPCGUtilsDynMeshContentHash& Other) const { return !(*this == Other); }
	friend uint32 GetTypeHash(const FPCGUtilsDynMeshContentHash& Hash) { return ::GetTypeHash(Hash.Low ^ Hash.High); }
	FString ToString() const { return FString::Printf(TEXT("%016llx%016llx"), High, Low); }
};

/**
 * Builds a content hash of DynMesh data, and of anything that can add itself to a CRC.
 *
 * It is an FArchiveCrc32, so every existing AddToCrc(FArchiveCrc32&) in PCG and in this plugin (settings, Selectors,
 * Builders, point data) feeds it unchanged, but what it keeps is 128 bits, not 32. GetCrc() on it is meaningless: read
 * Finalize().
 *
 * What a mesh hash reads: the whole FDynamicMesh3 as it serializes (vertices, triangles and every attribute layer), so
 * a change to a UV, a colour, a material ID or a PolyGroup changes the hash, plus which vertex and triangle IDs are in
 * use. Two meshes of the same shape whose IDs differ hash differently; that only costs a rebuild, never a wrong reuse.
 *
 * Cost: one pass over the mesh, every time it is asked. Nothing is remembered on the data, because DynMesh data can be
 * changed in place by a node that steals it, which would leave a remembered hash describing a mesh that is gone.
 */
class PCGKITCHENDYNMESHCORE_API FPCGUtilsDynMeshHasher final : public FArchiveCrc32
{
public:
	FPCGUtilsDynMeshHasher();

	//~Begin FArchive interface
	virtual void Serialize(void* Data, int64 Num) override;
	virtual FArchive& operator<<(FName& Name) override;
	virtual FArchive& operator<<(UObject*& Object) override;
	virtual FString GetArchiveName() const override { return TEXT("FPCGUtilsDynMeshHasher"); }
	//~End FArchive interface
	using FArchiveCrc32::operator<<;

	/**
	 * Objects inside Root (a settings object's inline sub-objects) are hashed by their class and contents from now on.
	 * Every other object is hashed by its path: an asset a setting points at is the same until it points at another
	 * one, so editing the asset itself does not change the hash. Set it before serializing Root.
	 */
	void SetContentRoot(const UObject* Root) { ContentRoot = Root; }

	/** The raw bytes of a value with no padding and no pointers (numbers, enums). */
	template <typename T>
	void AddValue(const T& Value)
	{
		static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "AddValue takes numbers and enums; add other types field by field.");
		Builder.Update(&Value, sizeof(T));
	}

	/** Text, with its length, so "ab" + "c" and "a" + "bc" differ. */
	void AddText(FStringView Text);

	void AddVector(const FVector& Value);
	void AddQuat(const FQuat& Value);
	void AddTransform(const FTransform& Value);

	/** Every vertex, triangle and attribute layer of Mesh. */
	void AddMesh(const UE::Geometry::FDynamicMesh3& Mesh);

	/** The selection's element and topology type and its elements, in their stored order. */
	void AddSelection(const UE::Geometry::FGeometrySelection& Selection);

	/**
	 * Every @Data attribute of Data: name, type and value, in name order. ExcludedNames are left out; pass the mesh
	 * identity attribute names, which are different on every run of a graph for the same mesh.
	 */
	void AddDataAttributes(const UPCGData& Data, TConstArrayView<FName> ExcludedNames);

	/** The mesh, its material list (by path) and its @Data attributes (see AddDataAttributes). */
	void AddMeshData(const UPCGDynamicMeshData& MeshData, TConstArrayView<FName> ExcludedDataAttributeNames);

	/**
	 * Any data a node received on a pin. DynMesh data and DynMesh Selection data are hashed by content (see
	 * AddMeshData). Other data adds its own full CRC when its type has one (points, splines, Selectors, Builders,
	 * Painters); a type that has none adds its unique object ID, so it only matches the very same object.
	 */
	void AddInputData(const UPCGData* Data, TConstArrayView<FName> ExcludedDataAttributeNames);

	FPCGUtilsDynMeshContentHash Finalize() const;

private:
	FXxHash128Builder Builder;
	const UObject* ContentRoot = nullptr;
	/** Objects inside ContentRoot already hashed, so a cycle of references ends. */
	TSet<const UObject*> VisitedContent;
};
