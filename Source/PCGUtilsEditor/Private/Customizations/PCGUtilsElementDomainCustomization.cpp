// Copyright Max Harris

#include "Customizations/PCGUtilsElementDomainCustomization.h"

#include "DetailWidgetRow.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "IDetailChildrenBuilder.h"
#include "PCGUtilsEditorStyle.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Styling/ISlateStyle.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PCGUtilsElementDomain"

namespace PCGUtilsElementDomain
{
	namespace
	{
		const FName AutomaticDomainKey(TEXT("AutomaticDomain"));
		const FName AutomaticDomainTooltipKey(TEXT("AutomaticDomainTooltip"));
		const FName HideAutomaticDomainButtonKey(TEXT("HideAutomaticDomainButton"));
		const TCHAR* AutomaticValueName = TEXT("Auto");

		/** What the drawer's buttons share: the property and the enumerator name each button stores. */
		struct FDrawerState
		{
			TSharedPtr<IPropertyHandle> Handle;
			/** Enumerator names by EDomain; empty when the enum has no such value. */
			FString DomainNames[3];
			bool bEnumHasAutomatic = false;
			FDrawerOptions Options;

			FString GetValueName() const
			{
				FString Value;
				// Several nodes with different values (or an invalid handle) leave it empty: nothing is drawn selected.
				if (!Handle.IsValid() || Handle->GetValueAsFormattedString(Value) != FPropertyAccess::Success)
				{
					Value.Reset();
				}
				return Value;
			}

			bool IsAutomatic() const
			{
				return bEnumHasAutomatic && GetValueName() == AutomaticValueName;
			}

			/** The button is drawn selected: its value is stored, or Auto is stored and stands for it. */
			bool IsDomainShown(const EDomain Domain) const
			{
				const FString Value = GetValueName();
				if (!Value.IsEmpty() && Value == DomainNames[static_cast<int32>(Domain)])
				{
					return true;
				}
				return bEnumHasAutomatic && Value == AutomaticValueName &&
					Options.AutomaticDomain.IsSet() && Options.AutomaticDomain.GetValue() == Domain;
			}

			void SetDomain(const EDomain Domain) const
			{
				if (!Handle.IsValid())
				{
					return;
				}
				// With the Auto button hidden, the domain Auto stands for is stored as Auto: the value then keeps following
				// what the selection produces, and the row does not read as changed from its default.
				const bool bStoreAutomatic = bEnumHasAutomatic && !Options.bShowAutomaticButton &&
					Options.AutomaticDomain.IsSet() && Options.AutomaticDomain.GetValue() == Domain;
				Handle->SetValueFromFormattedString(bStoreAutomatic ? FString(AutomaticValueName) : DomainNames[static_cast<int32>(Domain)]);
			}

			void SetAutomatic() const
			{
				if (Handle.IsValid() && bEnumHasAutomatic)
				{
					Handle->SetValueFromFormattedString(AutomaticValueName);
				}
			}
		};

		const UEnum* GetPropertyEnum(const TSharedRef<IPropertyHandle>& PropertyHandle)
		{
			const FProperty* Property = PropertyHandle->GetProperty();
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				return EnumProperty->GetEnum();
			}
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
			{
				return ByteProperty->Enum;
			}
			return nullptr;
		}

		FString FindEnumeratorName(const UEnum* Enum, std::initializer_list<const TCHAR*> Candidates)
		{
			for (const TCHAR* Candidate : Candidates)
			{
				if (Enum && Enum->GetIndexByNameString(Candidate) != INDEX_NONE)
				{
					return Candidate;
				}
			}
			return FString();
		}

		/**
		 * Metadata for the drawer. A class derived from the one that declares the property wins (UCLASS meta, nearest
		 * class first), so a node can describe a Selection Domain it inherits; then the property's own metadata.
		 */
		bool FindMetaData(const TSharedRef<IPropertyHandle>& PropertyHandle, const FName Key, FString& OutValue)
		{
			const FProperty* Property = PropertyHandle->GetProperty();
			const UClass* DeclaringClass = Property ? Property->GetOwnerClass() : nullptr;
			TArray<UObject*> Outers;
			PropertyHandle->GetOuterObjects(Outers);
			for (const UClass* Class = Outers.IsEmpty() || !Outers[0] ? nullptr : Outers[0]->GetClass();
				Class && Class != DeclaringClass; Class = Class->GetSuperClass())
			{
				if (Class->HasMetaData(Key))
				{
					OutValue = Class->GetMetaData(Key);
					return true;
				}
			}
			if (PropertyHandle->HasMetaData(Key))
			{
				OutValue = PropertyHandle->GetMetaData(Key);
				return true;
			}
			return false;
		}

