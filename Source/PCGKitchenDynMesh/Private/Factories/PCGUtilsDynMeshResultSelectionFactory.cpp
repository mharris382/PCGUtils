// Copyright Max Harris

#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"

#include "Algo/AllOf.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Conversion/PCGDynMeshBoundSelectorToPoints.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshResultSelectionFactory"

PCG_DEFINE_TYPE_INFO(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo, UPCGDynMeshResultSelectionFactoryData)

bool FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType,
	const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const
{
	if (OutputType.IsSameType(EPCGDataType::Point))
	{
		if (OptionalOutConversionSettings) { *OptionalOutConversionSettings = UPCGDynMeshBoundSelectorToPointsSettings::StaticClass(); }
		return true;
	}
	return Super::SupportsConversionTo(ThisType, OutputType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage);
}

bool UPCGDynMeshBoundSelectionFactoryData::SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const
{
	return Inner && Inner->SupportsDomain(Domain);
}

bool UPCGDynMeshBoundSelectionFactoryData::SupportsSelectionDomain(UE::Geometry::EGeometryElementType ElementType) const
{
	return Inner && Inner->SupportsSelectionDomain(ElementType);
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshBoundSelectionFactoryData::CreateOperationWithContextInternal(FPCGContext* InContext) const
{
	// The rule's whole operation, its own Selection Domain and Invert included. This Selector keeps Invert off and
	// Selection Domain Auto, so CreateOperation adds nothing around it: the consumer gets exactly the rule.
	return Inner ? Inner->CreateOperation(InContext) : nullptr;
}

void UPCGDynMeshBoundSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}
	uint32 InnerCrc = Inner ? Inner->GetOrComputeCrc(true).GetValue() : 0;
	Ar << InnerCrc;
	// Targets by identity (their UID-based Crc), never their full Crc: that would hash the whole mesh.
	for (const UPCGData* Target : BoundTargets)
	{
		uint32 TargetCrc = Target ? Target->GetOrComputeCrc(false).GetValue() : 0;
		Ar << TargetCrc;
	}
}

namespace PCGUtilsDynMeshBoundSelectors
{
	bool IsBound(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		return Selector && (Selector->IsA<UPCGDynMeshBoundSelectionFactoryData>() || Selector->IsA<UPCGDynMeshResultSelectionFactoryData>());
	}

