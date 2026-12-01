// Copyright Max Harris

#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"
#if WITH_EDITOR
#include "UObject/UnrealType.h"
#endif

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshVertexScaleModifier"

FPCGUtilsDynMeshVertexScaleModifier::FPCGUtilsDynMeshVertexScaleModifier()
{
	// A straight line from (0,0) to (1,1) that extrapolates linearly: the remap is unchanged by the default curve,
	// whether or not Clamp To Output Range is on.
	FRichCurve* Curve = RemapCurve.GetRichCurve();
	const FKeyHandle Low = Curve->AddKey(0.0f, 0.0f);
	const FKeyHandle High = Curve->AddKey(1.0f, 1.0f);
	Curve->SetKeyInterpMode(Low, RCIM_Linear);
	Curve->SetKeyInterpMode(High, RCIM_Linear);
	Curve->PreInfinityExtrap = RCCE_Linear;
	Curve->PostInfinityExtrap = RCCE_Linear;
}

namespace PCGUtilsDynMeshVertexScale
{
	namespace
	{
		float MapVertexScaleValue(const FPCGUtilsDynMeshVertexScaleModifier& Modifier, const FRichCurve& Curve, float Value)
		{
			const double InLow = Modifier.InputRange.X;
			const double InHigh = Modifier.InputRange.Y;
			double V = Value;
			if (Modifier.bInvert)
			{
				V = InLow + InHigh - V;
			}
			if (!Modifier.bRemap || FMath::IsNearlyEqual(InLow, InHigh))
			{
				return static_cast<float>(V);
			}
			double Alpha = (V - InLow) / (InHigh - InLow);
			if (Modifier.bClampToOutputRange)
			{
				Alpha = FMath::Clamp(Alpha, 0.0, 1.0);
			}
			// An empty curve means "no shaping" rather than "everything is 0".
			const double Shaped = Curve.GetNumKeys() > 0 ? static_cast<double>(Curve.Eval(static_cast<float>(Alpha))) : Alpha;
			double Result = FMath::Lerp(Modifier.OutputRange.X, Modifier.OutputRange.Y, Shaped);
			if (Modifier.bClampToOutputRange)
			{
				Result = FMath::Clamp(Result, FMath::Min(Modifier.OutputRange.X, Modifier.OutputRange.Y),
					FMath::Max(Modifier.OutputRange.X, Modifier.OutputRange.Y));
			}
			return static_cast<float>(Result);
		}

		/** Each invariant on its own, naming the property and value. */
		bool ValidateVertexScaleModifier(const FPCGUtilsDynMeshVertexScaleModifier& Modifier, FText& OutError)
		{
			if (Modifier.bRemap && FMath::IsNearlyEqual(Modifier.InputRange.X, Modifier.InputRange.Y))
			{
				OutError = FText::Format(LOCTEXT("EmptyInputRange",
					"Vertex Scale: Input Range is {0}..{1}; with Remap on, its X and Y must differ."),
					FText::AsNumber(Modifier.InputRange.X), FText::AsNumber(Modifier.InputRange.Y));
				return false;
			}
			return true;
		}

		/** Averages the distinct colour elements of each requested vertex. */
		void EvaluateVertexScaleColors(const FPCGUtilsDynMeshVertexScaleResolved& Resolved, const UE::Geometry::FDynamicMesh3& Mesh,
			TConstArrayView<int32> VertexIDs, FPCGUtilsDynMeshVertexScaleValues& Out)
		{
			const int32 ChannelIndex = static_cast<int32>(Resolved.Modifier.Channel);
			const UE::Geometry::FDynamicMeshColorOverlay* Colors =
				Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;
			Out.Report.bSourceAbsent = Colors == nullptr;
			TArray<int> Elements;
			for (const int32 VertexID : VertexIDs)
			{
				Out.Evaluated[VertexID] = true;
				++Out.Report.EvaluatedCount;
				if (Colors)
				{
					Elements.Reset();
					Colors->GetVertexElements(VertexID, Elements);
					if (!Elements.IsEmpty())
					{
						// Average the distinct elements: a seam vertex has one per side, and corner counts would weight
						// a side by how many triangles happen to touch it.
						double Sum = 0.0;
						for (const int ElementID : Elements)
						{
							Sum += Colors->GetElement(ElementID)[ChannelIndex];
						}
						Out.Values[VertexID] = Resolved.MapValue(static_cast<float>(Sum / Elements.Num()));
						continue;
					}
				}
				Out.Values[VertexID] = Resolved.Modifier.MissingValue;
				++Out.Report.MissingCount;
			}
		}
	}

