// Copyright Max Harris

#include "Elements/PCGNiagaraWriteUserParameters.h"

#include "PCGUtilsNiagara.h"

#include "PCGContext.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Data/PCGBasePointData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTraits.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Utils/PCGLogErrors.h"

#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#define LOCTEXT_NAMESPACE "PCGNiagaraWriteUserParameters"

const FName UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel = TEXT("Arrays");

FPCGNiagaraUserParameterMapping::FPCGNiagaraUserParameterMapping()
{
	Source.Update(TEXT("@Last"));
}

FPCGNiagaraArrayParameterMapping::FPCGNiagaraArrayParameterMapping()
{
	Source.Update(TEXT("$Position"));
}

UPCGNiagaraWriteUserParametersSettings::UPCGNiagaraWriteUserParametersSettings()
{
	ComponentReferenceAttribute.Update(TEXT("ComponentReference"));
}

#if WITH_EDITOR
FText UPCGNiagaraWriteUserParametersSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Niagara | Write User Parameters");
}

FText UPCGNiagaraWriteUserParametersSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Writes user parameters on existing Niagara Components named by a component reference attribute: scalars, "
		"vectors, colors, textures (such as one baked upstream), meshes, materials and objects. With Write Arrays on, "
		"the Arrays pin fills array user parameters from point data or attribute sets, selected by tag. In the editor "
		"the values are stored as the component's parameter overrides, so they survive a system reset and a level save. "
		"Out passes In through unchanged.");
}

EPCGChangeType UPCGNiagaraWriteUserParametersSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGNiagaraWriteUserParametersSettings, bWriteArrays))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

TArray<FPCGPinProperties> UPCGNiagaraWriteUserParametersSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("InPinTooltip", "Attribute sets naming the target Niagara Components (Component Reference Attribute), one component per entry, plus the attributes the Parameters read."))
		.SetRequiredPin();
	if (bWriteArrays)
	{
		Pins.Emplace(ArraysPinLabel, EPCGDataType::Point | EPCGDataType::Param, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
			LOCTEXT("ArraysPinTooltip", "Point data or attribute sets the Array Sets read, selected by tag. Each point or entry is one array element."));
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGNiagaraWriteUserParametersSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("OutPinTooltip", "In, unchanged."));
	return Pins;
}

FPCGElementPtr UPCGNiagaraWriteUserParametersSettings::CreateElement() const
{
	return MakeShared<FPCGNiagaraWriteUserParametersElement>();
}

namespace PCGNiagaraWriteUserParametersImpl
{
	/** What a Niagara user parameter's type lets this node write into it. */
	enum class ENiagaraParamKind : uint8
	{
		Unsupported,
		Float,
		Int,
		Bool,
		Vec2,
		Vec3,
		Position,
		Vec4,
		Color,
		Quat,
		Matrix,
		Texture,
		RenderTarget,
		StaticMesh,
		Material,
		Object,
	};

	ENiagaraParamKind NiagaraParamKindOf(const FNiagaraTypeDefinition& Type)
	{
		if (Type == FNiagaraTypeDefinition::GetFloatDef()) return ENiagaraParamKind::Float;
		if (Type == FNiagaraTypeDefinition::GetIntDef()) return ENiagaraParamKind::Int;
		if (Type == FNiagaraTypeDefinition::GetBoolDef()) return ENiagaraParamKind::Bool;
		if (Type == FNiagaraTypeDefinition::GetVec2Def()) return ENiagaraParamKind::Vec2;
		if (Type == FNiagaraTypeDefinition::GetVec3Def()) return ENiagaraParamKind::Vec3;
		if (Type == FNiagaraTypeDefinition::GetPositionDef()) return ENiagaraParamKind::Position;
		if (Type == FNiagaraTypeDefinition::GetVec4Def()) return ENiagaraParamKind::Vec4;
		if (Type == FNiagaraTypeDefinition::GetColorDef()) return ENiagaraParamKind::Color;
		if (Type == FNiagaraTypeDefinition::GetQuatDef()) return ENiagaraParamKind::Quat;
		if (Type == FNiagaraTypeDefinition::GetMatrix4Def()) return ENiagaraParamKind::Matrix;
		if (Type == FNiagaraTypeDefinition::GetUTextureDef()) return ENiagaraParamKind::Texture;
		if (Type == FNiagaraTypeDefinition::GetUTextureRenderTargetDef()) return ENiagaraParamKind::RenderTarget;
		if (Type == FNiagaraTypeDefinition::GetUStaticMeshDef()) return ENiagaraParamKind::StaticMesh;
		if (Type == FNiagaraTypeDefinition::GetUMaterialDef()) return ENiagaraParamKind::Material;
		if (Type == FNiagaraTypeDefinition::GetUObjectDef()) return ENiagaraParamKind::Object;
		return ENiagaraParamKind::Unsupported;
	}

	bool IsNiagaraObjectKind(ENiagaraParamKind Kind)
	{
		return Kind == ENiagaraParamKind::Texture || Kind == ENiagaraParamKind::RenderTarget || Kind == ENiagaraParamKind::StaticMesh
			|| Kind == ENiagaraParamKind::Material || Kind == ENiagaraParamKind::Object;
	}

	/** The C++ type a mapping's values are read as, fixed by its (resolved) Type and independent of the component. */
	enum class ENiagaraSourceRead : uint8
	{
		Double,
		Int,
		Bool,
		Vector2,
		Vector,
		Vector4,
		Quat,
		Transform,
		Path,
	};