	const UPCGData* NormalizeTarget(const UPCGData* Target)
	{
		if (const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Target))
		{
			return Selection->GetSourceMeshData();
		}
		if (Target && (Target->IsA<UPCGDynamicMeshData>() || Target->IsA<UPCGUtilsDynMeshBuilderFactoryData>()))
		{
			return Target;
		}
		return nullptr;
	}

	TOptional<UE::Geometry::EGeometryElementType> GetOwnElementType(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		using UE::Geometry::EGeometryElementType;
		const UPCGUtilsDynMeshSelectionFactoryData* Rule = Unwrap(Selector);
		if (!Rule) { return {}; }

		EGeometryElementType Fixed;
		if (Rule->GetFixedElementType(Fixed)) { return Fixed; }
		if (const UPCGDynMeshRegionLayerSelectionFactoryData* Region = Cast<UPCGDynMeshRegionLayerSelectionFactoryData>(Rule))
		{
			return Region->GetNaturalElementType();
		}
		if (const UPCGUtilsDynMeshDomainSelectionFactoryData* Domain = Cast<UPCGUtilsDynMeshDomainSelectionFactoryData>(Rule))
		{
			return Domain->GetNativeElementType();
		}
		if (const UPCGUtilsDynMeshLiteralSelectionFactoryData* Literal = Cast<UPCGUtilsDynMeshLiteralSelectionFactoryData>(Rule))
		{
			if (Literal->SelectionData) { return Literal->SelectionData->GetSelection().ElementType; }
			return {};
		}

		TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Children;
		Rule->GetChildSelectors(Children);
		TOptional<EGeometryElementType> Result;
		bool bAnyUnset = Children.IsEmpty();
		for (const UPCGUtilsDynMeshSelectionFactoryData* Child : Children)
		{
			const TOptional<EGeometryElementType> Type = GetOwnElementType(Child);
			if (!Type) { bAnyUnset = true; }
			else if (*Type == EGeometryElementType::Face) { return Type; }
			else if (!Result) { Result = Type; }
			else if (*Result != *Type) { Result = EGeometryElementType::Vertex; }
		}
		return bAnyUnset ? TOptional<EGeometryElementType>() : Result;
	}

	TArray<const UPCGData*> GetBoundTargets(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		TArray<const UPCGData*> Result;
		auto AddAll = [&Result](const TArray<TObjectPtr<const UPCGData>>& Targets)
		{
			for (const UPCGData* Target : Targets)
			{
				if (const UPCGData* Normalized = NormalizeTarget(Target)) { Result.AddUnique(Normalized); }
			}
		};
		if (const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(Selector))
		{
			AddAll(Bound->BoundTargets);
		}
		else if (const UPCGDynMeshResultSelectionFactoryData* ResultSelector = Cast<UPCGDynMeshResultSelectionFactoryData>(Selector))
		{
			AddAll(ResultSelector->BoundTargets);
		}
		return Result;
	}

	const UPCGUtilsDynMeshSelectionFactoryData* Unwrap(const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		for (int32 Depth = 0; Depth < 64; ++Depth)
		{
			const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(Selector);
			if (!Bound || !Bound->Inner) { break; }
			Selector = Bound->Inner;
		}
		return Selector;
	}

	FString DescribeTarget(const UPCGData* Target)
	{
		if (const UPCGDynamicMeshData* Mesh = Cast<UPCGDynamicMeshData>(Target))
		{
			const FPCGUtilsDynMeshIdentityNames Names;
			const UDynamicMesh* Dynamic = Mesh->GetDynamicMesh();
			return FString::Printf(TEXT("DynMesh %lld (operation %d, %d triangles, data %u)"),
				PCGUtilsDynMeshIdentity::GetMeshID(*Mesh, Names.MeshIDAttributeName),
				PCGUtilsDynMeshIdentity::GetOperationCount(*Mesh, Names.OperationCountAttributeName),
				Dynamic ? Dynamic->GetMeshRef().TriangleCount() : 0, Mesh->GetUniqueID());
		}
		if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Target))
		{
			TArray<FString> Parts;
			for (int32 Depth = 0; Builder && Depth < 64; ++Depth)
			{
				const UPCGUtilsDynMeshProcessBuilderFactoryData* Process = Cast<UPCGUtilsDynMeshProcessBuilderFactoryData>(Builder);
				if (!Process)
				{
					Parts.Insert(Builder->GetClass()->GetName(), 0);
					break;
				}
#if WITH_EDITOR
				Parts.Insert(Process->ProcessLabel.IsNone() ? FString(TEXT("Process")) : Process->ProcessLabel.ToString(), 0);
#else
				Parts.Insert(TEXT("Process"), 0);
#endif
				Builder = Process->ChildBuilder;
			}
			return FString::Printf(TEXT("Builder (%s, data %u)"), *FString::Join(Parts, TEXT(" -> ")), Target->GetUniqueID());
		}
		return Target ? Target->GetClass()->GetName() : FString(TEXT("nothing"));
	}

	FString DescribeTargets(TConstArrayView<const UPCGData*> Targets)
	{
		TArray<FString> Parts;
		for (const UPCGData* Target : Targets) { Parts.Add(DescribeTarget(Target)); }
		return Parts.IsEmpty() ? FString(TEXT("nothing")) : FString::Join(Parts, TEXT("; "));
	}

	UPCGDynMeshBoundSelectionFactoryData* Bind(FPCGContext* Context, const UPCGUtilsDynMeshSelectionFactoryData* Rule,
		TConstArrayView<const UPCGData*> Targets, const FString& BoundBy)
	{
		Rule = Unwrap(Rule);
		if (!Rule) { return nullptr; }
		UPCGDynMeshBoundSelectionFactoryData* Bound = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshBoundSelectionFactoryData>(Context);
		Bound->Inner = Rule;
		// The rule's priority, so AND / OR order it exactly as they order the rule. Invert and Selection Domain stay at
		// their defaults here: the rule applies its own.
		Bound->Priority = Rule->Priority;
		for (const UPCGData* Target : Targets)
		{
			if (const UPCGData* Normalized = NormalizeTarget(Target)) { Bound->BoundTargets.AddUnique(Normalized); }
		}
		Bound->BoundBy = BoundBy;
		return Bound;
	}

	TArray<FInput> GatherInputs(const FPCGContext* Context, FName PinLabel)
	{
		TArray<FInput> Result;
		if (!Context) { return Result; }
		const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PinLabel);
		for (int32 Index = 0; Index < Inputs.Num(); ++Index)
		{
			if (const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Inputs[Index].Data))
			{
				Result.Add({ Selector, Index });
			}
		}
		return Result;
	}

	UPCGUtilsDynMeshSelectionFactoryData* BindComposition(FPCGContext* Context, UPCGUtilsDynMeshSelectionFactoryData* Composed,
		TConstArrayView<FInput> Inputs, FName PinLabel, const FString& NodeName)
	{
		if (!Composed) { return nullptr; }
		const FInput* First = nullptr;
		TArray<const UPCGData*> FirstTargets;
		for (const FInput& Input : Inputs)
		{
			if (!IsBound(Input.Selector)) { continue; }
			TArray<const UPCGData*> Targets = GetBoundTargets(Input.Selector);
			if (!First)
			{
				First = &Input;
				FirstTargets = MoveTemp(Targets);
				continue;
			}
			const bool bSame = Targets.Num() == FirstTargets.Num() &&
				Algo::AllOf(Targets, [&FirstTargets](const UPCGData* Target) { return FirstTargets.Contains(Target); });
			if (!bSame)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BoundInputsDiffer",
					"{0}: bound Selectors on pin '{1}' are bound to different meshes. Input {2} is bound to {3}; input {4} is bound to {5}. "
					"Bind them to the same mesh, or wire one of them in as a rule (unbound) Selector."),
					FText::FromString(NodeName), FText::FromName(PinLabel), FText::AsNumber(First->Index),
					FText::FromString(DescribeTargets(FirstTargets)), FText::AsNumber(Input.Index), FText::FromString(DescribeTargets(Targets))),
					Context);
				return nullptr;
			}
		}
		if (!First)
		{
			return Composed;
		}
		// The caller prepares what it returns; the composed rule inside is prepared here, once.
		if (!Composed->Prepare(Context))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ComposedPrepareFailed", "{0}: the combined Selector could not be prepared."),
				FText::FromString(NodeName)), Context);
			return nullptr;
		}
		return Bind(Context, Composed, FirstTargets, NodeName);
	}

	bool AnyIncidentEdgeIsBound(const UPCGSettings* Settings, TConstArrayView<FName> InputPins)
	{
		const UPCGNode* Node = Settings ? Cast<UPCGNode>(Settings->GetOuter()) : nullptr;
		if (!Node) { return false; }
		const FPCGDataTypeIdentifier BoundType(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
		PCGSettingsHelpers::FPinTypeScopeHelper PinTypes;
		for (const FName Label : InputPins)
		{
			const UPCGPin* Pin = Node->GetInputPin(Label);
			if (!Pin) { continue; }
			for (const UPCGEdge* Edge : Pin->Edges)
			{
				const UPCGPin* Other = Edge ? Edge->GetOtherPin(Pin) : nullptr;
				if (!Other) { continue; }
				const FPCGDataTypeIdentifier Type = PinTypes.GetCurrentPinTypeID(Other);
				if (Type.IsValid() && !Type.IsComposition() && Type.IsChildOf(BoundType)) { return true; }
			}
		}
		return false;
	}
}

