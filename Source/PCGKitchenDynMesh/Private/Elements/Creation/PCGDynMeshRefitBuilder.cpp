// Copyright Max Harris
#include "Elements/Creation/PCGDynMeshRefitBuilder.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

namespace PCGUtilsBuilderRefit
{
bool Error(FPCGContext *Context, const FString &Message)
{
	PCGLog::LogErrorOnGraph(FText::FromString(Message), Context);
	return false;
}
bool Measure(const FPCGUtilsDynMeshBuildResult &Result, const FTransform &Frame, FBox &Bounds, FPCGContext *Context,
             int32 SeedIndex, const TCHAR *Role)
{
	const UDynamicMesh *Object = Result.MeshData ? Result.MeshData->GetDynamicMesh() : nullptr;
	const UE::Geometry::FDynamicMesh3 *Mesh = Object ? Object->GetMeshPtr() : nullptr;
	if (!Mesh)
		return Error(Context, FString::Printf(TEXT("%s Builder has no mesh at seed %d."), Role, SeedIndex));
	if (Mesh->VertexCount() == 0)
		return Error(Context,
		             FString::Printf(TEXT("%s Builder has 0 vertices at seed %d; bounds require at least one vertex."),
		                             Role, SeedIndex));
	Bounds = FBox(ForceInit);
	for (int32 ID : Mesh->VertexIndicesItr())
	{
		const FVector Position = Frame.InverseTransformPosition(FVector(Mesh->GetVertex(ID)));
		if (Position.ContainsNaN())
			return Error(Context,
			             FString::Printf(TEXT("%s Builder vertex %d at seed %d is non-finite."), Role, ID, SeedIndex));
		Bounds += Position;
	}
	return true;
}
class FRefitOperation final : public FPCGUtilsDynMeshBuilderOperation
{
  public:
	explicit FRefitOperation(const UPCGDynMeshRefitBuilderData *InData) : Data(InData)
	{
	}
	virtual bool Prepare() override
	{
		if (!Data->Source)
			return Error(Context, TEXT("Builder input is missing; exactly one source recipe is required."));
		Source = CreateChildOperation(*Data->Source);
		if (Data->Target)
			Target = CreateChildOperation(*Data->Target);
		return Source.IsValid() && (!Data->Target || Target.IsValid());
	}
	virtual bool Build(const FPCGUtilsDynMeshBuildContext &Input, FPCGUtilsDynMeshBuildResult &Output) const override
	{
		FPCGContext *Ctx = Input.Context ? Input.Context : Context;
		// Built as authored there is nothing to fit to, so fitting settings change nothing.
		if (Input.IsAuthored() && !Data->Target)
			return Source->Build(Input, Output);
		FString OrientationError;
		if (!Data->Fitting.Orientation.Validate(OrientationError))
			return Error(Ctx, FString::Printf(TEXT("Seed %d: %s"), Input.SeedIndex, *OrientationError));
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (!FMath::IsFinite(Data->Fitting.PaddingMin[Axis]))
				return Error(Ctx, FString::Printf(TEXT("PaddingMin axis %d is %g at seed %d; expected a finite value."),
				                                  Axis, Data->Fitting.PaddingMin[Axis], Input.SeedIndex));
			if (!FMath::IsFinite(Data->Fitting.PaddingMax[Axis]))
				return Error(Ctx, FString::Printf(TEXT("PaddingMax axis %d is %g at seed %d; expected a finite value."),
				                                  Axis, Data->Fitting.PaddingMax[Axis], Input.SeedIndex));
		}
		FTransform TargetFrame = Input.GetFittingTransform();
		FBox TargetBounds = Input.GetFittingBounds();
		if (Data->bRetarget)
		{
			if (!ResolveTarget(Input, Ctx, TargetFrame, TargetBounds))
				return false;
			PCGUtilsFitting::ApplyPadding(TargetBounds, Data->Fitting.PaddingMin, Data->Fitting.PaddingMax);
			Data->Fitting.Orientation.RemapTarget(TargetFrame, TargetBounds);
			FPCGUtilsDynMeshBuildContext Scoped = Input;
			Scoped.bHasFittingTarget = true;
			Scoped.FittingTransform = TargetFrame;
			Scoped.FittingBounds = TargetBounds;
			// The seed scale held apart from its frame follows the frame's: gone with a connected Target, whose measured
			// bounds already have their real size, and otherwise carried through the same axis remap.
			FTransform ScaleFrame(FQuat::Identity, FVector::ZeroVector, Target ? FVector::OneVector : Input.UnfittedSeedScale);
			FBox UnusedBounds(FVector::ZeroVector, FVector::ZeroVector);
			Data->Fitting.Orientation.RemapTarget(ScaleFrame, UnusedBounds);
			Scoped.UnfittedSeedScale = ScaleFrame.GetScale3D();
			return Source->Build(Scoped, Output);
		}
		return Refit(Input, Output, Ctx, TargetFrame, TargetBounds);
	}

