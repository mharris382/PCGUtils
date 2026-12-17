// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"

class FPropertyEditorModule;
class IPropertyHandle;
class SWidget;

/**
 * Element domain drawer (2026-12-12): every property that picks a mesh element type is drawn as three icon buttons
 * (vertices, edges, triangles) and, where the enum has one, an Auto button. Used for EPCGUtilsDynMeshSelectorDomain (has
 * Auto) and EPCGUtilsDynMeshSelectionElementType (no Auto), and inside the Selection Output row.
 *
 * Property metadata (read from the property, then from the owning class and its parents as UCLASS meta, so a node class
 * can describe an inherited Selection Domain):
 *
 *   AutomaticDomain="Vertices" | "Edges" | "Triangles" | "Dynamic"
 *       What Auto means. A named domain: Auto is that domain (the selection is made in it, nothing is converted), so
 *       while Auto is chosen the domain's own button is drawn selected too. Dynamic (the default when the key is absent):
 *       the domain is only known when the graph runs, so no domain button is drawn selected while Auto is chosen.
 *
 *   AutomaticDomainTooltip="..."
 *       Tooltip of the Auto button. Required for a Dynamic domain: it must say where the domain comes from (for
 *       AND / OR, what happens when the inputs have different domains). Optional for a named domain.
 *
 *   HideAutomaticDomainButton
 *       No Auto button. With a named AutomaticDomain the property still starts on Auto, drawn as that domain; clicking
 *       that domain's button stores Auto again, so the value keeps following what the selection actually produces.
 */
namespace PCGUtilsElementDomain
{
	enum class EDomain : uint8
	{
		Vertices,
		Edges,
		Triangles
	};

	struct FDrawerOptions
	{
		/** Draw the Auto button. Ignored (no button) when the enum has no Auto value. */
		bool bShowAutomaticButton = true;
		/** The domain Auto stands for. Unset: Dynamic, only known at execution. */
		TOptional<EDomain> AutomaticDomain;
		/** Tooltip of the Auto button. Empty uses a generated one. */
		FText AutomaticTooltip;
	};

	/** "Vertices", "Edges", "Triangles" (singular accepted). Unset for "Dynamic", an empty string or anything else. */
	TOptional<EDomain> ParseDomain(const FString& Text);

	/** The options the property's metadata asks for (see the header comment). */
	FDrawerOptions OptionsFromMetaData(const TSharedRef<IPropertyHandle>& PropertyHandle);

	/** The button row for an enum property of either domain enum. */
	TSharedRef<SWidget> MakeDrawer(const TSharedRef<IPropertyHandle>& PropertyHandle, const FDrawerOptions& Options);

	/** Registers the drawer for both domain enums and the Selection Output row. Returns the names to unregister. */
	TArray<FName> RegisterAll(FPropertyEditorModule& PropertyEditor);
}

/** The drawer as a property-type customization, registered by enum name. */
class FPCGUtilsElementDomainCustomization final : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override {}
};

/**
 * One Selection Output row (FPCGUtilsDynMeshSelectorOutputSettings): the Enabled toggle sits on the row itself, beside the
 * output's name, and the value column holds the domain drawer, with no Auto button, starting on the element type the
 * output selects by itself. Only the Tag is inside the expander.
 */
class FPCGUtilsSelectorOutputCustomization final : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;
};