const UE::Geometry::FDynamicMeshPolygroupAttribute* PCGUtilsDynMeshRegionLayers::FindLayer(
	const UE::Geometry::FDynamicMesh3& Mesh, FName Name)
{
	if (Name.IsNone() || !Mesh.HasAttributes()) { return nullptr; }
	for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
	{
		const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
		if (Layer->GetName() == Name) { return Layer; }
	}
	return nullptr;
}

UE::Geometry::FDynamicMeshPolygroupAttribute* PCGUtilsDynMeshRegionLayers::FindOrAddLayer(
	UE::Geometry::FDynamicMesh3& Mesh, FName Name)
{
	if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
	for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
	{
		UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
		if (Layer->GetName() == Name) { return Layer; }
	}
	const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
	Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
	UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
	Layer->SetName(Name);
	for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, 0); }
	return Layer;
}

namespace
{
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FIndex2i;
	using UE::Geometry::FIndex3i;

	/** Boolean: which surface a face came from. A rim edge is one with a different origin either side. */
	int32 RegionLayerBooleanOrigin(int32 Value)
	{
		switch (Value)
		{
		case PCGUtilsDynMeshBooleanLayerValues::Operand: return 1;
		case PCGUtilsDynMeshBooleanLayerValues::HoleFill: return 2;
		case PCGUtilsDynMeshBooleanLayerValues::NewGroup: return 3;
		default: return 0; // InA: untouched, open cut face, split face.
		}
	}