  private:
	/** Replaces the incoming fitting target with the connected Target Builder's measured bounds, then validates it. */
	bool ResolveTarget(const FPCGUtilsDynMeshBuildContext &Input, FPCGContext *Ctx, FTransform &TargetFrame,
	                   FBox &TargetBounds) const
	{
		if (Target)
		{
			FPCGUtilsDynMeshBuildResult Reference;
			if (!Target->Build(Input, Reference))
				return false;
			if (Data->bUseTargetFrame && Reference.bHasBuilderFrame)
				TargetFrame = Reference.BuilderFrame;
			TargetFrame.SetScale3D(FVector::OneVector);
			if (!Measure(Reference, TargetFrame, TargetBounds, Ctx, Input.SeedIndex, TEXT("Target")))
				return false;
		}
		if (!TargetBounds.IsValid)
			return Error(Ctx, FString::Printf(TEXT("Fitting target bounds are invalid at seed %d."), Input.SeedIndex));
		if (TargetFrame.ContainsNaN())
			return Error(Ctx,
			             FString::Printf(TEXT("Fitting target transform is non-finite at seed %d."), Input.SeedIndex));
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (!FMath::IsFinite(TargetBounds.Min[Axis]) || !FMath::IsFinite(TargetBounds.Max[Axis]))
				return Error(
				    Ctx,
				    FString::Printf(TEXT("Fitting target bounds axis %d at seed %d has non-finite endpoints [%g, %g]."),
				                    Axis, Input.SeedIndex, TargetBounds.Min[Axis], TargetBounds.Max[Axis]));
			if (TargetBounds.Min[Axis] > TargetBounds.Max[Axis])
				return Error(Ctx,
				             FString::Printf(TEXT("Fitting target bounds axis %d at seed %d has Min %g > Max %g."),
				                             Axis, Input.SeedIndex, TargetBounds.Min[Axis], TargetBounds.Max[Axis]));
		}
		return true;
	}

	/**
	 * Fits the finished source result, changing only what is overridden. Not overridden: Scale To Fit keeps the
	 * result's size, an unticked Justify axis keeps its position on that axis, unticked padding is zero. With Align To
	 * Target Frame off, the result is measured along the target's axes and never turned, so nothing overridden leaves
	 * it exactly as built. With it on, the result is first moved from its own Builder frame onto the target's frame
	 * (the behaviour of every Refit saved before the overrides became opt-in).
	 */
	bool Refit(const FPCGUtilsDynMeshBuildContext &Input, FPCGUtilsDynMeshBuildResult &Output, FPCGContext *Ctx,
	           FTransform TargetFrame, FBox TargetBounds) const
	{
		const FPCGUtilsFittingDetails &Fitting = Data->Fitting;
		const FPCGUtilsScaleToFitDetails &Scale = Fitting.ScaleToFit;
		const FPCGUtilsJustificationDetails &Justify = Fitting.Justification;
		const bool bScale = Data->bOverrideScaleToFit && Scale.ScaleToFitMode != EPCGUtilsFitMode::None;
		const bool bJustified[3] = {Data->bOverrideJustification && Justify.bDoJustifyX,  Data->bOverrideJustification && Justify.bDoJustifyY, Data->bOverrideJustification && Justify.bDoJustifyZ};
		const EPCGUtilsScaleToFit AxisFit[3] = {Scale.ScaleToFitX, Scale.ScaleToFitY, Scale.ScaleToFitZ};
		bool bScaledAxis[3];
		for (int32 Axis = 0; Axis < 3; ++Axis)
			bScaledAxis[Axis] = bScale && (Scale.ScaleToFitMode == EPCGUtilsFitMode::Uniform
			                                   ? Scale.ScaleToFit != EPCGUtilsScaleToFit::None
			                                   : AxisFit[Axis] != EPCGUtilsScaleToFit::None);
		const bool bLocalTransform = !Fitting.LocalTransform.Equals(FTransform::Identity, 0.0);
		const bool bAlign = Data->bAlignToTargetFrame;

		// Nothing that moves geometry is overridden: the source result exactly as built (padding and orientation only
		// change the target the overrides fit to, and nothing fits to it).
		if (!bAlign && !bLocalTransform && !bScaledAxis[0] && !bScaledAxis[1] && !bScaledAxis[2] && !bJustified[0] &&
		    !bJustified[1] && !bJustified[2])
			return Source->Build(Input, Output);

		if (!ResolveTarget(Input, Ctx, TargetFrame, TargetBounds))
			return false;
		if (!Source->Build(Input, Output))
			return false;

		// Source geometry already contains its seed scale. Bake reference scale into the bounds,
		// so None preserves the realized dimensions instead of applying the seed scale twice.
		PCGUtilsFitting::ApplyPadding(TargetBounds,
		                              Data->bOverridePaddingMin ? Fitting.PaddingMin : FVector::ZeroVector,
		                              Data->bOverridePaddingMax ? Fitting.PaddingMax : FVector::ZeroVector);
		TargetBounds =
		    TargetBounds.TransformBy(FTransform(FQuat::Identity, FVector::ZeroVector, TargetFrame.GetScale3D()));
		TargetFrame.SetScale3D(FVector::OneVector);
		if (!Fitting.Orientation.GetRotation().IsIdentity())
			Fitting.Orientation.RemapTarget(TargetFrame, TargetBounds);
		FPCGUtilsFittingDetails PlacementFitting = Fitting;
		PlacementFitting.Orientation = FPCGUtilsFittingOrientation();
		PlacementFitting.PaddingMin = PlacementFitting.PaddingMax = FVector::ZeroVector;
		if (!Data->bOverrideScaleToFit)
			PlacementFitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;

		// The pivot the result reports; without one, the fitting target it was built against.
		FTransform SourceFrame = Output.bHasBuilderFrame ? Output.BuilderFrame : Input.GetFittingTransform();
		SourceFrame.SetScale3D(FVector::OneVector);
		// Aligned: measured in its own frame, so it lands on the target frame. Otherwise measured along the target's
		// axes, so an untouched axis maps to itself.
		const FTransform Measurement = bAlign ? SourceFrame : TargetFrame;
		FBox SourceBounds;
		if (!Measure(Output, Measurement, SourceBounds, Ctx, Input.SeedIndex, TEXT("Source")))
			return false;
		static const TCHAR *AxisNames[3] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Size = SourceBounds.GetSize()[Axis];
			if (Size <= UE_SMALL_NUMBER && bScaledAxis[Axis])
				return Error(Ctx, FString::Printf(TEXT("Source bounds size on %s is %g at seed %d; overriding Scale To "
				                                       "Fit requires a size greater than %g on that axis."),
				                                  AxisNames[Axis], Size, Input.SeedIndex, double(UE_SMALL_NUMBER)));
		}
		FTransform Placement;
		PlacementFitting.ComputeLocalTransform(TargetFrame, TargetBounds, SourceBounds, Placement);
		if (!bAlign)
		{
			// An axis rescaled here but not justified scales about the result's own pivot rather than the target's.
			const FVector Pivot = Measurement.InverseTransformPosition(SourceFrame.GetLocation());
			const FVector Landed = TargetFrame.InverseTransformPosition(Placement.TransformPosition(Pivot));
			FVector Correction = FVector::ZeroVector;
			for (int32 Axis = 0; Axis < 3; ++Axis)
				if (bScaledAxis[Axis] && !bJustified[Axis])
					Correction[Axis] = Pivot[Axis] - Landed[Axis];
			Placement.AddToTranslation(TargetFrame.GetRotation().RotateVector(Correction));
		}
		if (Placement.ContainsNaN())
			return Error(Ctx, FString::Printf(
			                      TEXT("Refit produced a non-finite placement at seed %d; source bounds size is %s."),
			                      Input.SeedIndex, *SourceBounds.GetSize().ToString()));
		// Two passes avoid collapsing rotated nonuniform scale into an inexact SRT composition.
		// MeshTransforms preserves vertex IDs, transforms normal overlays, and corrects reflected winding.
		Output.MeshData->GetMutableDynamicMesh()->EditMesh(
		    [&](UE::Geometry::FDynamicMesh3 &Mesh)
		    {
			    MeshTransforms::ApplyTransform(Mesh, UE::Geometry::FTransformSRT3d(Measurement.Inverse()), true);
			    MeshTransforms::ApplyTransform(Mesh, UE::Geometry::FTransformSRT3d(Placement), true);
		    });
		if (bAlign)
			Output.SetBuilderFrame(Placement);
		else
			// The pivot travels with the geometry: where its origin landed, turned by the placement's extra rotation.
			Output.SetBuilderFrame(FTransform(
			    Placement.GetRotation() * TargetFrame.GetRotation().Inverse() * SourceFrame.GetRotation(),
			    Placement.TransformPosition(Measurement.InverseTransformPosition(SourceFrame.GetLocation()))));
		return true;
	}

  private:
	TObjectPtr<const UPCGDynMeshRefitBuilderData> Data;
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Source, Target;
};
} // namespace PCGUtilsBuilderRefit

