// Copyright Max Harris

#include "Elements/Selections/PCGGeometryCollectionSelectByAttribute.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGGeometryCollectionData.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCSelectByAttribute"

namespace
{
	constexpr int32 PreconfiguredByNumericAttribute = 0;
	constexpr int32 PreconfiguredByBoolAttribute = 1;

	/** Reads both operands for every bone and keeps the pieces Passes accepts. Type is the shorthand of the operand type. */
	template <typename TShorthand, typename TValue, typename TPasses>
	bool CompareGCBoneAttribute(const FPCGUtilsGeometryCollectionSelectionEvaluationContext& EvaluationContext,
		const FPCGAttributePropertyInputSelector& OperandA, const TShorthand& OperandB, const TPasses& Passes,
		TArray<int32>& OutPieces, FText& OutError)
	{
		const FText Bone = LOCTEXT("Bone", "bone");
		const FText Bones = LOCTEXT("Bones", "bones");
		const int32 NumBones = EvaluationContext.NumTransforms();

		// Operand A is the same read as an Operand B in Attribute mode, so it goes through the same reader.
		TShorthand A;
		A.Input = EPCGUtilsPointInputValueType::Attribute;
		A.Attribute = OperandA;
		TPCGUtilsPointValues<TValue> ValuesA;
		TPCGUtilsPointValues<TValue> ValuesB;
		if (!A.TryReadElements(&EvaluationContext.CollectionData, NumBones, ValuesA, OutError, Bone, Bones, LOCTEXT("OperandA", "Operand A"))
			|| !OperandB.TryReadElements(&EvaluationContext.CollectionData, NumBones, ValuesB, OutError, Bone, Bones, LOCTEXT("OperandB", "Operand B")))
		{
			return false;
		}

		PCGUtilsGeometryCollectionHierarchy::GatherPieces(EvaluationContext.Collection, OutPieces);
		OutPieces.RemoveAll([&](int32 Piece) { return !Passes(ValuesA.Get(Piece), ValuesB.Get(Piece)); });
		return true;
	}
}

bool UPCGGeometryCollectionSelectByAttributeFactoryData::Evaluate(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FPCGContext* InContext, FDataflowTransformSelection& OutSelection) const
{
	OutSelection.InitializeFromCollection(InEvaluationContext.Collection, false);

	const FText Title = Type == EPCGGeometryCollectionAttributeCompareType::Boolean
		? LOCTEXT("BoolTitle", "GC | Select | By Bool Attribute") : LOCTEXT("NumericTitle", "GC | Select | By Numeric Attribute");
	TArray<int32> Pieces;
	FText Error;
	bool bRead = false;
	if (OperandA.GetSelection() == EPCGAttributePropertySelection::Attribute && OperandA.GetAttributeName().IsNone())
	{
		Error = LOCTEXT("NoOperandA", "Operand A: no attribute name is set; name the attribute to test.");
	}
	else if (Type == EPCGGeometryCollectionAttributeCompareType::Boolean)
	{
		const bool bWantEqual = BooleanComparison == EPCGGeometryCollectionBooleanComparison::Equal;
		bRead = CompareGCBoneAttribute<FPCGUtilsPointShorthandBoolean, bool>(InEvaluationContext, OperandA, BooleanOperandB,
			[bWantEqual](bool A, bool B) { return (A == B) == bWantEqual; }, Pieces, Error);
	}
	else
	{
		bRead = CompareGCBoneAttribute<FPCGUtilsPointShorthandDouble, double>(InEvaluationContext, OperandA, OperandB,
			[this](double A, double B) { return PCGUtilsComparison::Compare(A, B, Tolerance, Comparison); }, Pieces, Error);
	}
	if (!bRead)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ReadFailed", "{0}: {1}"), Title, Error), InContext);
		return false;
	}

	OutSelection.SetFromArray(Pieces);
	return true;
}

void UPCGGeometryCollectionSelectByAttributeFactoryData::ApplyInversion(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FDataflowTransformSelection& InOutSelection) const
{
	// Only pieces are tested, so the complement is the unselected pieces rather than every other bone.
	const TSet<int32> Selected(InOutSelection.AsArrayValidated(InEvaluationContext.Collection));
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(InEvaluationContext.Collection, Pieces);
	Pieces.RemoveAll([&Selected](int32 Bone) { return Selected.Contains(Bone); });
	InOutSelection.InitializeFromCollection(InEvaluationContext.Collection, false);
	InOutSelection.SetFromArray(Pieces);
}

