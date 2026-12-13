// Copyright Max Harris

#include "Elements/PCGUtilsModifierElement.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "GameFramework/Actor.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsModifierElement"

namespace PCGUtilsModifierElement
{
	/** A frame at the mesh's bounds centre, with the mesh's own axes. */
	FTransform BoundsCentreFrame(const UPCGDynamicMeshData* MeshData)
	{
		const UDynamicMesh* MeshObject = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
		return Mesh && Mesh->VertexCount() > 0 ? FTransform(FVector(Mesh->GetBounds().Center())) : FTransform::Identity;
	}

	/** Modifier space to the mesh's coordinates, for a mesh input. The same frames DynMesh | Mirror and Array use. */
	FTransform ResolveMeshFrame(const FPCGUtilsDynMeshProcessInvocation& Invocation, EPCGUtilsDynMeshTransformSpace Space)
	{
		switch (Space)
		{
		case EPCGUtilsDynMeshTransformSpace::World:
			return PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, true).Inverse();

		case EPCGUtilsDynMeshTransformSpace::BuilderLocal:
			if (Invocation.bHasBuilderFrame)
			{
				return Invocation.BuilderFrame;
			}
			[[fallthrough]];

		case EPCGUtilsDynMeshTransformSpace::DynMeshLocal:
			return BoundsCentreFrame(Invocation.MeshData);

		case EPCGUtilsDynMeshTransformSpace::ActorLocal:
		default:
			return FTransform::Identity;
		}
	}

	/** Modifier space to world, for point and spline inputs. */
	FTransform ResolveWorldFrame(FPCGContext* Context, EPCGUtilsDynMeshTransformSpace Space)
	{
		if (Space == EPCGUtilsDynMeshTransformSpace::World || !Context)
		{
			return FTransform::Identity;
		}
		const AActor* Target = Context->GetTargetActor(nullptr);
		return Target ? Target->GetActorTransform() : FTransform::Identity;
	}

	void LogWarnings(FPCGContext* Context, const TArray<FPCGUtilsModifierWarning>& Warnings)
	{
		for (const FPCGUtilsModifierWarning& Warning : Warnings)
		{
			PCGLog::LogWarningOnGraph(Warning.Message, Context);
		}
	}

	/** A stack over the node's modifiers, for the shared point and path runners. The stack only reads them. */
	FPCGUtilsModifierStack MakeStack(const UPCGUtilsModifierElementSettings& Settings)
	{
		TArray<const UPCGUtilsComponentModifier*> Modifiers;
		Settings.GetModifiers(Modifiers);
		FPCGUtilsModifierStack Stack;
		for (const UPCGUtilsComponentModifier* Modifier : Modifiers)
		{
			if (Modifier)
			{
				Stack.Modifiers.Add(const_cast<UPCGUtilsComponentModifier*>(Modifier));
			}
		}
		return Stack;
	}
}

bool UPCGUtilsModifierElementSettings::GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

TArray<FPCGPinProperties> UPCGUtilsModifierElementSettings::InputPinProperties() const
{
	// The main input also takes what a modifier stack on a component modifies: points and splines.
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	if (!Pins.IsEmpty())
	{
		Pins[0].AllowedTypes |= FPCGDataTypeIdentifier(EPCGDataType::Point);
		Pins[0].AllowedTypes |= FPCGDataTypeIdentifier(EPCGDataType::Spline);
#if WITH_EDITOR
		Pins[0].Tooltip = LOCTEXT("InTooltip",
			"DynMesh, DynMesh Selection or Builder (the Selector pin narrows these), point data, or spline data. Each is modified "
			"and comes out as the same kind of data.");
#endif
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGUtilsModifierElementSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	if (!Pins.IsEmpty())
	{
		Pins[0].AllowedTypes |= FPCGDataTypeIdentifier(EPCGDataType::Point);
		Pins[0].AllowedTypes |= FPCGDataTypeIdentifier(EPCGDataType::Spline);
	}
	return Pins;
}

void UPCGUtilsModifierElementSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	Super::AddProcessOperationToCrc(Ar);
	TArray<const UPCGUtilsComponentModifier*> Modifiers;
	GetModifiers(Modifiers);
	for (const UPCGUtilsComponentModifier* Modifier : Modifiers)
	{
		if (!Modifier)
		{
			continue;
		}
		FString ClassName = Modifier->GetClass()->GetPathName();
		Ar << ClassName;
		const_cast<UPCGUtilsComponentModifier*>(Modifier)->Serialize(Ar);
	}
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGUtilsModifierElementSettings::CreateProcessOperation(FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsModifierMeshOperation> Operation = MakeShared<FPCGUtilsModifierMeshOperation>();
	Operation->Space = Space;
	Operation->Reference = ResolveReference(InContext);
	TArray<const UPCGUtilsComponentModifier*> Modifiers;
	GetModifiers(Modifiers);
	for (const UPCGUtilsComponentModifier* Modifier : Modifiers)
	{
		if (Modifier && Modifier->bEnabled)
		{
			Operation->Modifiers.Emplace(DuplicateObject<UPCGUtilsComponentModifier>(Modifier, GetTransientPackage()));
		}
	}
	return Operation;
}

FPCGElementPtr UPCGUtilsModifierElementSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsModifierElement>();
}