	ENiagaraSourceRead NiagaraSourceReadFor(EPCGNiagaraUserParameterType Type)
	{
		switch (Type)
		{
		case EPCGNiagaraUserParameterType::Float: return ENiagaraSourceRead::Double;
		case EPCGNiagaraUserParameterType::Int32: return ENiagaraSourceRead::Int;
		case EPCGNiagaraUserParameterType::Bool: return ENiagaraSourceRead::Bool;
		case EPCGNiagaraUserParameterType::Vector2: return ENiagaraSourceRead::Vector2;
		case EPCGNiagaraUserParameterType::Vector3:
		case EPCGNiagaraUserParameterType::Position: return ENiagaraSourceRead::Vector;
		case EPCGNiagaraUserParameterType::Vector4:
		case EPCGNiagaraUserParameterType::LinearColor: return ENiagaraSourceRead::Vector4;
		case EPCGNiagaraUserParameterType::Quat: return ENiagaraSourceRead::Quat;
		case EPCGNiagaraUserParameterType::Matrix: return ENiagaraSourceRead::Transform;
		default: return ENiagaraSourceRead::Path;
		}
	}

	/** Auto: the Type an attribute of this metadata type is written as. Returns false for types Auto cannot write. */
	bool NiagaraAutoTypeFromAttribute(int16 AttributeType, EPCGNiagaraUserParameterType& OutType, bool& bOutAnyObject)
	{
		bOutAnyObject = false;
		switch (static_cast<EPCGMetadataTypes>(AttributeType))
		{
		case EPCGMetadataTypes::Float:
		case EPCGMetadataTypes::Double: OutType = EPCGNiagaraUserParameterType::Float; return true;
		case EPCGMetadataTypes::Integer32:
		case EPCGMetadataTypes::Integer64: OutType = EPCGNiagaraUserParameterType::Int32; return true;
		case EPCGMetadataTypes::Boolean: OutType = EPCGNiagaraUserParameterType::Bool; return true;
		case EPCGMetadataTypes::Vector2: OutType = EPCGNiagaraUserParameterType::Vector2; return true;
		case EPCGMetadataTypes::Vector: OutType = EPCGNiagaraUserParameterType::Vector3; return true;
		case EPCGMetadataTypes::Vector4: OutType = EPCGNiagaraUserParameterType::Vector4; return true;
		case EPCGMetadataTypes::Quaternion:
		case EPCGMetadataTypes::Rotator: OutType = EPCGNiagaraUserParameterType::Quat; return true;
		case EPCGMetadataTypes::Transform: OutType = EPCGNiagaraUserParameterType::Matrix; return true;
		case EPCGMetadataTypes::SoftObjectPath: OutType = EPCGNiagaraUserParameterType::Object; bOutAnyObject = true; return true;
		default: return false;
		}
	}

	/** Whether a value of this resolved Type may be written into a parameter of this kind. */
	bool NiagaraTypeFitsParam(EPCGNiagaraUserParameterType Type, bool bAuto, bool bAnyObject, ENiagaraParamKind Kind)
	{
		if (bAnyObject)
		{
			return IsNiagaraObjectKind(Kind);
		}
		switch (Type)
		{
		case EPCGNiagaraUserParameterType::Float: return Kind == ENiagaraParamKind::Float;
		case EPCGNiagaraUserParameterType::Int32: return Kind == ENiagaraParamKind::Int;
		case EPCGNiagaraUserParameterType::Bool: return Kind == ENiagaraParamKind::Bool;
		case EPCGNiagaraUserParameterType::Vector2: return Kind == ENiagaraParamKind::Vec2;
		case EPCGNiagaraUserParameterType::Vector3:
		case EPCGNiagaraUserParameterType::Position: return Kind == ENiagaraParamKind::Vec3 || Kind == ENiagaraParamKind::Position;
		case EPCGNiagaraUserParameterType::Vector4: return Kind == ENiagaraParamKind::Vec4 || (bAuto && Kind == ENiagaraParamKind::Color);
		case EPCGNiagaraUserParameterType::LinearColor: return Kind == ENiagaraParamKind::Color;
		case EPCGNiagaraUserParameterType::Quat: return Kind == ENiagaraParamKind::Quat;
		case EPCGNiagaraUserParameterType::Matrix: return Kind == ENiagaraParamKind::Matrix;
		case EPCGNiagaraUserParameterType::Texture: return Kind == ENiagaraParamKind::Texture || Kind == ENiagaraParamKind::RenderTarget;
		case EPCGNiagaraUserParameterType::StaticMesh: return Kind == ENiagaraParamKind::StaticMesh;
		case EPCGNiagaraUserParameterType::Material: return Kind == ENiagaraParamKind::Material;
		case EPCGNiagaraUserParameterType::Object: return Kind == ENiagaraParamKind::Object;
		default: return false;
		}
	}

	FString NiagaraUserParameterTypeLabel(EPCGNiagaraUserParameterType Type, bool bAnyObject)
	{
		if (bAnyObject)
		{
			return TEXT("Object path (any object type)");
		}
		return StaticEnum<EPCGNiagaraUserParameterType>()->GetDisplayValueAsText(Type).ToString();
	}

	FName NiagaraFullUserName(FName Name)
	{
		const FString AsString = Name.ToString();
		return AsString.StartsWith(TEXT("User."), ESearchCase::IgnoreCase) ? FName(TEXT("User.") + AsString.RightChop(5)) : FName(TEXT("User.") + AsString);
	}