void UPCGGeometryCollectionSelectByAttributeFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 LocalType = static_cast<uint8>(Type);
		FString LocalA = OperandA.ToString();
		uint8 LocalComparison = static_cast<uint8>(Comparison);
		uint8 LocalInputB = static_cast<uint8>(OperandB.Input);
		double LocalConstantB = OperandB.Constant;
		FString LocalB = OperandB.Attribute.ToString();
		double LocalTolerance = Tolerance;
		uint8 LocalBooleanComparison = static_cast<uint8>(BooleanComparison);
		uint8 LocalBooleanInputB = static_cast<uint8>(BooleanOperandB.Input);
		bool bLocalBooleanConstantB = BooleanOperandB.Constant;
		FString LocalBooleanB = BooleanOperandB.Attribute.ToString();
		Ar << LocalType << LocalA << LocalComparison << LocalInputB << LocalConstantB << LocalB << LocalTolerance
			<< LocalBooleanComparison << LocalBooleanInputB << bLocalBooleanConstantB << LocalBooleanB;
	}
}

UPCGGeometryCollectionSelectByAttributeSettings::UPCGGeometryCollectionSelectByAttributeSettings()
{
	// The engine default is @Last, which names no attribute in particular.
	OperandA.SetAttributeName(NAME_None);
}

#if WITH_EDITOR
FText UPCGGeometryCollectionSelectByAttributeSettings::GetUndecoratedNodeTitle() const
{
	return Type == EPCGGeometryCollectionAttributeCompareType::Boolean
		? LOCTEXT("BoolTitle", "GC | Select | By Bool Attribute") : LOCTEXT("NumericTitle", "GC | Select | By Numeric Attribute");
}

FText UPCGGeometryCollectionSelectByAttributeSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects GC pieces by comparing one of their attributes with a constant or another attribute. Reads any Bones "
		"attribute: one a fracture wrote under Bone Attributes, or one added with the stock attribute nodes. Only pieces "
		"are tested.");
}

FString UPCGGeometryCollectionSelectByAttributeSettings::GetAdditionalTitleInformation() const
{
	const FString A = OperandA.ToString();
	if (Type == EPCGGeometryCollectionAttributeCompareType::Boolean)
	{
		return FString::Printf(TEXT("%s %s %s"), *A,
			BooleanComparison == EPCGGeometryCollectionBooleanComparison::Equal ? TEXT("==") : TEXT("!="),
			BooleanOperandB.IsAttribute() ? *BooleanOperandB.Attribute.ToString() : (BooleanOperandB.Constant ? TEXT("true") : TEXT("false")));
	}
	const FString B = OperandB.IsAttribute() ? OperandB.Attribute.ToString() : FString::SanitizeFloat(OperandB.Constant, 0);
	return FString::Printf(TEXT("%s %s %s"), *A, PCGUtilsComparison::GetOperator(Comparison), *B);
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGGeometryCollectionSelectByAttributeSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		FPCGPreConfiguredSettingsInfo(PreconfiguredByNumericAttribute, LOCTEXT("NumericTitle", "GC | Select | By Numeric Attribute")),
		FPCGPreConfiguredSettingsInfo(PreconfiguredByBoolAttribute, LOCTEXT("BoolTitle", "GC | Select | By Bool Attribute")),
	});
}

void UPCGGeometryCollectionSelectByAttributeSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	switch (PreconfiguredInfo.PreconfiguredIndex)
	{
	case PreconfiguredByNumericAttribute: Type = EPCGGeometryCollectionAttributeCompareType::Numeric; break;
	case PreconfiguredByBoolAttribute: Type = EPCGGeometryCollectionAttributeCompareType::Boolean; break;
	default:
		ensureMsgf(false, TEXT("Unknown GC Select By Attribute preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
		break;
	}
}
#endif

FName UPCGGeometryCollectionSelectByAttributeSettings::GetMainOutputPin() const
{
	return PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGGeometryCollectionSelectByAttributeSettings::GetFactoryTypeId() const
{
	return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
}

UPCGUtilsGeometryCollectionFactoryData* UPCGGeometryCollectionSelectByAttributeSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	auto* Factory = InFactory ? Cast<UPCGGeometryCollectionSelectByAttributeFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGGeometryCollectionSelectByAttributeFactoryData>(InContext);
	if (!Factory) { return nullptr; }
	Factory->Priority = Priority;
	Factory->Type = Type;
	Factory->OperandA = OperandA;
	Factory->Comparison = Comparison;
	Factory->OperandB = OperandB;
	Factory->Tolerance = Tolerance;
	Factory->BooleanComparison = BooleanComparison;
	Factory->BooleanOperandB = BooleanOperandB;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
