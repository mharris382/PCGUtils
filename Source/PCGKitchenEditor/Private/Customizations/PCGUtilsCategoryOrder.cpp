// Copyright Max Harris

#include "Customizations/PCGUtilsCategoryOrder.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "PCGUtilsSettingsBase.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"

namespace PCGUtilsCategoryOrder
{
	namespace
	{
		using FCategoryEntry = TPair<FName, IDetailCategoryBuilder*>;

		int32 IndexOfCategory(const TArray<FCategoryEntry>& Ordered, const FName Name)
		{
			return Ordered.IndexOfByPredicate([Name](const FCategoryEntry& Entry) { return Entry.Key == Name; });
		}

		/** Moves Name to straight after the first of Anchors that exists; to the end (or the front) when none does. */
		void MoveCategoryAfter(TArray<FCategoryEntry>& Ordered, const FName Name, std::initializer_list<FName> Anchors, const bool bEndWhenNoAnchor)
		{
			const int32 From = IndexOfCategory(Ordered, Name);
			if (From == INDEX_NONE)
			{
				return;
			}
			const FCategoryEntry Entry = Ordered[From];
			Ordered.RemoveAt(From);
			for (const FName Anchor : Anchors)
			{
				const int32 AnchorIndex = IndexOfCategory(Ordered, Anchor);
				if (AnchorIndex != INDEX_NONE)
				{
					Ordered.Insert(Entry, AnchorIndex + 1);
					return;
				}
			}
			Ordered.Insert(Entry, bEndWhenNoAnchor ? Ordered.Num() : 0);
		}

		bool IsSelectorOutputRow(const TSharedRef<IPropertyHandle>& Handle)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Handle->GetProperty());
			return StructProperty && StructProperty->Struct == FPCGUtilsDynMeshSelectorOutputSettings::StaticStruct();
		}
	}

	void Apply(IDetailLayoutBuilder& DetailBuilder)
	{
		// DynMesh | Properties is the one node whose main settings are mesh stats: it is the only one that also offers the
		// computed properties.
		bool bMeshStatsArePrimary = false;
		bool bUsesLocalSpace = false;
		TArray<TWeakObjectPtr<UObject>> Objects;
		DetailBuilder.GetObjectsBeingCustomized(Objects);
		for (const TWeakObjectPtr<UObject>& Object : Objects)
		{
			const UPCGUtilsDynMeshProcessBaseSettings* Settings = Cast<UPCGUtilsDynMeshProcessBaseSettings>(Object.Get());
			bMeshStatsArePrimary |= Settings && Settings->GetInlineComputedProperties() != nullptr;
			// A node outside UPCGUtilsSettingsBase (the Get ... Data family) has its own space switch in a Space header.
			const UPCGUtilsSettingsBase* Base = Cast<UPCGUtilsSettingsBase>(Object.Get());
			bUsesLocalSpace |= !Base || Base->UsesLocalSpaceConversion();
		}
		if (!bUsesLocalSpace)
		{
			DetailBuilder.HideProperty(GET_MEMBER_NAME_CHECKED(UPCGUtilsSettingsBase, bConvertWorldToLocal), UPCGUtilsSettingsBase::StaticClass());
			DetailBuilder.HideCategory(SpaceCategory);
		}

		DetailBuilder.SortCategories([bMeshStatsArePrimary](const TMap<FName, IDetailCategoryBuilder*>& Categories)
		{
			TArray<FCategoryEntry> Ordered;
			Ordered.Reserve(Categories.Num());
			for (const FCategoryEntry& Entry : Categories)
			{
				if (Entry.Value)
				{
					Ordered.Add(Entry);
				}
			}
			// The panel's own order (priority, then first appearance) is kept for everything not moved here.
			Ordered.StableSort([](const FCategoryEntry& A, const FCategoryEntry& B) { return A.Value->GetSortOrder() < B.Value->GetSortOrder(); });

			// Space goes first, above Settings (only Tools, the documentation button, stays above it): converting to
			// local space changes a node's result so much that it must be the first thing read.
			if (const int32 SpaceIndex = IndexOfCategory(Ordered, SpaceCategory); SpaceIndex != INDEX_NONE)
			{
				const FCategoryEntry Space = Ordered[SpaceIndex];
				Ordered.RemoveAt(SpaceIndex);
				const int32 SettingsIndex = IndexOfCategory(Ordered, SettingsCategory);
				Ordered.Insert(Space, SettingsIndex != INDEX_NONE ? SettingsIndex : 0);
			}
			MoveCategoryAfter(Ordered, BoneAttributesCategory, { SettingsCategory }, /*bEndWhenNoAnchor=*/false);
			MoveCategoryAfter(Ordered, SelectionsCategory, { SettingsCategory }, /*bEndWhenNoAnchor=*/false);
			MoveCategoryAfter(Ordered, OptimizationsCategory, { SelectionsCategory, SettingsCategory }, /*bEndWhenNoAnchor=*/false);
			if (bMeshStatsArePrimary)
			{
				MoveCategoryAfter(Ordered, MeshStatsCategory, { SelectionsCategory, SettingsCategory }, /*bEndWhenNoAnchor=*/false);
			}
			else
			{
				MoveCategoryAfter(Ordered, MeshStatsCategory, { DebugCategory }, /*bEndWhenNoAnchor=*/true);
			}

			for (int32 Index = 0; Index < Ordered.Num(); ++Index)
			{
				Ordered[Index].Value->SetSortOrder(Index);
			}
		});
	}

	void ArrangeSelections(IDetailLayoutBuilder& DetailBuilder, const FName HiddenProperty)
	{
		IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(SelectionsCategory);

		// Only the rows shown without opening Advanced are re-ordered; the Advanced ones keep their declared order.
		TArray<TSharedRef<IPropertyHandle>> Rows;
		Category.GetDefaultProperties(Rows, /*bSimpleProperties=*/true, /*bAdvancedProperties=*/false);

		static const FName SelectedOutputName = GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshProcessBaseSettings, SelectedOutput);

		TArray<TSharedRef<IPropertyHandle>> Outputs, Selected, Others;
		for (const TSharedRef<IPropertyHandle>& Row : Rows)
		{
			const FProperty* Property = Row->GetProperty();
			if (!Property || (!HiddenProperty.IsNone() && Property->GetFName() == HiddenProperty))
			{
				continue;
			}
			if (!IsSelectorOutputRow(Row))
			{
				Others.Add(Row);
			}
			else if (Property->GetFName() == SelectedOutputName)
			{
				Selected.Add(Row);
			}
			else
			{
				Outputs.Add(Row);
			}
		}
		for (const TArray<TSharedRef<IPropertyHandle>>* Group : { &Outputs, &Selected, &Others })
		{
			for (const TSharedRef<IPropertyHandle>& Row : *Group)
			{
				Category.AddProperty(Row);
			}
		}
	}
}
