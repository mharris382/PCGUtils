// Copyright Max Harris

#include "Elements/Topology/PCGUtilsDynMeshMirrorObject.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshMirrorObject"

namespace PCGUtilsDynMeshMirrorObjectPrivate
{
	FText DataClassName(const UPCGData* Data)
	{
		return Data ? FText::FromString(Data->GetClass()->GetName()) : LOCTEXT("NullData", "null data");
	}
}

FPCGPinProperties FPCGUtilsDynMeshMirrorObject::MakePin(const FText& Tooltip)
{
	FPCGDataTypeIdentifier ReferenceTypes(EPCGDataType::DynamicMesh);
	ReferenceTypes |= FPCGDataTypeIdentifier(EPCGDataType::Point);
	ReferenceTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	return FPCGPinProperties(PCGDynMeshMirrorConstants::MirrorObjectPin, ReferenceTypes,
		/*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false, Tooltip);
}

bool FPCGUtilsDynMeshMirrorObject::Validate(FPCGContext* InContext, FName MainInputPin, const FText& NodeTitle,
	bool bBuilderInputsNeedBuilder, FText& OutError)
{
	using namespace PCGUtilsDynMeshMirrorObjectPrivate;

	if (!InContext)
	{
		return true;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
	if (References.IsEmpty())
	{
		// Nothing connected: the mesh is mirrored about itself.
		return true;
	}
	if (References.Num() != 1)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectCount", "{0}: the Mirror Object pin has {1} data; it takes exactly 1."),
			NodeTitle, FText::AsNumber(References.Num()));
		return false;
	}
	const UPCGData* Reference = References[0].Data;
	const bool bBuilderReference = Reference && Reference->IsA<UPCGUtilsDynMeshBuilderFactoryData>();
	const UPCGBasePointData* PointReference = Cast<UPCGBasePointData>(Reference);
	const bool bMeshReference = Reference && Reference->IsA<UPCGDynamicMeshData>();
	if (!bBuilderReference && !PointReference && !bMeshReference)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectType",
			"{0}: the Mirror Object pin has {1}; it takes a DynMesh, a point data or a Builder."),
			NodeTitle, DataClassName(Reference));
		return false;
	}
	if (PointReference && PointReference->GetNumPoints() != 1)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectPointCount",
			"{0}: the Mirror Object pin's point data has {1} points; it takes exactly 1."),
			NodeTitle, FText::AsNumber(PointReference->GetNumPoints()));
		return false;
	}
	if (bBuilderInputsNeedBuilder && !bBuilderReference)
	{
		const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(MainInputPin);
		for (int32 Index = 0; Index < Inputs.Num(); ++Index)
		{
			if (Inputs[Index].Data && Inputs[Index].Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>())
			{
				OutError = FText::Format(LOCTEXT("BuilderNeedsBuilderReference",
					"{0}: input {1} is a Builder, so the Mirror Object pin must hold a Builder; it has {2}."),
					NodeTitle, FText::AsNumber(Index), DataClassName(Reference));
				return false;
			}
		}
	}
	return true;
}

const UPCGUtilsDynMeshBuilderFactoryData* FPCGUtilsDynMeshMirrorObject::GetDeferredBuilder(FPCGContext* InContext)
{
	if (!InContext)
	{
		return nullptr;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
	return References.Num() == 1 ? Cast<UPCGUtilsDynMeshBuilderFactoryData>(References[0].Data) : nullptr;
}

void FPCGUtilsDynMeshMirrorObject::Capture(FPCGContext* InContext, FName MainInputPin, const FText& RealizeNodeName)
{
	if (!InContext)
	{
		return;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
	const UPCGData* Reference = References.Num() == 1 ? References[0].Data.Get() : nullptr;
	if (const UPCGDynamicMeshData* MeshReference = Cast<UPCGDynamicMeshData>(Reference))
	{
		ReferenceKind = EReferenceKind::Mesh;
		ReferenceVertices = MakeShared<const TArray<FVector>>(MeshPositions(MeshReference));
	}
	else if (const UPCGBasePointData* PointReference = Cast<UPCGBasePointData>(Reference))
	{
		if (PointReference->GetNumPoints() == 1)
		{
			ReferenceKind = EReferenceKind::Point;
			ReferencePointTransform = PointReference->GetConstTransformValueRange()[0];
			ReferencePointBounds = FBox(PointReference->GetConstBoundsMinValueRange()[0], PointReference->GetConstBoundsMaxValueRange()[0]);
		}
	}
	else if (const UPCGUtilsDynMeshBuilderFactoryData* BuilderReference = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Reference))
	{
		ReferenceKind = EReferenceKind::Builder;
		// A Builder input realises the reference for its own seed. Anything else has no seed, so the reference is
		// realised once here, as authored in the actor's local space, which is the space DynMesh data is in.
		const bool bAnyOtherInput = InContext->InputData.GetInputsByPin(MainInputPin).ContainsByPredicate(
			[](const FPCGTaggedData& Input) { return Input.Data && !Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>(); });
		if (bAnyOtherInput)
		{
			FPCGUtilsDynMeshBuildResult Authored;
			if (PCGUtilsDynMeshBuilderRealization::BuildAuthored(InContext, *BuilderReference,
				EPCGUtilsDynMeshBuilderSpace::ActorLocal, RealizeNodeName, Authored))
			{
				ReferenceVertices = MakeShared<const TArray<FVector>>(MeshPositions(Authored.MeshData));
				bHasReferenceFrame = Authored.bHasBuilderFrame;
				ReferenceFrame = Authored.BuilderFrame;
			}
		}
	}
}

FTransform FPCGUtilsDynMeshMirrorObject::GetVerticesCentreFrame() const
{
	FBox Bounds(ForceInit);
	if (ReferenceVertices)
	{
		for (const FVector& Position : *ReferenceVertices)
		{
			Bounds += Position;
		}
	}
	return Bounds.IsValid ? FTransform(Bounds.GetCenter()) : FTransform::Identity;
}

TArray<FVector> FPCGUtilsDynMeshMirrorObject::MeshPositions(const UPCGDynamicMeshData* Data)
{
	TArray<FVector> Positions;
	const UE::Geometry::FDynamicMesh3* Mesh = Data && Data->GetDynamicMesh() ? Data->GetDynamicMesh()->GetMeshPtr() : nullptr;
	if (Mesh)
	{
		Positions.Reserve(Mesh->VertexCount());
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			Positions.Add(FVector(Mesh->GetVertex(VertexID)));
		}
	}
	return Positions;
}

#undef LOCTEXT_NAMESPACE