	float FPCGUtilsDynMeshVertexScaleResolved::MapValue(float Value) const
	{
		return MapVertexScaleValue(Modifier, Curve, Value);
	}

	double FPCGUtilsDynMeshVertexScaleValues::Apply(int32 VertexID, double Amount) const
	{
		return HasValue(VertexID) ? ApplyValue(ApplyMode, Amount, Values[VertexID]) : Amount;
	}

	double ApplyValue(EPCGUtilsDynMeshVertexScaleApplyMode Mode, double Amount, double Value)
	{
		switch (Mode)
		{
		case EPCGUtilsDynMeshVertexScaleApplyMode::Add: return Amount + Value;
		case EPCGUtilsDynMeshVertexScaleApplyMode::Subtract: return Amount - Value;
		case EPCGUtilsDynMeshVertexScaleApplyMode::Max: return FMath::Max(Amount, Value);
		case EPCGUtilsDynMeshVertexScaleApplyMode::Min: return FMath::Min(Amount, Value);
		case EPCGUtilsDynMeshVertexScaleApplyMode::Multiply:
		default: return Amount * Value;
		}
	}

	bool HasPainterPin(const FPCGUtilsDynMeshVertexScaleModifier& Modifier)
	{
		return Modifier.Source == EPCGUtilsDynMeshVertexScaleSource::Painter;
	}

	bool UsesPainter(const FPCGUtilsDynMeshVertexScaleModifier& Modifier)
	{
		return Modifier.bEnabled && HasPainterPin(Modifier);
	}

	void AddPainterPin(TArray<FPCGPinProperties>& Pins, const FPCGUtilsDynMeshVertexScaleModifier& Modifier)
	{
		if (!HasPainterPin(Modifier))
		{
			return;
		}
		Pins.Emplace(PainterPinLabel, FPCGDataTypeIdentifier(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId()),
			/*bAllowMultipleConnections*/ false, /*bAllowMultipleData*/ false,
			LOCTEXT("PainterPinTooltip",
				"One Painter giving the per-vertex value (Vertex Scale Source is Painter). It is evaluated only for the vertices "
				"this node affects and is never written to the mesh. Every mesh on In uses this Painter, each as its own target."));
	}

#if WITH_EDITOR
	bool IsPinChange(const FPropertyChangedEvent& Event, FName ModifierMember)
	{
		return Event.GetMemberPropertyName() == ModifierMember && Event.GetPropertyName() ==
			GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, Source);
	}