	/** The user parameter of this name on the component's system, or null. */
	const FNiagaraVariableWithOffset* FindNiagaraUserParameter(const UNiagaraComponent& Component, FName FullName)
	{
		const UNiagaraSystem* System = Component.GetAsset();
		if (!System)
		{
			return nullptr;
		}
		for (const FNiagaraVariableWithOffset& Variable : System->GetExposedParameters().ReadParameterVariables())
		{
			if (Variable.GetName() == FullName)
			{
				return &Variable;
			}
		}
		return nullptr;
	}

	FString NiagaraComponentLabel(const UNiagaraComponent& Component)
	{
		const AActor* Owner = Component.GetOwner();
		return Owner ? FString::Printf(TEXT("%s.%s"), *Owner->GetActorNameOrLabel(), *Component.GetName()) : Component.GetName();
	}

	FString NiagaraSelectorLabel(const FPCGAttributePropertyInputSelector& Selector)
	{
		return Selector.ToString();
	}

	void NiagaraError(FPCGContext* Context, const FString& Message)
	{
		PCGLog::LogErrorOnGraph(FText::FromString(Message), Context);
	}

	void NiagaraWarning(FPCGContext* Context, const FString& Message)
	{
		PCGLog::LogWarningOnGraph(FText::FromString(Message), Context);
	}

	/** Accessor and keys for a selector, or false (quietly) when the attribute/property is not on the data. */
	struct FNiagaraAttributeReader
	{
		TUniquePtr<const IPCGAttributeAccessor> Accessor;
		TUniquePtr<const IPCGAttributeAccessorKeys> Keys;

		bool Open(const UPCGData* Data, const FPCGAttributePropertyInputSelector& InSelector)
		{
			const FPCGAttributePropertyInputSelector Selector = InSelector.CopyAndFixLast(Data);
			Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, /*bQuiet=*/true);
			Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
			return Accessor.IsValid() && Keys.IsValid();
		}

		int32 Num() const { return Keys ? Keys->GetNum() : 0; }
		int16 Type() const { return Accessor ? Accessor->GetUnderlyingType() : static_cast<int16>(EPCGMetadataTypes::Unknown); }
		FString TypeName() const { return PCG::Private::GetTypeNameText(static_cast<uint16>(Type())).ToString(); }

		template <typename T>
		bool Read(TArray<T>& Out) const
		{
			return PCGAttributeAccessorHelpers::ExtractAllValues(Accessor.Get(), Keys.Get(), Out, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
		}
	};

	/** One mapping's values read from one In data, in the C++ type its Type needs. */
	struct FNiagaraScalarValues
	{
		EPCGNiagaraUserParameterType Type = EPCGNiagaraUserParameterType::Auto;
		bool bAuto = false;
		bool bAnyObject = false;
		bool bValid = false;
		int32 Num = 0;
		TArray<double> Doubles;
		TArray<int32> Ints;
		TArray<bool> Bools;
		TArray<FVector2D> Vector2s;
		TArray<FVector> Vectors;
		TArray<FVector4> Vector4s;
		TArray<FQuat> Quats;
		TArray<FTransform> Transforms;
		TArray<FSoftObjectPath> Paths;
	};

	/**
	 * Reads one mapping from one In data. Errors name the In index, mapping index and attribute. ComponentCount is
	 * the number of component entries on that data: the source must give one value or exactly that many.
	 */
	FNiagaraScalarValues ReadNiagaraScalarValues(FPCGContext* Context, const UPCGData* Data, int32 InputIndex, int32 MappingIndex,
		const FPCGNiagaraUserParameterMapping& Mapping, int32 ComponentCount)
	{
		FNiagaraScalarValues Values;
		const FString Source = NiagaraSelectorLabel(Mapping.Source);

		FNiagaraAttributeReader Reader;
		if (!Reader.Open(Data, Mapping.Source))
		{
			NiagaraError(Context, FString::Printf(TEXT("In[%d] Parameters[%d]: Source attribute '%s' was not found on the input."), InputIndex, MappingIndex, *Source));
			return Values;
		}

		Values.Type = Mapping.Type;
		if (Mapping.Type == EPCGNiagaraUserParameterType::Auto)
		{
			Values.bAuto = true;
			if (!NiagaraAutoTypeFromAttribute(Reader.Type(), Values.Type, Values.bAnyObject))
			{
				NiagaraError(Context, FString::Printf(TEXT("In[%d] Parameters[%d]: Type is Auto, but Source attribute '%s' has type %s, which Auto cannot write. Set Type explicitly."),
					InputIndex, MappingIndex, *Source, *Reader.TypeName()));
				return Values;
			}
		}

		bool bRead = false;
		switch (NiagaraSourceReadFor(Values.Type))
		{
		case ENiagaraSourceRead::Double: bRead = Reader.Read(Values.Doubles); Values.Num = Values.Doubles.Num(); break;
		case ENiagaraSourceRead::Int: bRead = Reader.Read(Values.Ints); Values.Num = Values.Ints.Num(); break;
		case ENiagaraSourceRead::Bool: bRead = Reader.Read(Values.Bools); Values.Num = Values.Bools.Num(); break;
		case ENiagaraSourceRead::Vector2: bRead = Reader.Read(Values.Vector2s); Values.Num = Values.Vector2s.Num(); break;
		case ENiagaraSourceRead::Vector: bRead = Reader.Read(Values.Vectors); Values.Num = Values.Vectors.Num(); break;
		case ENiagaraSourceRead::Vector4: bRead = Reader.Read(Values.Vector4s); Values.Num = Values.Vector4s.Num(); break;
		case ENiagaraSourceRead::Quat: bRead = Reader.Read(Values.Quats); Values.Num = Values.Quats.Num(); break;
		case ENiagaraSourceRead::Transform: bRead = Reader.Read(Values.Transforms); Values.Num = Values.Transforms.Num(); break;
		case ENiagaraSourceRead::Path: bRead = Reader.Read(Values.Paths); Values.Num = Values.Paths.Num(); break;
		}

		if (!bRead)
		{
			NiagaraError(Context, FString::Printf(TEXT("In[%d] Parameters[%d]: Source attribute '%s' has type %s, which cannot be read as %s."),
				InputIndex, MappingIndex, *Source, *Reader.TypeName(), *NiagaraUserParameterTypeLabel(Values.Type, Values.bAnyObject)));
			return Values;
		}
		if (Values.Num != 1 && Values.Num != ComponentCount)
		{
			NiagaraError(Context, FString::Printf(TEXT("In[%d] Parameters[%d]: Source attribute '%s' has %d values; expected 1 (used for every component) or %d (one per component entry)."),
				InputIndex, MappingIndex, *Source, Values.Num, ComponentCount));
			return Values;
		}
		Values.bValid = true;
		return Values;
	}