TSharedPtr<FPCGUtilsDynMeshBuilderOperation> UPCGDynMeshRefitBuilderData::CreateOperationInternal() const
{
	return MakeShared<PCGUtilsBuilderRefit::FRefitOperation>(this);
}
bool UPCGDynMeshRefitBuilderData::GetCarriedFitting(FPCGUtilsFittingDetails &OutFitting) const
{
	// Retarget and the legacy options work on the placed result, not on settings.
	if (bRetarget || Target || bAlignToTargetFrame || !Fitting.Orientation.GetRotation().IsIdentity() ||
	    !Fitting.LocalTransform.Equals(FTransform::Identity, 0.0) || !Source || !Source->GetCarriedFitting(OutFitting))
		return false;
	if (bOverrideScaleToFit)
	{
		const FPCGUtilsScaleToFitDetails &Scale = Fitting.ScaleToFit;
		if (Scale.ScaleToFitMode == EPCGUtilsFitMode::Individual)
		{
			// An axis set to None is not overridden.
			FPCGUtilsScaleToFitDetails &Out = OutFitting.ScaleToFit;
			if (Out.ScaleToFitMode != EPCGUtilsFitMode::Individual)
			{
				Out.ScaleToFitMode = EPCGUtilsFitMode::Individual;
				Out.ScaleToFitX = Out.ScaleToFitY = Out.ScaleToFitZ = EPCGUtilsScaleToFit::None;
			}
			if (Scale.ScaleToFitX != EPCGUtilsScaleToFit::None) Out.ScaleToFitX = Scale.ScaleToFitX;
			if (Scale.ScaleToFitY != EPCGUtilsScaleToFit::None) Out.ScaleToFitY = Scale.ScaleToFitY;
			if (Scale.ScaleToFitZ != EPCGUtilsScaleToFit::None) Out.ScaleToFitZ = Scale.ScaleToFitZ;
		}
		else if (Scale.ScaleToFitMode == EPCGUtilsFitMode::Uniform && Scale.ScaleToFit != EPCGUtilsScaleToFit::None)
		{
			OutFitting.ScaleToFit = Scale;
		}
	}
	if (bOverrideJustification)
	{
		const FPCGUtilsJustificationDetails &Justify = Fitting.Justification;
		FPCGUtilsJustificationDetails &Out = OutFitting.Justification;
		if (Justify.bDoJustifyX) { Out.bDoJustifyX = true; Out.JustifyX = Justify.JustifyX; }
		if (Justify.bDoJustifyY) { Out.bDoJustifyY = true; Out.JustifyY = Justify.JustifyY; }
		if (Justify.bDoJustifyZ) { Out.bDoJustifyZ = true; Out.JustifyZ = Justify.JustifyZ; }
	}
	if (bOverridePaddingMin)
		OutFitting.PaddingMin = Fitting.PaddingMin;
	if (bOverridePaddingMax)
		OutFitting.PaddingMax = Fitting.PaddingMax;
	return true;
}
void UPCGDynMeshRefitBuilderData::AddToCrc(FArchiveCrc32 &Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
		return;
	uint32 SourceCrc = Source ? Source->GetOrComputeCrc(true).GetValue() : 0;
	uint32 TargetCrc = Target ? Target->GetOrComputeCrc(true).GetValue() : 0;
	bool Retarget = bRetarget, UseFrame = bUseTargetFrame;
	bool OverrideScale = bOverrideScaleToFit, OverrideJustify = bOverrideJustification, OverridePadMin = bOverridePaddingMin, OverridePadMax = bOverridePaddingMax,
	     Align = bAlignToTargetFrame;
	Ar << SourceCrc << TargetCrc << Retarget << UseFrame << OverrideScale << OverrideJustify << OverridePadMin << OverridePadMax << Align;
	// The Justification axis switches (the per-axis overrides) are part of the struct.
	FPCGUtilsFittingDetails Copy = Fitting;
	FPCGUtilsFittingDetails::StaticStruct()->SerializeItem(Ar, &Copy, nullptr);
}
UPCGDynMeshRefitBuilderSettings::UPCGDynMeshRefitBuilderSettings()
{
	// The default of the legacy whole fitting, which older saves are read against. Keep it.
	Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
	// Nothing is overridden by default, including every Justify axis.
	Justification.bDoJustifyX = Justification.bDoJustifyY = Justification.bDoJustifyZ = false;
}
void UPCGDynMeshRefitBuilderSettings::Serialize(FArchive &Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
	// After the saved properties are read, so the saved whole fitting is there to copy. Only for real loads of saved
	// data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
	    !Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
	    Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::RefitOptInOverrides)
	{
		ApplyLegacyWholeFitting();
	}
}
void UPCGDynMeshRefitBuilderSettings::ApplyLegacyWholeFitting()
{
	if (bRetarget)
		return; // Retarget reads only its Target settings, which did not change.
	ScaleToFit = Fitting.ScaleToFit;
	Justification = Fitting.Justification;
	PaddingMin = Fitting.PaddingMin;
	PaddingMax = Fitting.PaddingMax;
	LocalTransform = Fitting.LocalTransform;
	bOverrideScaleToFit = bOverrideJustification = bOverridePaddingMin = bOverridePaddingMax = true;
	// An older Refit always read Target when something was connected, and used the seed when nothing was.
	TargetMode = bUseTargetFrame ? EPCGUtilsRefitTarget::TargetBuilder : EPCGUtilsRefitTarget::TargetBuilderIncomingAxes;
	bAlignToTargetFrame = true;
}
TConstArrayView<TPair<FName, FName>> UPCGDynMeshRefitBuilderSettings::GetLegacyOverridePinRenames()
{
	static const TArray<TPair<FName, FName>> Renames = []
	{
		TArray<TPair<FName, FName>> Result;
		for (const TCHAR *Axis : {TEXT("JustifyX"), TEXT("JustifyY"), TEXT("JustifyZ")})
			for (const TCHAR *Member : {TEXT("From"), TEXT("FromValue"), TEXT("To"), TEXT("ToValue")})
			{
				const FString Path = FString::Printf(TEXT("Justification/%s/%s"), Axis, Member);
				Result.Emplace(FName(TEXT("Fitting/") + Path), FName(Path));
			}
		return Result;
	}();
	return Renames;
}
#if WITH_EDITOR
void UPCGDynMeshRefitBuilderSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode *InOutNode,
                                                                       TArray<TObjectPtr<UPCGPin>> &InputPins,
                                                                       TArray<TObjectPtr<UPCGPin>> &OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (!InOutNode)
		return;
	// Renaming a pin the node does not have is a no-op, so this is safe on every load.
	for (const TPair<FName, FName> &Rename : GetLegacyOverridePinRenames())
		InOutNode->RenameInputPin(Rename.Key, Rename.Value);
	if (!bRetarget)
		bLegacyTargetPin = InputPins.ContainsByPredicate([](const TObjectPtr<UPCGPin> &Pin)
		                                                 { return Pin && Pin->Properties.Label == TEXT("Target") && Pin->EdgeCount() > 0; });
}
#endif
void UPCGDynMeshRefitBuilderSettings::PostLoad()
{
	Super::PostLoad();
	const FPCGUtilsFittingOrientation Default;
	if (Fitting.Orientation.AxisOrder != Default.AxisOrder ||
	    Fitting.Orientation.RotationConstruction != Default.RotationConstruction)
	{
		Orientation = Fitting.Orientation;
		Fitting.Orientation = Default;
	}
}
TArray<FPCGPinProperties> UPCGDynMeshRefitBuilderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	// Several Builders give one refit each, in order.
	Pins.Emplace_GetRef(TEXT("Builder"), FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), true, true)
	    .SetRequiredPin();
	// Retarget's whole purpose, and on a Refit only where an old graph has it connected. Optional: connected, it is the
	// fitting target; not connected, the seed (or an outer Retarget) is. One Target serves every Builder; several are
	// paired with the Builders in order.
	if (bRetarget || bLegacyTargetPin)
		Pins.Emplace(TEXT("Target"), FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(), true, true);
	return Pins;
}
UPCGUtilsDynMeshFactoryData *UPCGDynMeshRefitBuilderSettings::CreateFactory(FPCGContext *Context,
                                                                            UPCGUtilsDynMeshFactoryData *Existing) const
{
	TArray<UPCGUtilsFactoryData *> Factories;
	CreateFactoriesBase(Context, Factories);
	return Factories.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshFactoryData>(Factories[0]);
}