#endif

	FText GetBuilderRejectionReason()
	{
		return LOCTEXT("BuilderWithPainter",
			"Vertex Scale Source is Painter, and a Painter needs a realized mesh. Realize the Builder first (DynMesh | Realize Builders), or use the Vertex Color source.");
	}

	bool Resolve(FPCGContext* Context, const FPCGUtilsDynMeshVertexScaleModifier& Modifier, FPCGUtilsDynMeshVertexScaleResolved& OutResolved)
	{
		OutResolved = FPCGUtilsDynMeshVertexScaleResolved();
		OutResolved.Modifier = Modifier;
		if (!Modifier.bEnabled)
		{
			return true;
		}

		FText Error;
		if (!ValidateVertexScaleModifier(Modifier, Error))
		{
			PCGLog::LogErrorOnGraph(Error, Context);
			return false;
		}

		if (Modifier.bRemap)
		{
			if (Modifier.bUseExternalRemapCurve)
			{
				if (Modifier.ExternalRemapCurve.IsNull())
				{
					PCGLog::LogErrorOnGraph(LOCTEXT("NoExternalCurve",
						"Vertex Scale: Use External Remap Curve is on but External Remap Curve is empty. Pick a Curve Float asset, or turn Use External Remap Curve off to use the inline Remap Curve."), Context);
					return false;
				}
				const UCurveFloat* CurveAsset = Modifier.ExternalRemapCurve.LoadSynchronous();
				if (!CurveAsset)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ExternalCurveLoadFailed",
						"Vertex Scale: External Remap Curve '{0}' could not be loaded."),
						FText::FromString(Modifier.ExternalRemapCurve.ToString())), Context);
					return false;
				}
				OutResolved.Curve = CurveAsset->FloatCurve;
			}
			else
			{
				OutResolved.Curve = *Modifier.RemapCurve.GetRichCurveConst();
			}
		}

		if (Modifier.Source == EPCGUtilsDynMeshVertexScaleSource::Painter)
		{
			const TArray<FPCGTaggedData> Inputs = Context ? Context->InputData.GetInputsByPin(PainterPinLabel) : TArray<FPCGTaggedData>();
			if (Inputs.IsEmpty())
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter",
					"Vertex Scale: Source is Painter but nothing is connected to the Painter pin. Connect a Painter, or set Source to Vertex Color."), Context);
				return false;
			}
			if (Inputs.Num() > 1)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TooManyPainters",
					"Vertex Scale: the Painter pin has {0} inputs; it takes exactly one Painter (combine several with Painter | Blend)."),
					FText::AsNumber(Inputs.Num())), Context);
				return false;
			}
			const UPCGUtilsDynMeshVertexValueFactoryData* Source = Cast<UPCGUtilsDynMeshVertexValueFactoryData>(Inputs[0].Data);
			if (!Source)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotAPainter",
					"Vertex Scale: the Painter pin received {0}, which is not a Painter."),
					FText::FromString(Inputs[0].Data ? Inputs[0].Data->GetClass()->GetName() : TEXT("null data"))), Context);
				return false;
			}
			OutResolved.ValueSource = Source;
		}
		return true;
	}

	bool EvaluateVertices(const FPCGUtilsDynMeshVertexScaleResolved& Resolved, const FPCGUtilsDynMeshVertexValueContext& ValueContext,
		const TArray<int32>* VertexIDs, FPCGUtilsDynMeshVertexScaleValues& OutValues, FText& OutError)
	{
		OutValues = FPCGUtilsDynMeshVertexScaleValues();
		OutValues.bEnabled = Resolved.IsEnabled();
		OutValues.ApplyMode = Resolved.Modifier.ApplyMode;
		if (!OutValues.bEnabled)
		{
			return true;
		}
		if (!ValueContext.Mesh)
		{
			OutError = LOCTEXT("NoMesh", "Vertex Scale: there is no mesh to evaluate.");
			return false;
		}
		const UE::Geometry::FDynamicMesh3& Mesh = *ValueContext.Mesh;

		TArray<int32> AllVertices;
		if (!VertexIDs)
		{
			AllVertices.Reserve(Mesh.VertexCount());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				AllVertices.Add(VertexID);
			}
			VertexIDs = &AllVertices;
		}
		// Only real vertices, each once.
		TArray<int32> Requested;
		Requested.Reserve(VertexIDs->Num());
		TBitArray<> Seen(false, Mesh.MaxVertexID());
		for (const int32 VertexID : *VertexIDs)
		{
			if (Mesh.IsVertex(VertexID) && !Seen[VertexID])
			{
				Seen[VertexID] = true;
				Requested.Add(VertexID);
			}
		}

		OutValues.Values.Init(1.0f, Mesh.MaxVertexID());
		OutValues.Evaluated.Init(false, Mesh.MaxVertexID());

		if (Resolved.Modifier.Source == EPCGUtilsDynMeshVertexScaleSource::VertexColor)
		{
			EvaluateVertexScaleColors(Resolved, Mesh, Requested, OutValues);
			return true;
		}

		if (!Resolved.ValueSource)
		{
			OutError = LOCTEXT("PainterNotResolved", "Vertex Scale: Source is Painter but no Painter was resolved for this node.");
			return false;
		}
		const TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> Evaluator =
			Resolved.ValueSource->CreateVertexValueEvaluator(ValueContext.Context);
		if (!Evaluator)
		{
			OutError = FText::Format(LOCTEXT("NoEvaluator", "Vertex Scale: the connected {0} cannot give per-vertex values."),
				FText::FromString(Resolved.ValueSource->GetClass()->GetName()));
			return false;
		}
		if (!Evaluator->Prepare(ValueContext))
		{
			OutError = LOCTEXT("PainterPrepareFailed", "Vertex Scale: the Painter could not run on this mesh (see the Painter's own error).");
			return false;
		}

		TArray<float> Raw;
		TArray<bool> HasValue;
		Raw.SetNumUninitialized(Requested.Num());
		HasValue.SetNumUninitialized(Requested.Num());
		Evaluator->Evaluate(Requested, static_cast<EPCGUtilsDynMeshVertexValueChannel>(Resolved.Modifier.Channel), Raw, HasValue);
		for (int32 Index = 0; Index < Requested.Num(); ++Index)
		{
			const int32 VertexID = Requested[Index];
			OutValues.Evaluated[VertexID] = true;
			++OutValues.Report.EvaluatedCount;
			if (HasValue[Index])
			{
				OutValues.Values[VertexID] = Resolved.MapValue(Raw[Index]);
			}
			else
			{
				OutValues.Values[VertexID] = Resolved.Modifier.MissingValue;
				++OutValues.Report.MissingCount;
			}
		}
		return true;
	}

	bool EvaluateForInput(const FPCGUtilsDynMeshVertexScaleResolved& Resolved, FPCGContext* Context,
		const UPCGDynamicMeshData* MeshData, const UE::Geometry::FDynamicMesh3& Mesh, int32 InputIndex, int32 InputCount,
		const TArray<int32>* VertexIDs, FPCGUtilsDynMeshVertexScaleValues& OutValues)
	{
		FPCGUtilsDynMeshVertexValueContext ValueContext;
		ValueContext.Context = Context;
		ValueContext.MeshData = MeshData;
		ValueContext.Mesh = &Mesh;
		ValueContext.DataSetIndex = InputIndex;
		ValueContext.DataSetCount = InputCount;
		if (UsesPainter(Resolved.Modifier) && Context)
		{
			// DynMesh geometry is target-actor-local by the module's convention; Painters see world samples through this.
			ValueContext.LocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, MeshData, true);
		}
		FText Error;
		if (!EvaluateVertices(Resolved, ValueContext, VertexIDs, OutValues, Error))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EvaluateFailed", "Input {0}: {1}"),
				FText::AsNumber(InputIndex), Error), Context);
			return false;
		}
		LogReport(Context, Resolved, OutValues, InputIndex);
		return true;
	}

	void LogReport(FPCGContext* Context, const FPCGUtilsDynMeshVertexScaleResolved& Resolved,
		const FPCGUtilsDynMeshVertexScaleValues& Values, int32 InputIndex)
	{
		if (!Values.bEnabled || Values.Report.EvaluatedCount == 0)
		{
			return;
		}
		if (Values.Report.bSourceAbsent)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoVertexColors",
				"Vertex Scale (input {0}): the mesh has no vertex colours, so every vertex uses Missing Value ({1})."),
				FText::AsNumber(InputIndex), FText::AsNumber(Resolved.Modifier.MissingValue)), Context);
		}
		else if (Resolved.Modifier.Source == EPCGUtilsDynMeshVertexScaleSource::Painter && Values.Report.MissingCount == Values.Report.EvaluatedCount)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("PainterHasNoChannel",
				"Vertex Scale (input {0}): the Painter's colour result never sets channel {1}, so every vertex uses Missing Value ({2})."),
				FText::AsNumber(InputIndex), UEnum::GetDisplayValueAsText(Resolved.Modifier.Channel),
				FText::AsNumber(Resolved.Modifier.MissingValue)), Context);
		}
	}

	bool Evaluate(const UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshVertexScaleModifier& Modifier,
		TArray<float>& OutScale, FPCGUtilsDynMeshVertexScaleReport* OutReport, FText& OutError)
	{
		OutScale.Init(1.0f, Mesh.MaxVertexID());
		if (OutReport) { *OutReport = FPCGUtilsDynMeshVertexScaleReport(); }
		if (!Modifier.bEnabled)
		{
			return true;
		}
		if (!ValidateVertexScaleModifier(Modifier, OutError))
		{
			return false;
		}
		if (Modifier.Source != EPCGUtilsDynMeshVertexScaleSource::VertexColor)
		{
			OutError = LOCTEXT("EvaluateNeedsResolve",
				"Vertex Scale: Source is Painter, which this node does not support (it needs Resolve and EvaluateVertices).");
			return false;
		}
		FPCGUtilsDynMeshVertexScaleResolved Resolved;
		Resolved.Modifier = Modifier;
		Resolved.Curve = *Modifier.RemapCurve.GetRichCurveConst();
		FPCGUtilsDynMeshVertexValueContext ValueContext;
		ValueContext.Mesh = &Mesh;
		FPCGUtilsDynMeshVertexScaleValues Values;
		if (!EvaluateVertices(Resolved, ValueContext, nullptr, Values, OutError))
		{
			return false;
		}
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			OutScale[VertexID] = Values.Values[VertexID];
		}
		if (OutReport) { *OutReport = Values.Report; }
		return true;
	}

	float MapValue(const FPCGUtilsDynMeshVertexScaleModifier& Modifier, float Value)
	{
		return MapVertexScaleValue(Modifier, *Modifier.RemapCurve.GetRichCurveConst(), Value);
	}
}

#undef LOCTEXT_NAMESPACE