bool FPCGUtilsModifierElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsModifierElementSettings* Settings = Context->GetInputSettings<UPCGUtilsModifierElementSettings>();
	check(Settings);

	// Points and splines first. They are taken out of the input, so the DynMesh process base only sees mesh data, and a
	// second call of this function (the base can take several) finds none left.
	const FName InputPin = Settings->GetModifierInputPinLabel();
	const bool bHasOtherData = Context->InputData.TaggedData.ContainsByPredicate([InputPin](const FPCGTaggedData& Input)
	{
		return Input.Pin == InputPin && (Cast<UPCGBasePointData>(Input.Data) || Cast<UPCGSplineData>(Input.Data));
	});
	if (bHasOtherData)
	{
		const FPCGUtilsModifierStack Stack = PCGUtilsModifierElement::MakeStack(*Settings);
		TArray<FPCGUtilsModifierWarning> Warnings;
		FPCGUtilsModifierContext ModifierContext;
		ModifierContext.PCGContext = Context;
		ModifierContext.ModifierToWorld = PCGUtilsModifierElement::ResolveWorldFrame(Context, Settings->Space);
		const FPCGUtilsModifierElementReference Reference = Settings->ResolveReference(Context);
		if (Reference.FrameInWorld.IsSet())
		{
			ModifierContext.ReferenceFrame = Reference.FrameInWorld;
		}
		else if (Reference.FrameInActorSpace.IsSet())
		{
			// Points and splines are in world space; the reference is in the target actor's.
			const AActor* Target = Context->GetTargetActor(nullptr);
			ModifierContext.ReferenceFrame = Reference.FrameInActorSpace.GetValue() * (Target ? Target->GetActorTransform() : FTransform::Identity);
		}
		ModifierContext.Warnings = &Warnings;

		TArray<FPCGTaggedData> Remaining;
		for (const FPCGTaggedData& Input : Context->InputData.TaggedData)
		{
			const UPCGBasePointData* Points = Input.Pin == InputPin ? Cast<UPCGBasePointData>(Input.Data) : nullptr;
			const UPCGSplineData* Spline = Input.Pin == InputPin ? Cast<UPCGSplineData>(Input.Data) : nullptr;
			if (Points)
			{
				for (UPCGBasePointData* Result : Stack.ApplyToPoints(ModifierContext, const_cast<UPCGBasePointData*>(Points)))
				{
					FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
					Output.Data = Result;
					Output.Pin = Settings->GetModifierOutputPinLabel();
				}
			}
			else if (Spline)
			{
				for (UPCGSplineData* Result : Stack.ApplyToPath(ModifierContext, const_cast<UPCGSplineData*>(Spline)))
				{
					FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
					Output.Data = Result;
					Output.Pin = Settings->GetModifierOutputPinLabel();
				}
			}
			else
			{
				Remaining.Add(Input);
			}
		}
		Context->InputData.TaggedData = MoveTemp(Remaining);
		PCGUtilsModifierElement::LogWarnings(Context, Warnings);

		// Nothing left for the mesh path: done, without the base reporting a missing mesh input.
		const bool bHasMeshData = Context->InputData.TaggedData.ContainsByPredicate([InputPin](const FPCGTaggedData& Input)
		{
			return Input.Pin == InputPin;
		});
		if (!bHasMeshData)
		{
			return true;
		}
	}
	return FPCGUtilsDynMeshProcessBaseElement::ExecuteInternal(Context);
}