	UObject* LoadNiagaraObjectPath(const FSoftObjectPath& Path)
	{
		UObject* Object = Path.ResolveObject();
		return Object ? Object : Path.TryLoad();
	}

	/** Writes one value into a parameter already known to exist and fit. Returns false when nothing was written. */
	bool WriteNiagaraScalar(FPCGContext* Context, UNiagaraComponent& Component, FName FullName, ENiagaraParamKind Kind,
		const FNiagaraScalarValues& Values, int32 Index, int32 InputIndex, int32 EntryIndex, int32 MappingIndex)
	{
		const int32 I = Values.Num == 1 ? 0 : Index;
		switch (Kind)
		{
		case ENiagaraParamKind::Float: Component.SetVariableFloat(FullName, static_cast<float>(Values.Doubles[I])); return true;
		case ENiagaraParamKind::Int: Component.SetVariableInt(FullName, Values.Ints[I]); return true;
		case ENiagaraParamKind::Bool: Component.SetVariableBool(FullName, Values.Bools[I]); return true;
		case ENiagaraParamKind::Vec2: Component.SetVariableVec2(FullName, Values.Vector2s[I]); return true;
		case ENiagaraParamKind::Vec3: Component.SetVariableVec3(FullName, Values.Vectors[I]); return true;
		case ENiagaraParamKind::Position: Component.SetVariablePosition(FullName, Values.Vectors[I]); return true;
		case ENiagaraParamKind::Vec4: Component.SetVariableVec4(FullName, Values.Vector4s[I]); return true;
		case ENiagaraParamKind::Color:
		{
			const FVector4& V = Values.Vector4s[I];
			Component.SetVariableLinearColor(FullName, FLinearColor(V.X, V.Y, V.Z, V.W));
			return true;
		}
		case ENiagaraParamKind::Quat: Component.SetVariableQuat(FullName, Values.Quats[I]); return true;
		case ENiagaraParamKind::Matrix: Component.SetVariableMatrix(FullName, Values.Transforms[I].ToMatrixWithScale()); return true;
		default: break;
		}

		// Object parameters. An empty path clears the parameter.
		const FSoftObjectPath& Path = Values.Paths[I];
		UObject* Object = nullptr;
		if (!Path.IsNull())
		{
			Object = LoadNiagaraObjectPath(Path);
			if (!Object)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("In[%d] entry %d Parameters[%d]: '%s' could not be loaded; user parameter '%s' on component '%s' was not written."),
					InputIndex, EntryIndex, MappingIndex, *Path.ToString(), *FullName.ToString(), *NiagaraComponentLabel(Component)));
				return false;
			}
		}

		UClass* Required = nullptr;
		switch (Kind)
		{
		case ENiagaraParamKind::Texture: Required = UTexture::StaticClass(); break;
		case ENiagaraParamKind::RenderTarget: Required = UTextureRenderTarget::StaticClass(); break;
		case ENiagaraParamKind::StaticMesh: Required = UStaticMesh::StaticClass(); break;
		case ENiagaraParamKind::Material: Required = UMaterialInterface::StaticClass(); break;
		default: Required = UObject::StaticClass(); break;
		}
		if (Object && !Object->IsA(Required))
		{
			NiagaraWarning(Context, FString::Printf(TEXT("In[%d] entry %d Parameters[%d]: '%s' is a %s; user parameter '%s' on component '%s' needs a %s and was not written."),
				InputIndex, EntryIndex, MappingIndex, *Path.ToString(), *Object->GetClass()->GetName(), *FullName.ToString(),
				*NiagaraComponentLabel(Component), *Required->GetName()));
			return false;
		}

		switch (Kind)
		{
		case ENiagaraParamKind::Texture: Component.SetVariableTexture(FullName, Cast<UTexture>(Object)); break;
		case ENiagaraParamKind::RenderTarget: Component.SetVariableTextureRenderTarget(FullName, Cast<UTextureRenderTarget>(Object)); break;
		case ENiagaraParamKind::StaticMesh: Component.SetVariableStaticMesh(FullName, Cast<UStaticMesh>(Object)); break;
		case ENiagaraParamKind::Material: Component.SetVariableMaterial(FullName, Cast<UMaterialInterface>(Object)); break;
		default: Component.SetVariableObject(FullName, Object); break;
		}
		return true;
	}

	/** One component entry on the In pin. */
	struct FNiagaraTargetEntry
	{
		UNiagaraComponent* Component = nullptr;
		int32 InputIndex = 0;
		int32 EntryIndex = 0;
	};

	/** One array's values, accumulated over the matched data of its set. */
	struct FNiagaraArrayValues
	{
		bool bValid = true;
		TArray<double> Doubles;
		TArray<int32> Ints;
		TArray<bool> Bools;
		TArray<FVector2D> Vector2s;
		TArray<FVector> Vectors;
		TArray<FVector4> Vector4s;
		TArray<FQuat> Quats;
		TArray<FTransform> Transforms;

		int32 Num(EPCGNiagaraArrayType Type) const
		{
			switch (Type)
			{
			case EPCGNiagaraArrayType::Float: return Doubles.Num();
			case EPCGNiagaraArrayType::Int32:
			case EPCGNiagaraArrayType::UInt8: return Ints.Num();
			case EPCGNiagaraArrayType::Bool: return Bools.Num();
			case EPCGNiagaraArrayType::Vector2D: return Vector2s.Num();
			case EPCGNiagaraArrayType::Vector:
			case EPCGNiagaraArrayType::Position: return Vectors.Num();
			case EPCGNiagaraArrayType::Vector4:
			case EPCGNiagaraArrayType::Color: return Vector4s.Num();
			case EPCGNiagaraArrayType::Quat: return Quats.Num();
			case EPCGNiagaraArrayType::Matrix: return Transforms.Num();
			}
			return 0;
		}
	};

	template <typename T>
	bool AppendNiagaraArrayRead(const FNiagaraAttributeReader& Reader, TArray<T>& Out)
	{
		TArray<T> Read;
		if (!Reader.Read(Read))
		{
			return false;
		}
		Out.Append(MoveTemp(Read));
		return true;
	}

	bool AppendNiagaraArrayValues(const FNiagaraAttributeReader& Reader, EPCGNiagaraArrayType Type, FNiagaraArrayValues& Values)
	{
		switch (Type)
		{
		case EPCGNiagaraArrayType::Float: return AppendNiagaraArrayRead(Reader, Values.Doubles);
		case EPCGNiagaraArrayType::Int32:
		case EPCGNiagaraArrayType::UInt8: return AppendNiagaraArrayRead(Reader, Values.Ints);
		case EPCGNiagaraArrayType::Bool: return AppendNiagaraArrayRead(Reader, Values.Bools);
		case EPCGNiagaraArrayType::Vector2D: return AppendNiagaraArrayRead(Reader, Values.Vector2s);
		case EPCGNiagaraArrayType::Vector:
		case EPCGNiagaraArrayType::Position: return AppendNiagaraArrayRead(Reader, Values.Vectors);
		case EPCGNiagaraArrayType::Vector4:
		case EPCGNiagaraArrayType::Color: return AppendNiagaraArrayRead(Reader, Values.Vector4s);
		case EPCGNiagaraArrayType::Quat: return AppendNiagaraArrayRead(Reader, Values.Quats);
		case EPCGNiagaraArrayType::Matrix: return AppendNiagaraArrayRead(Reader, Values.Transforms);
		}
		return false;
	}

	UClass* NiagaraArrayInterfaceClass(EPCGNiagaraArrayType Type)
	{
		switch (Type)
		{
		case EPCGNiagaraArrayType::Float: return UNiagaraDataInterfaceArrayFloat::StaticClass();
		case EPCGNiagaraArrayType::Int32: return UNiagaraDataInterfaceArrayInt32::StaticClass();
		case EPCGNiagaraArrayType::UInt8: return UNiagaraDataInterfaceArrayUInt8::StaticClass();
		case EPCGNiagaraArrayType::Bool: return UNiagaraDataInterfaceArrayBool::StaticClass();
		case EPCGNiagaraArrayType::Vector2D: return UNiagaraDataInterfaceArrayFloat2::StaticClass();
		case EPCGNiagaraArrayType::Vector: return UNiagaraDataInterfaceArrayFloat3::StaticClass();
		case EPCGNiagaraArrayType::Position: return UNiagaraDataInterfaceArrayPosition::StaticClass();
		case EPCGNiagaraArrayType::Vector4: return UNiagaraDataInterfaceArrayFloat4::StaticClass();
		case EPCGNiagaraArrayType::Color: return UNiagaraDataInterfaceArrayColor::StaticClass();
		case EPCGNiagaraArrayType::Quat: return UNiagaraDataInterfaceArrayQuat::StaticClass();
		case EPCGNiagaraArrayType::Matrix: return UNiagaraDataInterfaceArrayMatrix::StaticClass();
		}
		return nullptr;
	}

	void WriteNiagaraArray(UNiagaraComponent* Component, FName FullName, EPCGNiagaraArrayType Type, const FNiagaraArrayValues& Values)
	{
		using FLib = UNiagaraDataInterfaceArrayFunctionLibrary;
		switch (Type)
		{
		case EPCGNiagaraArrayType::Float:
		{
			TArray<float> Floats;
			Floats.Reserve(Values.Doubles.Num());
			for (const double Value : Values.Doubles)
			{
				Floats.Add(static_cast<float>(Value));
			}
			FLib::SetNiagaraArrayFloat(Component, FullName, Floats);
			break;
		}
		case EPCGNiagaraArrayType::Int32: FLib::SetNiagaraArrayInt32(Component, FullName, Values.Ints); break;
		case EPCGNiagaraArrayType::UInt8: FLib::SetNiagaraArrayUInt8(Component, FullName, Values.Ints); break;
		case EPCGNiagaraArrayType::Bool: FLib::SetNiagaraArrayBool(Component, FullName, Values.Bools); break;
		case EPCGNiagaraArrayType::Vector2D: FLib::SetNiagaraArrayVector2D(Component, FullName, Values.Vector2s); break;
		case EPCGNiagaraArrayType::Vector: FLib::SetNiagaraArrayVector(Component, FullName, Values.Vectors); break;
		case EPCGNiagaraArrayType::Position: FLib::SetNiagaraArrayPosition(Component, FullName, Values.Vectors); break;
		case EPCGNiagaraArrayType::Vector4: FLib::SetNiagaraArrayVector4(Component, FullName, Values.Vector4s); break;
		case EPCGNiagaraArrayType::Color:
		{
			TArray<FLinearColor> Colors;
			Colors.Reserve(Values.Vector4s.Num());
			for (const FVector4& V : Values.Vector4s)
			{
				Colors.Emplace(V.X, V.Y, V.Z, V.W);
			}
			FLib::SetNiagaraArrayColor(Component, FullName, Colors);
			break;
		}
		case EPCGNiagaraArrayType::Quat: FLib::SetNiagaraArrayQuat(Component, FullName, Values.Quats); break;
		case EPCGNiagaraArrayType::Matrix:
		{
			TArray<FMatrix> Matrices;
			Matrices.Reserve(Values.Transforms.Num());
			for (const FTransform& Transform : Values.Transforms)
			{
				Matrices.Add(Transform.ToMatrixWithScale());
			}
			FLib::SetNiagaraArrayMatrix(Component, FullName, Matrices);
			break;
		}
		}
	}

	int32 NiagaraElementCount(const UPCGData* Data)
	{
		if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Data))
		{
			return Points->GetNumPoints();
		}
		if (const UPCGParamData* Param = Cast<UPCGParamData>(Data))
		{
			return Param->ConstMetadata() ? static_cast<int32>(Param->ConstMetadata()->GetItemCountForChild()) : 0;
		}
		return 0;
	}

	/** An array ready to write: name, type, values. */
	struct FNiagaraPreparedArray
	{
		FName FullName;
		EPCGNiagaraArrayType Type = EPCGNiagaraArrayType::Float;
		int32 SetIndex = 0;
		int32 ArrayIndex = 0;
		FNiagaraArrayValues Values;
	};

	struct FNiagaraPreparedCount
	{
		FName FullName;
		int32 SetIndex = 0;
		int32 Count = 0;
	};

	/** Reads every array set from the Arrays pin. Errors and warnings name the set, array, data index and tag. */
	void PrepareNiagaraArrays(FPCGContext* Context, const UPCGNiagaraWriteUserParametersSettings& Settings,
		TArray<FNiagaraPreparedArray>& OutArrays, TArray<FNiagaraPreparedCount>& OutCounts)
	{
		const TArray<FPCGTaggedData> ArrayInputs = Context->InputData.GetInputsByPin(UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel);

		for (int32 SetIndex = 0; SetIndex < Settings.ArraySets.Num(); ++SetIndex)
		{
			const FPCGNiagaraArraySet& Set = Settings.ArraySets[SetIndex];
			const FString TagLabel = Set.SourceTag.IsNone() ? FString(TEXT("(any)")) : Set.SourceTag.ToString();

			// Matched data, as indices into the Arrays pin, in pin order.
			TArray<int32> Matched;
			for (int32 DataIndex = 0; DataIndex < ArrayInputs.Num(); ++DataIndex)
			{
				if (ArrayInputs[DataIndex].Data && (Set.SourceTag.IsNone() || ArrayInputs[DataIndex].Tags.Contains(Set.SourceTag.ToString())))
				{
					Matched.Add(DataIndex);
				}
			}
			if (Matched.IsEmpty())
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d]: Source Tag '%s' matched no data on the Arrays pin; its arrays were not written."), SetIndex, *TagLabel));
				continue;
			}
			if (Set.Match == EPCGNiagaraArraySetMatch::First && Matched.Num() > 1)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d]: Source Tag '%s' matched %d data and Match is First; Arrays data [%d] is used and %d are ignored."),
					SetIndex, *TagLabel, Matched.Num(), Matched[0], Matched.Num() - 1));
				Matched.SetNum(1);
			}

			int32 Count = 0;
			for (const int32 DataIndex : Matched)
			{
				Count += NiagaraElementCount(ArrayInputs[DataIndex].Data);
			}

			for (int32 ArrayIndex = 0; ArrayIndex < Set.Arrays.Num(); ++ArrayIndex)
			{
				const FPCGNiagaraArrayParameterMapping& Mapping = Set.Arrays[ArrayIndex];
				if (Mapping.UserParameterName.IsNone())
				{
					NiagaraError(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: User Parameter Name is None."), SetIndex, ArrayIndex));
					continue;
				}

				FNiagaraPreparedArray& Prepared = OutArrays.AddDefaulted_GetRef();
				Prepared.FullName = NiagaraFullUserName(Mapping.UserParameterName);
				Prepared.Type = Mapping.ArrayType;
				Prepared.SetIndex = SetIndex;
				Prepared.ArrayIndex = ArrayIndex;

				const FString Source = NiagaraSelectorLabel(Mapping.Source);
				const FString TypeLabel = StaticEnum<EPCGNiagaraArrayType>()->GetDisplayValueAsText(Mapping.ArrayType).ToString();
				for (const int32 DataIndex : Matched)
				{
					FNiagaraAttributeReader Reader;
					if (!Reader.Open(ArrayInputs[DataIndex].Data, Mapping.Source))
					{
						NiagaraError(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: Source attribute '%s' was not found on Arrays data [%d] (tag '%s'); user parameter '%s' was not written."),
							SetIndex, ArrayIndex, *Source, DataIndex, *TagLabel, *Prepared.FullName.ToString()));
						Prepared.Values.bValid = false;
						break;
					}
					if (!AppendNiagaraArrayValues(Reader, Mapping.ArrayType, Prepared.Values))
					{
						NiagaraError(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: Source attribute '%s' on Arrays data [%d] has type %s, which cannot be read for a %s array; user parameter '%s' was not written."),
							SetIndex, ArrayIndex, *Source, DataIndex, *Reader.TypeName(), *TypeLabel, *Prepared.FullName.ToString()));
						Prepared.Values.bValid = false;
						break;
					}
				}

				const int32 Num = Prepared.Values.Num(Mapping.ArrayType);
				if (Prepared.Values.bValid && Num != Count)
				{
					NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: '%s' gave %d elements, but the matched data hold %d points or entries (the Count)."),
						SetIndex, ArrayIndex, *Source, Num, Count));
				}
			}

			if (Set.bWriteCount)
			{
				if (Set.CountParameterName.IsNone())
				{
					NiagaraError(Context, FString::Printf(TEXT("ArraySets[%d]: Write Count is on, but Count Parameter Name is None."), SetIndex));
				}
				else
				{
					OutCounts.Add({NiagaraFullUserName(Set.CountParameterName), SetIndex, Count});
				}
			}
		}
	}
}

bool FPCGNiagaraWriteUserParametersElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGNiagaraWriteUserParametersElement::Execute);
	check(Context);
	using namespace PCGNiagaraWriteUserParametersImpl;

	const UPCGNiagaraWriteUserParametersSettings* Settings = Context->GetInputSettings<UPCGNiagaraWriteUserParametersSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	// Pass In through unchanged.
	for (const FPCGTaggedData& Input : Inputs)
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	// Settings checks that do not depend on data.
	TArray<bool> MappingUsable;
	MappingUsable.Init(true, Settings->Parameters.Num());
	for (int32 MappingIndex = 0; MappingIndex < Settings->Parameters.Num(); ++MappingIndex)
	{
		if (Settings->Parameters[MappingIndex].UserParameterName.IsNone())
		{
			NiagaraError(Context, FString::Printf(TEXT("Parameters[%d]: User Parameter Name is None."), MappingIndex));
			MappingUsable[MappingIndex] = false;
		}
	}

	TArray<FNiagaraPreparedArray> Arrays;
	TArray<FNiagaraPreparedCount> Counts;
	if (Settings->bWriteArrays)
	{
		PrepareNiagaraArrays(Context, *Settings, Arrays, Counts);
	}

#if WITH_EDITOR
	const bool bUseTransactions = Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions();
	FScopedTransaction Transaction(LOCTEXT("WriteTransaction", "Niagara | Write User Parameters"), bUseTransactions);