void UPCGDynMeshRefitBuilderSettings::CreateFactoriesBase(FPCGContext *Context,
                                                         TArray<UPCGUtilsFactoryData *> &OutFactories) const
{
	// Read in pin order, so Builder N pairs with Target N and each output keeps its own input's tags.
	auto ReadBuilders = [Context](FName Pin, TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> &Out)
	{
		const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(Pin);
		for (int32 Index = 0; Index < Inputs.Num(); ++Index)
		{
			const UPCGUtilsDynMeshBuilderFactoryData *Builder = Cast<const UPCGUtilsDynMeshBuilderFactoryData>(Inputs[Index].Data);
			if (!Builder)
			{
				PCGUtilsBuilderRefit::Error(Context, FString::Printf(TEXT("%s input %d is not a Builder."), *Pin.ToString(), Index));
				return false;
			}
			Out.Add(Builder);
		}
		return true;
	};

	TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> Sources, Targets;
	if (!ReadBuilders(TEXT("Builder"), Sources) || !ReadBuilders(TEXT("Target"), Targets))
		return;
	if (Sources.IsEmpty())
	{
		PCGUtilsBuilderRefit::Error(Context, TEXT("Builder input is empty; at least 1 Builder is required."));
		return;
	}
	if (Targets.Num() > 1 && Targets.Num() != Sources.Num())
	{
		PCGUtilsBuilderRefit::Error(
		    Context, FString::Printf(TEXT("Target input holds %d Builders and Builder input holds %d; Target must hold "
		                                  "1 (used for every Builder) or the same number (paired in order)."),
		                             Targets.Num(), Sources.Num()));
		return;
	}

	for (int32 Index = 0; Index < Sources.Num(); ++Index)
	{
		UPCGDynMeshRefitBuilderData *Result = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshRefitBuilderData>(Context);
		Result->Source = Sources[Index];
		Result->Target = Targets.IsEmpty() ? nullptr : Targets[Targets.Num() == 1 ? 0 : Index];
		// Every value comes from the settings above; the saved whole fitting is only the source of the load-time copy.
		Result->Fitting = Fitting;
		Result->Fitting.ScaleToFit = ScaleToFit;
		Result->Fitting.Justification = Justification;
		Result->Fitting.PaddingMin = PaddingMin;
		Result->Fitting.PaddingMax = PaddingMax;
		Result->Fitting.Orientation = Orientation;
		Result->Fitting.LocalTransform = LocalTransform;
		Result->bOverrideScaleToFit = bOverrideScaleToFit;
		Result->bOverridePaddingMin = bOverridePaddingMin;
		Result->bOverridePaddingMax = bOverridePaddingMax;
		Result->bAlignToTargetFrame = bAlignToTargetFrame;
		Result->bOverrideJustification = bOverrideJustification;
		Result->bRetarget = bRetarget;
		// The Target Builder's own frame, except on a node saved with the removed incoming-axes choice.
		Result->bUseTargetFrame = bRetarget ? bUseTargetFrame : TargetMode != EPCGUtilsRefitTarget::TargetBuilderIncomingAxes;
		if (bRetarget)
		{
			Result->Fitting.Orientation = TargetOrientation;
			Result->Fitting.PaddingMin = TargetPaddingMin;
			Result->Fitting.PaddingMax = TargetPaddingMax;
		}
		if (UPCGUtilsDynMeshFactoryData *Factory = Super::CreateFactory(Context, Result))
		{
			OutFactories.Add(Factory);
		}
	}
}