bool FPCGUtilsModifierMeshOperation::Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	// Measured before the region is extracted, so DynMesh Local is the whole mesh's centre.
	const FTransform Frame = PCGUtilsModifierElement::ResolveMeshFrame(Invocation, Space);

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(Invocation, EPCGUtilsMeshTargetPreparation::Region);
	if (!Handle.IsValid())
	{
		return false;
	}

	TArray<FPCGUtilsModifierWarning> Warnings;
	if (!Handle.IsEmptySelectionNoOp())
	{
		FPCGUtilsModifierContext ModifierContext;
		ModifierContext.PCGContext = Invocation.Context;
		ModifierContext.ModifierToWorld = Frame;
		ModifierContext.Warnings = &Warnings;
		if (Reference.bIsBuilder && Invocation.ReferenceMeshData)
		{
			// A Builder input: the reference Builder realised for the same seed. Its own frame, or its bounds centre
			// when it reports none.
			ModifierContext.ReferenceFrame = Invocation.bHasReferenceBuilderFrame
				? Invocation.ReferenceBuilderFrame
				: PCGUtilsModifierElement::BoundsCentreFrame(Invocation.ReferenceMeshData);
		}
		else if (Reference.FrameInActorSpace.IsSet())
		{
			ModifierContext.ReferenceFrame = Reference.FrameInActorSpace;
		}
		else if (Reference.FrameInWorld.IsSet())
		{
			// World to the mesh's coordinates through the target actor, as the point selectors convert.
			const FTransform Actor = Invocation.Context
				? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, /*bConvertToLocalSpace=*/true)
				: FTransform::Identity;
			ModifierContext.ReferenceFrame = Reference.FrameInWorld.GetValue().GetRelativeTransform(Actor);
		}

		Handle.GetTargetMesh()->EditMesh([&](UE::Geometry::FDynamicMesh3& Mesh)
		{
			for (int32 Index = 0; Index < Modifiers.Num(); ++Index)
			{
				const UPCGUtilsComponentModifier* Modifier = Modifiers[Index].Get();
				if (!Modifier)
				{
					continue;
				}
				if (!Modifier->SupportsTarget(EPCGUtilsModifierTarget::Mesh))
				{
					ModifierContext.Warn(Modifier, FText::Format(
						LOCTEXT("UnsupportedMeshTarget", "Modifier {0} ({1}) does not modify mesh data; it was skipped."),
						FText::AsNumber(Index), Modifier->GetModifierDisplayName()));
					continue;
				}
				Modifier->ModifyMesh(ModifierContext, Mesh);
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
	}

	if (!FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle))
	{
		return false;
	}
	PCGUtilsModifierElement::LogWarnings(Invocation.Context, Warnings);
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	return true;
}

UPCGUtilsArrayModifierElementSettings::UPCGUtilsArrayModifierElementSettings()
{
	Array = CreateDefaultSubobject<UPCGUtilsArrayModifier>(TEXT("Array"));
}

UPCGUtilsMirrorModifierElementSettings::UPCGUtilsMirrorModifierElementSettings()
{
	Mirror = CreateDefaultSubobject<UPCGUtilsMirrorModifier>(TEXT("Mirror"));
}