	bool RegionLayerBooleanEffected(int32 Value)
	{
		return Value == PCGUtilsDynMeshBooleanLayerValues::Operand || Value == PCGUtilsDynMeshBooleanLayerValues::HoleFill ||
			Value == PCGUtilsDynMeshBooleanLayerValues::NewGroup || Value == PCGUtilsDynMeshBooleanLayerValues::SplitFace;
	}

	class FRegionLayerSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FRegionLayerSelectionOperation(const UPCGDynMeshRegionLayerSelectionFactoryData& Data)
			: LayerName(Data.GroupLayerName), Category(Data.Category), bIncludeAdjacentVertices(Data.bIncludeAdjacentVertices),
			  bUseRule(Data.bUseRule), Rule(Data.Rule)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InContext)) { return false; }
			// A mesh without the layer is an empty match, as for the topology Result Selector.
			Selected = bUseRule
				? Rule.Evaluate(InContext.Mesh, PCGUtilsDynMeshRegionLayers::FindLayer(InContext.Mesh, LayerName), InContext.Domain.ElementType)
				: PCGUtilsDynMeshRegionLayers::EvaluateCategory(InContext.Mesh, LayerName, Category, InContext.Domain.ElementType, bIncludeAdjacentVertices);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override { return Selected.Contains(ElementID); }

	private:
		FName LayerName;
		EPCGUtilsDynMeshRegionLayerCategory Category;
		bool bIncludeAdjacentVertices = false;
		bool bUseRule = false;
		FPCGUtilsDynMeshLayerRule Rule;
		TSet<int32> Selected;
	};
}

TSet<int32> PCGUtilsDynMeshRegionLayers::EvaluateCategory(const FDynamicMesh3& Mesh, FName LayerName,
	EPCGUtilsDynMeshRegionLayerCategory Category, UE::Geometry::EGeometryElementType ElementType, bool bIncludeAdjacentVertices)
{
	using UE::Geometry::EGeometryElementType;
	TSet<int32> Result;
	const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = FindLayer(Mesh, LayerName);
	if (!Layer) { return Result; }
	auto Value = [Layer](int32 TriangleID) { return Layer->GetValue(TriangleID); };

	const bool bPlanarCut = Category == EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline ||
		Category == EPCGUtilsDynMeshRegionLayerCategory::PlanarCutCap;

	// The boundary edges of the category: Planar Cut's outline, Boolean's rim. Read from the faces either side.
	auto IsBoundaryEdge = [&](int32 EdgeID)
	{
		const FIndex2i T = Mesh.GetEdgeT(EdgeID);
		if (T.B == FDynamicMesh3::InvalidID)
		{
			// An open edge counts only on a face the operation marked as having a cut left open.
			return bPlanarCut ? Value(T.A) == PCGUtilsDynMeshPlanarCutLayerValues::OpenCutFace
				: Value(T.A) == PCGUtilsDynMeshBooleanLayerValues::OpenCutFace;
		}
		if (bPlanarCut)
		{
			// Exactly one side is cap: a cap face's corners all lie on the plane, so this edge does too.
			return (Value(T.A) == PCGUtilsDynMeshPlanarCutLayerValues::Cap) != (Value(T.B) == PCGUtilsDynMeshPlanarCutLayerValues::Cap);
		}
		return RegionLayerBooleanOrigin(Value(T.A)) != RegionLayerBooleanOrigin(Value(T.B));
	};

	TArray<int32> BoundaryEdges;
	if (Category != EPCGUtilsDynMeshRegionLayerCategory::PlanarCutCap)
	{
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			if (IsBoundaryEdge(EdgeID)) { BoundaryEdges.Add(EdgeID); }
		}
	}

	if (Category == EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline || Category == EPCGUtilsDynMeshRegionLayerCategory::BooleanRim)
	{
		for (const int32 EdgeID : BoundaryEdges)
		{
			const FIndex2i V = Mesh.GetEdgeV(EdgeID);
			const FIndex2i T = Mesh.GetEdgeT(EdgeID);
			switch (ElementType)
			{
			case EGeometryElementType::Edge:
				Result.Add(EdgeID);
				break;
			case EGeometryElementType::Vertex:
				Result.Add(V.A);
				Result.Add(V.B);
				if (bIncludeAdjacentVertices && Category == EPCGUtilsDynMeshRegionLayerCategory::BooleanRim)
				{
					for (const int32 TriangleID : { T.A, T.B })
					{
						if (!Mesh.IsTriangle(TriangleID)) { continue; }
						const FIndex3i Corners = Mesh.GetTriangle(TriangleID);
						Result.Add(Corners.A); Result.Add(Corners.B); Result.Add(Corners.C);
					}
				}
				break;
			default:
				if (Mesh.IsTriangle(T.A)) { Result.Add(T.A); }
				if (Mesh.IsTriangle(T.B)) { Result.Add(T.B); }
				break;
			}
		}
		return Result;
	}

	// Face categories: Planar Cut's cap, Boolean's Effected (which also takes in the rim's edges and vertices).
	for (const int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const bool bMember = bPlanarCut ? Value(TriangleID) == PCGUtilsDynMeshPlanarCutLayerValues::Cap
			: RegionLayerBooleanEffected(Value(TriangleID));
		if (!bMember) { continue; }
		switch (ElementType)
		{
		case EGeometryElementType::Edge:
		{
			const FIndex3i Edges = Mesh.GetTriEdges(TriangleID);
			Result.Add(Edges.A); Result.Add(Edges.B); Result.Add(Edges.C);
			break;
		}
		case EGeometryElementType::Vertex:
		{
			const FIndex3i Corners = Mesh.GetTriangle(TriangleID);
			Result.Add(Corners.A); Result.Add(Corners.B); Result.Add(Corners.C);
			break;
		}
		default:
			Result.Add(TriangleID);
			break;
		}
	}
	if (Category == EPCGUtilsDynMeshRegionLayerCategory::BooleanEffected && ElementType != EGeometryElementType::Face)
	{
		for (const int32 EdgeID : BoundaryEdges)
		{
			if (ElementType == EGeometryElementType::Edge) { Result.Add(EdgeID); continue; }
			const FIndex2i V = Mesh.GetEdgeV(EdgeID);
			Result.Add(V.A);
			Result.Add(V.B);
		}
	}
	return Result;
}

