// Copyright Max Harris

#include "Factories/PCGUtilsDynMeshPainterFactory.h"

#include "Factories/PCGUtilsDynMeshFactories.h"
#include "PCGContext.h"
#include "Target/PCGUtilsPainterPreparedOperation.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshPainterFactory"

PCG_DEFINE_TYPE_INFO(FPCGUtilsDynMeshPainterFactoryDataTypeInfo, UPCGUtilsDynMeshPainterFactoryData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGUtilsDynMeshPainterFactoryDataTypeInfo)

TSharedPtr<FPCGUtilsDynMeshPainterOperation> UPCGUtilsDynMeshPainterFactoryData::CreateOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = CreateOperationInternal();
	if (Operation)
	{
		Operation->BindContext(InContext);
	}
	return Operation;
}

TSharedPtr<FPCGUtilsDynMeshPainterOperation>
UPCGUtilsDynMeshPainterFactoryData::CreateOperationInternal() const
{
	return nullptr;
}

namespace PCGUtilsPainterVertexValue
{
	/** A Painter driving a DynMesh process's per-vertex amount. Never writes to the mesh. */
	class FPainterVertexValueEvaluator final : public IPCGUtilsDynMeshVertexValueEvaluator
	{
	public:
		FPainterVertexValueEvaluator(const UPCGUtilsDynMeshPainterFactoryData* InPainter, FPCGContext* InContext)
			: Painter(InPainter), PCGContext(InContext)
		{
		}

		virtual bool Prepare(const FPCGUtilsDynMeshVertexValueContext& InContext) override
		{
			Prepared.Reset();
			if (!InContext.Mesh)
			{
				return false;
			}
			// The process's mesh is always native DynMesh data, so Painter by Vertex ID pairing works.
			Prepared = MakeUnique<FPCGUtilsPainterPreparedOperation>(InContext.MeshData, *InContext.Mesh,
				InContext.LocalToWorld, InContext.DataSetIndex, InContext.DataSetCount, true);
			if (!Prepared->Prepare(Painter, InContext.Context ? InContext.Context : PCGContext))
			{
				Prepared.Reset();
				return false;
			}
			return true;
		}

		virtual void Evaluate(TConstArrayView<int32> VertexIDs, EPCGUtilsDynMeshVertexValueChannel Channel,
			TArrayView<float> OutValues, TArrayView<bool> OutHasValue) const override
		{
			check(OutValues.Num() == VertexIDs.Num() && OutHasValue.Num() == VertexIDs.Num());
			const int32 ChannelIndex = static_cast<int32>(Channel);
			const EPCGUtilsDynMeshPainterColorChannel ChannelFlag =
				static_cast<EPCGUtilsDynMeshPainterColorChannel>(1 << ChannelIndex);
			for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
			{
				OutValues[Index] = 0.0f;
				OutHasValue[Index] = false;
				if (!Prepared)
				{
					continue;
				}
				const FPCGUtilsDynMeshPainterValue Value = Prepared->Evaluate(VertexIDs[Index]);
				if (Value.Type == EPCGUtilsDynMeshPainterValueType::Scalar)
				{
					OutValues[Index] = Value.Scalar;
					OutHasValue[Index] = true;
				}
				else if (EnumHasAnyFlags(Value.ColorChannels, ChannelFlag))
				{
					OutValues[Index] = Value.Color[ChannelIndex];
					OutHasValue[Index] = true;
				}
			}
		}

	private:
		const UPCGUtilsDynMeshPainterFactoryData* Painter = nullptr;
		FPCGContext* PCGContext = nullptr;
		TUniquePtr<FPCGUtilsPainterPreparedOperation> Prepared;
	};
}

TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> UPCGUtilsDynMeshPainterFactoryData::CreateVertexValueEvaluator(
	FPCGContext* InContext) const
{
	return MakeShared<PCGUtilsPainterVertexValue::FPainterVertexValueEvaluator>(this, InContext);
}

bool FPCGUtilsDynMeshPainterOperation::Initialize(
	const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext)
{
	PainterContext = &InPainterContext;
	return true;
}

namespace PCGUtilsDynMeshFactories
{
	const TSet<FPCGDataTypeBaseId>& GetPainterFactoryTypes()
	{
		static const TSet<FPCGDataTypeBaseId> Types = {
			FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId()
		};
		return Types;
	}
}

EPCGUtilsDynMeshPainterColorChannel PCGUtilsDynMeshPainters::ResolveValueToColor(
	const FPCGUtilsDynMeshPainterValue& Value,
	EPCGUtilsDynMeshPainterColorChannel RequestedChannels,
	FVector4f& InOutColor)
{
	EPCGUtilsDynMeshPainterColorChannel WrittenChannels = RequestedChannels;
	if (Value.Type == EPCGUtilsDynMeshPainterValueType::Color)
	{
		WrittenChannels &= Value.ColorChannels;
	}

	const uint8 WrittenMask = static_cast<uint8>(WrittenChannels);
	for (int32 Channel = 0; Channel < 4; ++Channel)
	{
		if ((WrittenMask & (1 << Channel)) != 0)
		{
			InOutColor[Channel] = Value.Type == EPCGUtilsDynMeshPainterValueType::Scalar
				? Value.Scalar : Value.Color[Channel];
		}
	}
	return WrittenChannels;
}

bool PCGUtilsDynMeshPainterFactories::GetSinglePainter(
	FPCGContext* Context,
	FName PinLabel,
	const UPCGUtilsDynMeshPainterFactoryData*& OutPainter,
	bool bRequired)
{
	check(Context);
	OutPainter = nullptr;
	if (Context->InputData.GetInputsByPin(PinLabel).IsEmpty())
	{
		if (bRequired)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("MissingPainter", "Missing required Painter input on pin '{0}'."),
				FText::FromName(PinLabel)), Context);
		}
		return !bRequired;
	}

	TArray<TObjectPtr<const UPCGUtilsDynMeshPainterFactoryData>> Painters;
	if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PinLabel, Painters, PCGUtilsDynMeshFactories::GetPainterFactoryTypes(), false))
	{
		return false;
	}
	if (Painters.Num() != 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("OnePainter", "Pin '{0}' accepts exactly one Painter."),
			FText::FromName(PinLabel)), Context);
		return false;
	}

	OutPainter = Painters[0];
	return true;
}

#undef LOCTEXT_NAMESPACE
