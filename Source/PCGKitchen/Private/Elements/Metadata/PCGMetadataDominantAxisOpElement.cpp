// Copyright Max Harris

#include "Elements/Metadata/PCGMetadataDominantAxisOpElement.h"

#include "PCGPin.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataDominantAxisOpElement)

#define LOCTEXT_NAMESPACE "PCGMetadataDominantAxisOpElement"

namespace PCGMetadataDominantAxisOp
{
	/** Zeroes every component but the dominant one (first wins a tie), which becomes its sign or stays as it is. */
	template <int32 Num>
	void SnapComponents(double (&Components)[Num], const EPCGDominantAxisOutput Output)
	{
		int32 Best = 0;
		for (int32 Index = 1; Index < Num; ++Index)
		{
			if (FMath::Abs(Components[Index]) > FMath::Abs(Components[Best]))
			{
				Best = Index;
			}
		}
		const double Kept = Output == EPCGDominantAxisOutput::UnitAxis ? FMath::Sign(Components[Best]) : Components[Best];
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Components[Index] = Index == Best ? Kept : 0.0;
		}
	}

	FVector2D DominantAxis(const FVector2D& Value, const EPCGDominantAxisOutput Output)
	{
		double C[2] = {Value.X, Value.Y};
		SnapComponents(C, Output);
		return FVector2D(C[0], C[1]);
	}

	FVector DominantAxis(const FVector& Value, const EPCGDominantAxisOutput Output)
	{
		double C[3] = {Value.X, Value.Y, Value.Z};
		SnapComponents(C, Output);
		return FVector(C[0], C[1], C[2]);
	}

	FVector4 DominantAxis(const FVector4& Value, const EPCGDominantAxisOutput Output)
	{
		double C[4] = {Value.X, Value.Y, Value.Z, Value.W};
		SnapComponents(C, Output);
		return FVector4(C[0], C[1], C[2], C[3]);
	}
}

FPCGAttributePropertyInputSelector UPCGMetadataDominantAxisOpSettings::GetInputSource(uint32 Index) const
{
	return Index == 0 ? InputSource1 : FPCGAttributePropertyInputSelector();
}

FName UPCGMetadataDominantAxisOpSettings::GetInputPinLabel(uint32 Index) const
{
	return Index == 0 ? PCGPinConstants::DefaultInputLabel : NAME_None;
}

bool UPCGMetadataDominantAxisOpSettings::IsSupportedInputType(uint16 TypeId, uint32 InputIndex, bool& bHasSpecialRequirement) const
{
	bHasSpecialRequirement = false;
	return PCG::Private::IsOfTypes<FVector2D, FVector, FVector4>(TypeId);
}

#if WITH_EDITOR
FText UPCGMetadataDominantAxisOpSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Dominant Axis");
}

FText UPCGMetadataDominantAxisOpSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Snaps a vector to its dominant axis: the component with the largest magnitude keeps its sign, every "
		"other component becomes 0. (0.3, -0.9, 0.2) gives (0, -1, 0), or (0, -0.9, 0) with Keep Component.\n"
		"A tie goes to the first axis (X, then Y, Z, W); a zero vector stays zero. Vector2, Vector and Vector4.");
}
#endif

FPCGElementPtr UPCGMetadataDominantAxisOpSettings::CreateElement() const
{
	return MakeShared<FPCGMetadataDominantAxisOpElement>();
}

bool FPCGMetadataDominantAxisOpElement::DoOperation(PCGMetadataOps::FOperationData& OperationData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMetadataDominantAxisOpElement::Execute);

	const UPCGMetadataDominantAxisOpSettings* Settings = CastChecked<UPCGMetadataDominantAxisOpSettings>(OperationData.Settings);

	auto Func = [this, Output = Settings->Output, &OperationData]<typename AttributeType>(AttributeType) -> bool
	{
		if constexpr (PCG::Private::IsOfTypes<AttributeType, FVector2D, FVector, FVector4>())
		{
			return DoUnaryOp<AttributeType>(OperationData,
				[Output](const AttributeType& Value) -> AttributeType
				{
					return PCGMetadataDominantAxisOp::DominantAxis(Value, Output);
				});
		}
		else
		{
			ensure(false);
			return true;
		}
	};

	return PCGMetadataAttribute::CallbackWithRightType(OperationData.MostComplexInputType, Func);
}

#undef LOCTEXT_NAMESPACE
