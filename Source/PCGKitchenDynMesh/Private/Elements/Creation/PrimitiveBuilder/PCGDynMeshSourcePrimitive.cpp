// Copyright Max Harris

#include "Elements/Creation/PrimitiveBuilder/PCGDynMeshSourcePrimitive.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMeshEditor.h"
#include "Elements/Creation/PrimitiveBuilder/PCGStaticMeshPrimitive.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynMeshSourcePrimitive)

#define LOCTEXT_NAMESPACE "PCGDynMeshSourcePrimitive"

void UPCGCreatePrimitiveDynMeshSettings::AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const
{
	using namespace UE::Geometry;
	if (!TargetMesh || !Mesh.IsValid())
	{
		return;
	}
	FDynamicMesh3 Copy(*Mesh);
	MeshTransforms::ApplyTransform(Copy, (FTransformSRT3d)Transform, true);
	TargetMesh->EditMesh([&Copy](FDynamicMesh3& EditMesh)
	{
		if (EditMesh.TriangleCount() == 0 && EditMesh.VertexCount() == 0)
		{
			EditMesh = MoveTemp(Copy);
		}
		else
		{
			FMeshIndexMappings Mappings;
			FDynamicMeshEditor(&EditMesh).AppendMesh(&Copy, Mappings);
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
}

TArray<UMaterialInterface*> UPCGCreatePrimitiveDynMeshSettings::GetPrimitiveMaterials() const
{
	TArray<UMaterialInterface*> Result;
	Result.Reserve(Materials.Num());
	for (const TObjectPtr<UMaterialInterface>& Material : Materials)
	{
		Result.Add(Material.Get());
	}
	return Result;
}

UPCGPrimitiveBuilderFactoryData* PCGUtilsDynMeshSourceBuilder::Make(
	FPCGContext* Context, const UPCGDynamicMeshData* Data, const FPCGUtilsFittingDetails& Fitting)
{
	const UDynamicMesh* Source = Data ? Data->GetDynamicMesh() : nullptr;
	if (!Source || !Source->GetMeshPtr() || Source->GetMeshPtr()->TriangleCount() == 0)
	{
		return nullptr;
	}
	const UE::Geometry::FDynamicMesh3& SourceMesh = *Source->GetMeshPtr();
	UPCGCreatePrimitiveDynMeshSettings* Primitive = PCGUtilsAsyncObjects::NewObject<UPCGCreatePrimitiveDynMeshSettings>(Context);
	Primitive->Mesh = MakeShared<const UE::Geometry::FDynamicMesh3>(SourceMesh);
	Primitive->ContentHash = PCGUtilsStaticMeshPrimitive::HashMeshContent(SourceMesh);
	Primitive->Materials = Data->GetMaterials();
	UPCGPrimitiveBuilderFactoryData* Factory = PCGUtilsAsyncObjects::NewObject<UPCGPrimitiveBuilderFactoryData>(Context);
	Factory->Primitive = Primitive;
	Factory->Fitting = Fitting;
	return Factory;
}

#if WITH_EDITOR
FText UPCGDynMeshBuilderFromDynMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Builder | From DynMesh");
}

FText UPCGDynMeshBuilderFromDynMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"DynMesh data as a Builder, one per input, each keeping its input's tags. The Builder's shape is the mesh as it "
		"came in: its frame is the mesh's own origin and axes and its bounds the mesh's bounding box, and Fitting places "
		"it in each seed as it places a Static Mesh. Realised with no seeds it gives the mesh back where it was. The "
		"mesh's materials are kept. Inserted when DynMesh data is wired onto a Builder pin; the other way is DynMesh | "
		"Copy Builders.");
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshBuilderFromDynMeshSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Pin = Pins.Emplace_GetRef(PCGDynMeshBuilderFromDynMeshConstants::DynMeshPin, EPCGDataType::DynamicMesh,
		/*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true);
	Pin.SetRequiredPin();
#if WITH_EDITOR
	Pin.Tooltip = LOCTEXT("DynMeshPinTooltip", "The DynMesh data to turn into Builders. One Builder comes out per DynMesh, in order.");
#endif
	Pins.Append(Super::InputPinProperties());
	return Pins;
}

UPCGCreatePrimitiveSettingsBase* UPCGDynMeshBuilderFromDynMeshSettings::MakePrimitive(
	FPCGContext* InContext, const UPCGDynamicMeshData* Data, int32 InputIndex) const
{
	const UDynamicMesh* Source = Data ? Data->GetDynamicMesh() : nullptr;
	if (!Source || !Source->GetMeshPtr())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoMesh", "Builder | From DynMesh: DynMesh input {0} holds no mesh."),
			FText::AsNumber(InputIndex)), InContext);
		return nullptr;
	}
	const UE::Geometry::FDynamicMesh3& SourceMesh = *Source->GetMeshPtr();
	if (SourceMesh.TriangleCount() == 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EmptyMesh",
			"Builder | From DynMesh: DynMesh input {0} has 0 triangles; a Builder needs at least 1."), FText::AsNumber(InputIndex)), InContext);
		return nullptr;
	}

	UPCGCreatePrimitiveDynMeshSettings* Primitive = PCGUtilsAsyncObjects::NewObject<UPCGCreatePrimitiveDynMeshSettings>(InContext);
	Primitive->Mesh = MakeShared<const UE::Geometry::FDynamicMesh3>(SourceMesh);
	Primitive->ContentHash = PCGUtilsStaticMeshPrimitive::HashMeshContent(SourceMesh);
	Primitive->Materials = Data->GetMaterials();

	if (bWarnIfNotClosed)
	{
		const int32 Open = PCGUtilsStaticMeshPrimitive::CountBoundaryEdges(SourceMesh);
		if (Open > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NotClosed",
				"Builder | From DynMesh: DynMesh input {0} is not closed: {1} boundary edges. A union or other boolean with it may give poor results; it is used as it is."),
				FText::AsNumber(InputIndex), FText::AsNumber(Open)), InContext);
		}
	}
	return Primitive;
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshBuilderFromDynMeshSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	TArray<UPCGUtilsFactoryData*> Factories;
	CreateFactoriesBase(InContext, Factories);
	return Factories.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshFactoryData>(Factories[0]);
}

void UPCGDynMeshBuilderFromDynMeshSettings::CreateFactoriesBase(FPCGContext* InContext, TArray<UPCGUtilsFactoryData*>& OutFactories) const
{
	check(InContext);
	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGDynMeshBuilderFromDynMeshConstants::DynMeshPin);
	TArray<UPCGUtilsFactoryData*> Made;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGDynamicMeshData* Data = Cast<const UPCGDynamicMeshData>(Inputs[Index].Data);
		if (!Data)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotDynMesh",
				"Builder | From DynMesh: DynMesh input {0} is {1}; the DynMesh pin takes DynMesh data only."), FText::AsNumber(Index),
				FText::FromString(Inputs[Index].Data ? Inputs[Index].Data->GetClass()->GetName() : FString(TEXT("empty")))), InContext);
			return;
		}
		UPCGCreatePrimitiveSettingsBase* Primitive = MakePrimitive(InContext, Data, Index);
		if (!Primitive)
		{
			return;
		}
		UPCGPrimitiveBuilderFactoryData* Factory = PCGUtilsAsyncObjects::NewObject<UPCGPrimitiveBuilderFactoryData>(InContext);
		Factory->Primitive = Primitive;
		Factory->Fitting = Fitting;
		// The provider base's own setup, past the primitive base (which would ask for one options object).
		UPCGUtilsDynMeshFactoryData* Result = UPCGUtilsDynMeshFactoryProviderSettings::CreateFactory(InContext, Factory);
		if (!Result)
		{
			return;
		}
		Made.Add(Result);
	}
	// All or nothing, so outputs always line up with inputs.
	OutFactories.Append(Made);
}

#undef LOCTEXT_NAMESPACE