		FText GetDomainTooltip(const EDomain Domain)
		{
			switch (Domain)
			{
			case EDomain::Vertices: return LOCTEXT("SelectVertices", "Select Mesh Vertices");
			case EDomain::Edges: return LOCTEXT("SelectEdges", "Select Mesh Edges");
			default: return LOCTEXT("SelectTriangles", "Select Mesh Triangles");
			}
		}

		FText GetDomainName(const EDomain Domain)
		{
			switch (Domain)
			{
			case EDomain::Vertices: return LOCTEXT("Vertices", "vertices");
			case EDomain::Edges: return LOCTEXT("Edges", "edges");
			default: return LOCTEXT("Triangles", "triangles");
			}
		}

		const TCHAR* GetDomainIcon(const EDomain Domain)
		{
			switch (Domain)
			{
			case EDomain::Vertices: return TEXT("PCGUtils.ActionIcon.Domain_Vertices");
			case EDomain::Edges: return TEXT("PCGUtils.ActionIcon.Domain_Edges");
			default: return TEXT("PCGUtils.ActionIcon.Domain_Triangles");
			}
		}

		TOptional<EDomain> FromElementType(const UE::Geometry::EGeometryElementType Type)
		{
			switch (Type)
			{
			case UE::Geometry::EGeometryElementType::Vertex: return EDomain::Vertices;
			case UE::Geometry::EGeometryElementType::Edge: return EDomain::Edges;
			case UE::Geometry::EGeometryElementType::Face: return EDomain::Triangles;
			default: return TOptional<EDomain>();
			}
		}
	}

	TOptional<EDomain> ParseDomain(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Equals(TEXT("Vertices"), ESearchCase::IgnoreCase) || Trimmed.Equals(TEXT("Vertex"), ESearchCase::IgnoreCase))
		{
			return EDomain::Vertices;
		}
		if (Trimmed.Equals(TEXT("Edges"), ESearchCase::IgnoreCase) || Trimmed.Equals(TEXT("Edge"), ESearchCase::IgnoreCase))
		{
			return EDomain::Edges;
		}
		if (Trimmed.Equals(TEXT("Triangles"), ESearchCase::IgnoreCase) || Trimmed.Equals(TEXT("Triangle"), ESearchCase::IgnoreCase) ||
			Trimmed.Equals(TEXT("Faces"), ESearchCase::IgnoreCase))
		{
			return EDomain::Triangles;
		}
		return TOptional<EDomain>();
	}

	FDrawerOptions OptionsFromMetaData(const TSharedRef<IPropertyHandle>& PropertyHandle)
	{
		FDrawerOptions Options;
		FString Value;
		if (FindMetaData(PropertyHandle, AutomaticDomainKey, Value))
		{
			Options.AutomaticDomain = ParseDomain(Value);
		}
		if (FindMetaData(PropertyHandle, AutomaticDomainTooltipKey, Value))
		{
			Options.AutomaticTooltip = FText::FromString(Value);
		}
		Options.bShowAutomaticButton = !FindMetaData(PropertyHandle, HideAutomaticDomainButtonKey, Value);
		return Options;
	}

	TSharedRef<SWidget> MakeDrawer(const TSharedRef<IPropertyHandle>& PropertyHandle, const FDrawerOptions& Options)
	{
		const UEnum* Enum = GetPropertyEnum(PropertyHandle);

		const TSharedRef<FDrawerState> State = MakeShared<FDrawerState>();
		State->Handle = PropertyHandle;
		State->Options = Options;
		State->DomainNames[static_cast<int32>(EDomain::Vertices)] = FindEnumeratorName(Enum, { TEXT("Vertices"), TEXT("Vertex") });
		State->DomainNames[static_cast<int32>(EDomain::Edges)] = FindEnumeratorName(Enum, { TEXT("Edges"), TEXT("Edge") });
		State->DomainNames[static_cast<int32>(EDomain::Triangles)] = FindEnumeratorName(Enum, { TEXT("Triangles"), TEXT("Triangle") });
		State->bEnumHasAutomatic = Enum && Enum->GetIndexByNameString(AutomaticValueName) != INDEX_NONE;

		const ISlateStyle& Style = FPCGUtilsEditorStyle::Get();
		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);

		for (const EDomain Domain : { EDomain::Vertices, EDomain::Edges, EDomain::Triangles })
		{
			if (State->DomainNames[static_cast<int32>(Domain)].IsEmpty())
			{
				continue; // the enum has no value for this domain
			}
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f, 2.0f)
			[
				SNew(SButton)
				.ToolTipText(GetDomainTooltip(Domain))
				.ButtonStyle(&Style, "PCGUtils.ActionIcon")
				.ContentPadding(FMargin(2.0f))
				.ButtonColorAndOpacity_Lambda([State, Domain]
				{
					return State->IsDomainShown(Domain) ? FLinearColor(0.005f, 0.005f, 0.005f, 0.8f) : FLinearColor::Transparent;
				})
				.OnClicked_Lambda([State, Domain]
				{
					State->SetDomain(Domain);
					return FReply::Handled();
				})
				[
					SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
					[
						SNew(SImage)
						.Image(Style.GetBrush(GetDomainIcon(Domain)))
						.ColorAndOpacity_Lambda([State, Domain]
						{
							return State->IsDomainShown(Domain)
								? FAppStyle::Get().GetSlateColor("Colors.AccentBlue")
								: FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f));
						})
					]
				]
			];
		}

		if (State->bEnumHasAutomatic && Options.bShowAutomaticButton)
		{
			FText Tooltip = Options.AutomaticTooltip;
			if (Tooltip.IsEmpty())
			{
				Tooltip = Options.AutomaticDomain.IsSet()
					? FText::Format(LOCTEXT("AutomaticNamedTooltip",
						"Automatic: use the element type this selection is made in ({0}), with no conversion."),
						GetDomainName(Options.AutomaticDomain.GetValue()))
					: Enum->GetToolTipTextByIndex(Enum->GetIndexByNameString(AutomaticValueName));
			}
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6.0f, 2.0f, 1.0f, 2.0f)
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "DetailsView.SectionButton")
				.ToolTipText(Tooltip)
				.IsChecked_Lambda([State]
				{
					return State->IsAutomatic() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([State](ECheckBoxState)
				{
					// A radio button: clicking it while it is on keeps it on.
					State->SetAutomatic();
				})
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text(LOCTEXT("Automatic", "Auto"))
				]
			];
		}

		return Box;
	}

	TArray<FName> RegisterAll(FPropertyEditorModule& PropertyEditor)
	{
		TArray<FName> Names;
		for (const UEnum* Enum : { static_cast<const UEnum*>(StaticEnum<EPCGUtilsDynMeshSelectorDomain>()),
			static_cast<const UEnum*>(StaticEnum<EPCGUtilsDynMeshSelectionElementType>()) })
		{
			Names.Add(Enum->GetFName());
			PropertyEditor.RegisterCustomPropertyTypeLayout(Names.Last(),
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPCGUtilsElementDomainCustomization::MakeInstance));
		}
		Names.Add(FPCGUtilsDynMeshSelectorOutputSettings::StaticStruct()->GetFName());
		PropertyEditor.RegisterCustomPropertyTypeLayout(Names.Last(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPCGUtilsSelectorOutputCustomization::MakeInstance));
		return Names;
	}
}