TArray<FPCGPinProperties> UPCGUtilsMirrorModifierElementSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	Pins.Emplace(PCGUtilsModifierElementConstants::MirrorObjectPin, FPCGDataTypeIdentifier(EPCGDataType::Point),
		/*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false,
		LOCTEXT("MirrorObjectTooltip",
			"Optional: one point, one DynMesh or one Builder. When connected it is always used: Mirror Plane is relative to "
			"this object's frame instead of Space, as Blender's Mirror Object. A point gives its transform, a DynMesh its "
			"bounds centre, a Builder its own origin and axes (for a Builder input, as realised for the same seed). One "
			"object serves every input."));
	Pins.Last().AllowedTypes |= GetProcessDataTypes();
	return Pins;
}

const UPCGUtilsDynMeshBuilderFactoryData* UPCGUtilsMirrorModifierElementSettings::GetDeferredReferenceBuilder(FPCGContext* InContext) const
{
	if (!InContext)
	{
		return nullptr;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGUtilsModifierElementConstants::MirrorObjectPin);
	return References.Num() == 1 ? Cast<UPCGUtilsDynMeshBuilderFactoryData>(References[0].Data) : nullptr;
}

FPCGUtilsModifierElementReference UPCGUtilsMirrorModifierElementSettings::ResolveReference(FPCGContext* InContext) const
{
	FPCGUtilsModifierElementReference Result;
	if (!InContext)
	{
		return Result;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGUtilsModifierElementConstants::MirrorObjectPin);
	if (References.IsEmpty())
	{
		return Result;
	}
	if (References.Num() != 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MirrorObjectCount",
			"Modifier | Mirror: the Mirror Object pin has {0} data; it takes exactly 1. The pin was ignored."),
			FText::AsNumber(References.Num())), InContext);
		return Result;
	}
	const UPCGData* Reference = References[0].Data;
	if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Reference))
	{
		if (Points->GetNumPoints() != 1)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MirrorObjectPointCount",
				"Modifier | Mirror: the Mirror Object pin's point data has {0} points; it takes exactly 1. The pin was ignored."),
				FText::AsNumber(Points->GetNumPoints())), InContext);
			return Result;
		}
		Result.FrameInWorld = Points->GetConstTransformValueRange()[0];
		return Result;
	}
	if (const UPCGDynamicMeshData* Mesh = Cast<UPCGDynamicMeshData>(Reference))
	{
		Result.FrameInActorSpace = PCGUtilsModifierElement::BoundsCentreFrame(Mesh);
		return Result;
	}
	if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Reference))
	{
		Result.bIsBuilder = true;
		// A Builder input realises the reference for its own seed. Anything else has no seed, so the reference is
		// realised once here, as authored in the actor's local space, which is the space DynMesh data is in.
		const bool bAnyOtherInput = InContext->InputData.GetInputsByPin(GetMainInputPinLabel()).ContainsByPredicate(
			[](const FPCGTaggedData& Input) { return Input.Data && !Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>(); });
		if (bAnyOtherInput)
		{
			FPCGUtilsDynMeshBuildResult Authored;
			if (PCGUtilsDynMeshBuilderRealization::BuildAuthored(InContext, *Builder, EPCGUtilsDynMeshBuilderSpace::ActorLocal,
				LOCTEXT("MirrorObjectNodeName", "Modifier | Mirror (Mirror Object)"), Authored))
			{
				Result.FrameInActorSpace = Authored.bHasBuilderFrame ? Authored.BuilderFrame : PCGUtilsModifierElement::BoundsCentreFrame(Authored.MeshData);
			}
		}
		return Result;
	}
	PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MirrorObjectType",
		"Modifier | Mirror: the Mirror Object pin has {0}; it takes one point, one DynMesh or one Builder. The pin was ignored."),
		FText::FromString(GetNameSafe(Reference ? Reference->GetClass() : nullptr))), InContext);
	return Result;
}

void UPCGUtilsModifierStackElementSettings::GetModifiers(TArray<const UPCGUtilsComponentModifier*>& OutModifiers) const
{
	for (const UPCGUtilsComponentModifier* Modifier : Stack.Modifiers)
	{
		OutModifiers.Add(Modifier);
	}
}

#if WITH_EDITOR
FText UPCGUtilsArrayModifierElementSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("ArrayTitle", "Modifier | Array");
}

FText UPCGUtilsArrayModifierElementSettings::GetNodeTooltipText() const
{
	return LOCTEXT("ArrayTooltip",
		"Blender's Array modifier: copies in a line, by a repeated transform, or round a circle. Works on DynMeshes and "
		"Builders (the Selector pin narrows it to a region), on points, and on splines, with the same settings an Array "
		"modifier on a component has. Builder inputs defer the operation until realization.");
}

FText UPCGUtilsMirrorModifierElementSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("MirrorTitle", "Modifier | Mirror");
}

FText UPCGUtilsMirrorModifierElementSettings::GetNodeTooltipText() const
{
	return LOCTEXT("MirrorTooltip",
		"Blender's Mirror modifier: a reflected copy across the enabled planes. Works on DynMeshes and Builders (the "
		"Selector pin narrows it to a region), on points, and on splines, with the same settings a Mirror modifier on a "
		"component has. Connect one point to Mirror Object to mirror about that point's frame. Builder inputs defer the "
		"operation until realization.");
}

FText UPCGUtilsModifierStackElementSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("StackTitle", "Modifier | Stack");
}

FText UPCGUtilsModifierStackElementSettings::GetNodeTooltipText() const
{
	return LOCTEXT("StackTooltip",
		"A whole modifier stack in one node: the list a component shows, applied top to bottom. Works on DynMeshes and "
		"Builders (the Selector pin narrows it to a region), on points, and on splines. A modifier that does not handle a "
		"kind of data is skipped for it, with a warning.");
}
#endif

#undef LOCTEXT_NAMESPACE