#endif

	const FString ComponentSelector = NiagaraSelectorLabel(Settings->ComponentReferenceAttribute);
	TArray<UNiagaraComponent*> AllComponents;

	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const UPCGData* Data = Inputs[InputIndex].Data;
		if (!Data)
		{
			continue;
		}

		FNiagaraAttributeReader ComponentReader;
		if (!ComponentReader.Open(Data, Settings->ComponentReferenceAttribute))
		{
			NiagaraError(Context, FString::Printf(TEXT("In[%d]: Component Reference Attribute '%s' was not found on the input."), InputIndex, *ComponentSelector));
			continue;
		}
		TArray<FSoftObjectPath> Paths;
		if (!ComponentReader.Read(Paths))
		{
			NiagaraError(Context, FString::Printf(TEXT("In[%d]: Component Reference Attribute '%s' has type %s; expected a soft object path."),
				InputIndex, *ComponentSelector, *ComponentReader.TypeName()));
			continue;
		}

		TArray<FNiagaraTargetEntry> Entries;
		for (int32 EntryIndex = 0; EntryIndex < Paths.Num(); ++EntryIndex)
		{
			const FSoftObjectPath& Path = Paths[EntryIndex];
			if (Path.IsNull())
			{
				NiagaraError(Context, FString::Printf(TEXT("In[%d] entry %d: Component Reference Attribute '%s' is empty."), InputIndex, EntryIndex, *ComponentSelector));
				continue;
			}
			UObject* Object = LoadNiagaraObjectPath(Path);
			if (!Object)
			{
				NiagaraError(Context, FString::Printf(TEXT("In[%d] entry %d: Component Reference Attribute '%s' holds '%s', which does not resolve to a loaded object."),
					InputIndex, EntryIndex, *ComponentSelector, *Path.ToString()));
				continue;
			}
			UNiagaraComponent* Component = Cast<UNiagaraComponent>(Object);
			if (!Component)
			{
				NiagaraError(Context, FString::Printf(TEXT("In[%d] entry %d: Component Reference Attribute '%s' holds '%s', which is a %s; expected a Niagara Component."),
					InputIndex, EntryIndex, *ComponentSelector, *Path.ToString(), *Object->GetClass()->GetName()));
				continue;
			}
			if (!Component->GetAsset())
			{
				NiagaraWarning(Context, FString::Printf(TEXT("In[%d] entry %d: Niagara Component '%s' has no Niagara System; nothing was written to it."),
					InputIndex, EntryIndex, *NiagaraComponentLabel(*Component)));
				continue;
			}
			Entries.Add({Component, InputIndex, EntryIndex});
			AllComponents.AddUnique(Component);
		}

		if (Entries.IsEmpty())
		{
			continue;
		}

		// Read every mapping once per input; a source gives one value per component entry or one for all.
		TArray<FNiagaraScalarValues> Values;
		Values.SetNum(Settings->Parameters.Num());
		for (int32 MappingIndex = 0; MappingIndex < Settings->Parameters.Num(); ++MappingIndex)
		{
			if (MappingUsable[MappingIndex])
			{
				Values[MappingIndex] = ReadNiagaraScalarValues(Context, Data, InputIndex, MappingIndex, Settings->Parameters[MappingIndex], Paths.Num());
			}
		}

		for (const FNiagaraTargetEntry& Entry : Entries)
		{
			UNiagaraComponent& Component = *Entry.Component;
			Component.Modify();

			for (int32 MappingIndex = 0; MappingIndex < Settings->Parameters.Num(); ++MappingIndex)
			{
				const FNiagaraScalarValues& MappingValues = Values[MappingIndex];
				if (!MappingValues.bValid)
				{
					continue;
				}

				const FName FullName = NiagaraFullUserName(Settings->Parameters[MappingIndex].UserParameterName);
				const FString WriteType = NiagaraUserParameterTypeLabel(MappingValues.Type, MappingValues.bAnyObject);
				const FNiagaraVariableWithOffset* Parameter = FindNiagaraUserParameter(Component, FullName);
				if (!Parameter)
				{
					NiagaraWarning(Context, FString::Printf(TEXT("In[%d] entry %d Parameters[%d]: user parameter '%s' does not exist on Niagara System '%s' of component '%s' (value type %s); not written."),
						Entry.InputIndex, Entry.EntryIndex, MappingIndex, *FullName.ToString(), *GetNameSafe(Component.GetAsset()),
						*NiagaraComponentLabel(Component), *WriteType));
					continue;
				}

				const ENiagaraParamKind Kind = NiagaraParamKindOf(Parameter->GetType());
				if (!NiagaraTypeFitsParam(MappingValues.Type, MappingValues.bAuto, MappingValues.bAnyObject, Kind))
				{
					NiagaraWarning(Context, FString::Printf(TEXT("In[%d] entry %d Parameters[%d]: user parameter '%s' on component '%s' has type %s, but the value is %s; not written."),
						Entry.InputIndex, Entry.EntryIndex, MappingIndex, *FullName.ToString(), *NiagaraComponentLabel(Component),
						*Parameter->GetType().GetName(), *WriteType));
					continue;
				}

				WriteNiagaraScalar(Context, Component, FullName, Kind, MappingValues, Entry.EntryIndex, Entry.InputIndex, Entry.EntryIndex, MappingIndex);
			}
		}
	}

	// Arrays and counts go to every component In names.
	for (UNiagaraComponent* Component : AllComponents)
	{
		for (const FNiagaraPreparedArray& Array : Arrays)
		{
			if (!Array.Values.bValid)
			{
				continue;
			}

			const FNiagaraTypeDefinition Expected(NiagaraArrayInterfaceClass(Array.Type));
			const FNiagaraVariableWithOffset* Parameter = FindNiagaraUserParameter(*Component, Array.FullName);
			if (!Parameter)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: user parameter '%s' does not exist on Niagara System '%s' of component '%s' (expected type %s); not written."),
					Array.SetIndex, Array.ArrayIndex, *Array.FullName.ToString(), *GetNameSafe(Component->GetAsset()), *NiagaraComponentLabel(*Component), *Expected.GetName()));
				continue;
			}
			if (Parameter->GetType() != Expected)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d] Arrays[%d]: user parameter '%s' on component '%s' has type %s, but Array Type needs %s; not written."),
					Array.SetIndex, Array.ArrayIndex, *Array.FullName.ToString(), *NiagaraComponentLabel(*Component), *Parameter->GetType().GetName(), *Expected.GetName()));
				continue;
			}

			Component->Modify();
			WriteNiagaraArray(Component, Array.FullName, Array.Type, Array.Values);
		}

		for (const FNiagaraPreparedCount& Count : Counts)
		{
			const FNiagaraVariableWithOffset* Parameter = FindNiagaraUserParameter(*Component, Count.FullName);
			if (!Parameter)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d]: Count user parameter '%s' does not exist on Niagara System '%s' of component '%s' (expected type %s); not written."),
					Count.SetIndex, *Count.FullName.ToString(), *GetNameSafe(Component->GetAsset()), *NiagaraComponentLabel(*Component), *FNiagaraTypeDefinition::GetIntDef().GetName()));
				continue;
			}
			if (NiagaraParamKindOf(Parameter->GetType()) != ENiagaraParamKind::Int)
			{
				NiagaraWarning(Context, FString::Printf(TEXT("ArraySets[%d]: Count user parameter '%s' on component '%s' has type %s, but the count is %s; not written."),
					Count.SetIndex, *Count.FullName.ToString(), *NiagaraComponentLabel(*Component), *Parameter->GetType().GetName(), *FNiagaraTypeDefinition::GetIntDef().GetName()));
				continue;
			}
			Component->Modify();
			Component->SetVariableInt(Count.FullName, Count.Count);
		}
	}

	UE_LOG(LogPCGUtilsNiagara, Verbose, TEXT("Niagara | Write User Parameters: wrote to %d component(s)."), AllComponents.Num());
	return true;
}

#undef LOCTEXT_NAMESPACE