TSharedRef<IPropertyTypeCustomization> FPCGUtilsElementDomainCustomization::MakeInstance()
{
	return MakeShared<FPCGUtilsElementDomainCustomization>();
}

void FPCGUtilsElementDomainCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(400.0f)
		[
			PCGUtilsElementDomain::MakeDrawer(PropertyHandle, PCGUtilsElementDomain::OptionsFromMetaData(PropertyHandle))
		];
}

TSharedRef<IPropertyTypeCustomization> FPCGUtilsSelectorOutputCustomization::MakeInstance()
{
	return MakeShared<FPCGUtilsSelectorOutputCustomization>();
}

void FPCGUtilsSelectorOutputCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace PCGUtilsElementDomain;

	const TSharedPtr<IPropertyHandle> EnabledHandle =
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshSelectorOutputSettings, bEnabled));
	const TSharedPtr<IPropertyHandle> DomainHandle =
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshSelectorOutputSettings, Domain));

	// The element type the output selects by itself: asked of the node, which declares every output and the rule that
	// computes it, so no node has to repeat it as metadata. A row that is not a declared output (Selected, whose type is
	// the incoming Selector's) can still name one with AutomaticDomain; without either, no domain buttons are drawn.
	TOptional<EDomain> NaturalDomain;
	{
		TArray<UObject*> Outers;
		PropertyHandle->GetOuterObjects(Outers);
		TArray<void*> RawData;
		PropertyHandle->AccessRawData(RawData);
		for (int32 Index = 0; Index < Outers.Num() && Index < RawData.Num() && !NaturalDomain.IsSet(); ++Index)
		{
			const UPCGUtilsDynMeshProcessBaseSettings* Settings = Cast<UPCGUtilsDynMeshProcessBaseSettings>(Outers[Index]);
			if (!Settings || !RawData[Index])
			{
				continue;
			}
			TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
			Settings->GetSelectorOutputs(Declared);
			for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared)
			{
				if (Output.Settings == RawData[Index])
				{
					NaturalDomain = FromElementType(Output.GetElementType());
					break;
				}
			}
		}
		if (!NaturalDomain.IsSet() && PropertyHandle->HasMetaData(AutomaticDomainKey))
		{
			NaturalDomain = ParseDomain(PropertyHandle->GetMetaData(AutomaticDomainKey));
		}
	}

	const auto IsOutputEnabled = [EnabledHandle]
	{
		bool bEnabled = false;
		return EnabledHandle.IsValid() && EnabledHandle->GetValue(bEnabled) == FPropertyAccess::Success && bEnabled;
	};

	TSharedRef<SWidget> ValueWidget = SNullWidget::NullWidget;
	if (DomainHandle.IsValid() && NaturalDomain.IsSet())
	{
		FDrawerOptions Options;
		Options.bShowAutomaticButton = false;
		Options.AutomaticDomain = NaturalDomain;
		ValueWidget = SNew(SBox)
			.IsEnabled_Lambda([IsOutputEnabled, PropertyHandle] { return IsOutputEnabled() && PropertyHandle->IsEditable(); })
			[
				MakeDrawer(DomainHandle.ToSharedRef(), Options)
			];
	}

	HeaderRow
		.NameContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(EnabledHandle.IsValid() ? EnabledHandle->GetToolTipText() : FText::GetEmpty())
				.IsEnabled_Lambda([PropertyHandle] { return PropertyHandle->IsEditable(); })
				.IsChecked_Lambda([EnabledHandle]
				{
					bool bEnabled = false;
					if (!EnabledHandle.IsValid())
					{
						return ECheckBoxState::Unchecked;
					}
					const FPropertyAccess::Result Result = EnabledHandle->GetValue(bEnabled);
					if (Result == FPropertyAccess::MultipleValues)
					{
						return ECheckBoxState::Undetermined;
					}
					return Result == FPropertyAccess::Success && bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([EnabledHandle](const ECheckBoxState NewState)
				{
					if (EnabledHandle.IsValid())
					{
						EnabledHandle->SetValue(NewState == ECheckBoxState::Checked);
					}
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				PropertyHandle->CreatePropertyNameWidget()
			]
		]
		.ValueContent()
		.MaxDesiredWidth(400.0f)
		[
			ValueWidget
		];
}

void FPCGUtilsSelectorOutputCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// Enabled and Domain are on the row itself; the tag is the advanced part.
	if (const TSharedPtr<IPropertyHandle> TagHandle =
		PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshSelectorOutputSettings, Tag)))
	{
		ChildBuilder.AddProperty(TagHandle.ToSharedRef());
	}
}

#undef LOCTEXT_NAMESPACE