void PCGUtilsDynMeshRegionLayers::EmitSelectors(FPCGContext* Context, FName SelectorPin, FName LayerName, bool bOnlyBuilderTargets,
	TConstArrayView<FOutput> Outputs)
{
	if (!Context) { return; }
	TArray<const UPCGData*> Targets;
	TSet<FString> TargetTags;
	for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
	{
		if (!Output.Data || Output.Pin == SelectorPin) { continue; }
		const bool bBuilder = Output.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>();
		const bool bMesh = Output.Data->IsA<UPCGDynamicMeshData>() || Output.Data->IsA<UPCGDynamicMeshSelectionData>();
		if (bBuilder || (bMesh && !bOnlyBuilderTargets))
		{
			Targets.Add(Output.Data);
			TargetTags.Append(Output.Tags);
		}
	}
	if (Targets.IsEmpty()) { return; }
	for (const FOutput& Category : Outputs)
	{
		if (!Category.bEnabled) { continue; }
		UPCGDynMeshRegionLayerSelectionFactoryData* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshRegionLayerSelectionFactoryData>(Context);
		Selector->GroupLayerName = LayerName;
		Selector->GroupIDs.Reset();
		Selector->bAllowMissingNamedLayer = true;
		Selector->Category = Category.Category;
		Selector->bIncludeAdjacentVertices = Category.bIncludeAdjacentVertices;
		Selector->bUseRule = Category.bUseRule;
		Selector->Rule = Category.Rule;
		// Display only (inspection): never selects and is not part of the cache identity.
		for (const UPCGData* Target : Targets) { Selector->BoundTargets.Add(Target); }
		FPCGTaggedData& Emitted = Context->OutputData.TaggedData.Emplace_GetRef();
		Emitted.Data = Selector;
		Emitted.Pin = SelectorPin;
		Emitted.Tags = TargetTags;
		if (!Category.Tag.IsNone()) { Emitted.Tags.Add(Category.Tag.ToString()); }
	}
}

