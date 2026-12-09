// Copyright Max Harris

#include "DataVisualizations/PCGUtilsDataDisplay.h"

#include "Data/PCGDynamicMeshData.h"
#include "Engine/Engine.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "PCGParamData.h"
#include "UObject/UnrealType.h"

namespace PCGUtilsDataDisplay
{
	FString Truncate(FString Value, int32 MaxLength)
	{
		if (Value.Len() > MaxLength) { Value = Value.Left(FMath::Max(MaxLength - 3, 0)) + TEXT("..."); }
		return Value;
	}

	void AddReflectedProperties(FDisplayBase& Display, const UObject* Object, const UClass* OwnerBase,
		TConstArrayView<FName> Skipped, TFunctionRef<FString(const UObject*)> DescribeObject)
	{
		if (!Object || !OwnerBase) { return; }
		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			const FProperty* Property = *It;
			const UClass* Owner = Property->GetOwnerClass();
			if (!Owner || !Owner->IsChildOf(OwnerBase)) { continue; }
			if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated)) { continue; }
			if (Skipped.Contains(Property->GetFName())) { continue; }

			FString Value;
			const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				Value = DescribeObject(ObjectProperty->GetObjectPropertyValue(ValuePtr));
			}
			else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property); ArrayProperty && ArrayProperty->Inner->IsA<FObjectPropertyBase>())
			{
				const FObjectPropertyBase* Inner = CastFieldChecked<FObjectPropertyBase>(ArrayProperty->Inner);
				FScriptArrayHelper Helper(ArrayProperty, ValuePtr);
				TArray<FString> Parts;
				for (int32 Index = 0; Index < Helper.Num(); ++Index) { Parts.Add(DescribeObject(Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)))); }
				Value = Parts.IsEmpty() ? TEXT("(none)") : FString::Join(Parts, TEXT(", "));
			}
			else
			{
				Property->ExportTextItem_Direct(Value, ValuePtr, nullptr, nullptr, PPF_None);
			}
			Display.AddSummary(Property->GetDisplayNameText().ToString(), Truncate(Value));
		}
	}

	FString ToAttributeName(const FString& Column)
	{
		// Attribute names allow letters, digits, space, _, - and / (PCGMetadataAttribute.cpp, AllowedSpecialCharacters).
		FString Name = Column;
		for (TCHAR& Character : Name)
		{
			if (!FChar::IsAlnum(Character) && Character != TEXT(' ') && Character != TEXT('_') && Character != TEXT('-') && Character != TEXT('/')) { Character = TEXT('_'); }
		}
		return Name;
	}

	UPCGParamData* MakeSummaryTable(const FDisplayBase& Display)
	{
		UPCGParamData* Table = NewObject<UPCGParamData>(GetTransientPackage(), NAME_None, RF_Transient);
		if (FPCGMetadataDomain* DataDomain = PCGUtilsDataDomain::GetMutableDataDomain(Table))
		{
			for (const TPair<FString, FString>& Row : Display.Summary)
			{
				PCGUtilsDataDomain::WriteValue(*DataDomain, FName(*ToAttributeName(Row.Key)), Row.Value);
			}
		}
		return Table;
	}

	UMaterialInterface* GetDisplayMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			// The modelling tools' vertex-colour material (ModelingComponentsModule.cpp loads the same path).
			UMaterialInterface* Material = LoadObject<UMaterial>(nullptr, TEXT("/MeshModelingToolset/Materials/M_DynamicMeshComponentVtxColor"));
			if (!Material && GEngine) { Material = GEngine->VertexColorViewModeMaterial_ColorOnly; }
			Cached = Material;
		}
		return Cached.Get();
	}

	UPCGDynamicMeshData* MakeDisplayData(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>(GetTransientPackage(), NAME_None, RF_Transient);
		UE::Geometry::FDynamicMesh3 Copy = Mesh;
		TArray<UMaterialInterface*> Materials;
		if (UMaterialInterface* Material = GetDisplayMaterial()) { Materials.Add(Material); }
		Data->Initialize(MoveTemp(Copy), Materials);
		return Data;
	}
}