void PCGUtilsDynMeshRegionLayers::AppendNamedOutputPins(TArray<FPCGPinProperties>& Pins, TConstArrayView<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared)
{
	Pins.RemoveAll([&Declared](const FPCGPinProperties& Pin)
	{
		return Declared.ContainsByPredicate([&Pin](const FPCGUtilsDynMeshSelectorOutputDeclaration& Output) { return Output.PinLabel == Pin.Label; });
	});
	for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared)
	{
		if (!Output.IsEnabled()) { continue; }
		Pins.Emplace(Output.PinLabel, FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true,
			/*bAllowMultipleData=*/true, Output.Tooltip);
	}
}

void PCGUtilsDynMeshRegionLayers::EmitNamedOutputs(FPCGContext* Context, TConstArrayView<FPCGUtilsDynMeshSelectorOutputDeclaration> Enabled,
	FName LayerName, const FString& SourceNode)
{
	if (!Context || Enabled.IsEmpty()) { return; }

	// Bound to every main result the node emitted: realised meshes, selections and Builders. A result the operation
	// did not run on (a passthrough) has no layer, so the Selector selects nothing there.
	TArray<const UPCGData*> Targets;
	for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
	{
		if (!Output.Data) { continue; }
		if (Output.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>() || Output.Data->IsA<UPCGDynamicMeshData>() ||
			Output.Data->IsA<UPCGDynamicMeshSelectionData>())
		{
			Targets.Add(Output.Data);
		}
	}

	for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Enabled)
	{
		if (!Output.IsEnabled()) { continue; }
		UPCGDynMeshRegionLayerSelectionFactoryData* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshRegionLayerSelectionFactoryData>(Context);
		Selector->GroupLayerName = LayerName;
		Selector->GroupIDs.Reset();
		Selector->bAllowMissingNamedLayer = true;
		Selector->bUseRule = true;
		Selector->Rule = Output.Rule;
		Selector->SourceNode = SourceNode;
		Selector->OutputLabel = Output.PinLabel;
		// A domain chosen on the output's row fixes the Selector to that element type; Auto leaves it to the consumer, so
		// the rule is read in the consumer's type as before.
		if (Output.Settings) { Selector->SelectionDomain = Output.Settings->Domain; }
		for (const UPCGData* Target : Targets) { Selector->BoundTargets.Add(Target); }
		FPCGTaggedData& Emitted = Context->OutputData.TaggedData.Emplace_GetRef();
		Emitted.Data = Selector;
		Emitted.Pin = Output.PinLabel;
		// Only the output's own tag: the pin already says which output it is, and mesh tags would make one wire's
		// Selectors look like several datasets to Filter Data By Tag.
		if (!Output.GetTag().IsNone()) { Emitted.Tags.Add(Output.GetTag().ToString()); }
	}
}

UE::Geometry::EGeometryElementType UPCGDynMeshRegionLayerSelectionFactoryData::GetNativeElementTypeForDomainInternal(
	const FPCGUtilsDynMeshSelectionDomain& RequestedDomain) const
{
	// Every domain is read from the layer directly: converting faces to edges would select the cap's inside edges.
	return SupportsNativeElementTypeInternal(RequestedDomain.ElementType) ? RequestedDomain.ElementType
		: UE::Geometry::EGeometryElementType::Face;
}

bool UPCGDynMeshRegionLayerSelectionFactoryData::SupportsNativeElementTypeInternal(UE::Geometry::EGeometryElementType ElementType) const
{
	return ElementType == UE::Geometry::EGeometryElementType::Vertex || ElementType == UE::Geometry::EGeometryElementType::Edge ||
		ElementType == UE::Geometry::EGeometryElementType::Face;
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshRegionLayerSelectionFactoryData::CreateNativeOperationInternal() const
{
	return MakeShared<FRegionLayerSelectionOperation>(*this);
}

void UPCGDynMeshRegionLayerSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 CategoryValue = static_cast<uint8>(Category);
		uint8 Adjacent = bIncludeAdjacentVertices ? 1 : 0;
		Ar << CategoryValue << Adjacent;
		if (bUseRule)
		{
			Rule.AddToCrc(Ar);
		}
	}
}

UE::Geometry::EGeometryElementType UPCGDynMeshRegionLayerSelectionFactoryData::GetNaturalElementType() const
{
	if (bUseRule) { return Rule.GetNaturalElementType(); }
	return Category == EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline || Category == EPCGUtilsDynMeshRegionLayerCategory::BooleanRim
		? UE::Geometry::EGeometryElementType::Edge : UE::Geometry::EGeometryElementType::Face;
}

#undef LOCTEXT_NAMESPACE
