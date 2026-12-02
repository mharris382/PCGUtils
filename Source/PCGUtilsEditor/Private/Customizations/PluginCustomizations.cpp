#include "Customizations/PluginCustomizations.h"
#include "Customizations/PCGOverrideGraphCustomization.h"
#include "Customizations/PCGUtilsDotComparisonCustomization.h"
#include "Customizations/PCGUtilsInputShorthandCustomization.h"
#include "Customizations/PCGVoxelRuleCustomization.h"
#include "Customizations/PCGUtilsNodeDocs.h"
#include "PCGSettings.h"
#include "Customizations/Enums/PCGUtilsInlineEnumCustomization.h"
#include "PropertyEditorModule.h"
#include "AssetToolsModule.h"
#include "DetailLayoutBuilder.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "IDetailCustomization.h"

namespace
{
	class FPCGUtilsDynMeshProcessBaseCustomization final : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance()
		{
			return MakeShared<FPCGUtilsDynMeshProcessBaseCustomization>();
		}

		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
			DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);
			for (const TWeakObjectPtr<UObject>& Object : CustomizedObjects)
			{
				const UPCGUtilsDynMeshProcessBaseSettings* Settings =
					Cast<UPCGUtilsDynMeshProcessBaseSettings>(Object.Get());
				UE::Geometry::EGeometryElementType RequiredDomain =
					UE::Geometry::EGeometryElementType::Face;
				if (Settings && Settings->GetRequiredSelectionDomain(RequiredDomain))
				{
					DetailBuilder.HideProperty(GET_MEMBER_NAME_CHECKED(
						UPCGUtilsDynMeshProcessBaseSettings,
						SelectionFactoryEvaluationDomain));
					break;
				}
			}
		}
	};
}

namespace PluginCustomizations
{
	/** Input shorthand struct names registered at startup, so shutdown unregisters exactly those. */
	TArray<FName> RegisteredInputShorthands;

	/** Voxel rule struct names registered at startup. */
	TArray<FName> RegisteredVoxelRules;

	// Fitting/alignment enums rendered as inline icon-button rows, ported from PCGExtendedToolkit.
	// The customization is registered by enum type name; UHT-reflected enum names are the string keys.
#define PCGUTILS_FOREACH_INLINE_FITTING_ENUM(MACRO) \
	MACRO(EPCGUtilsAxisOrder) \
	MACRO(EPCGUtilsMakeRotAxis) \
	MACRO(EPCGUtilsFitMode) \
	MACRO(EPCGUtilsScaleToFit) \
	MACRO(EPCGUtilsJustifyFrom) \
	MACRO(EPCGUtilsJustifyTo)

	void RegisterCustomizations()
	{
		FPropertyEditorModule& PropEd = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		PropEd.RegisterCustomPropertyTypeLayout("PCGOverrideGraph",FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPCGOverrideGraphCustomization::MakeInstance));
		PropEd.RegisterCustomPropertyTypeLayout("PCGUtilsDynMeshDotComparison", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPCGUtilsDotComparisonCustomization::MakeInstance));
		RegisteredInputShorthands = FPCGUtilsInputShorthandCustomization::RegisterAll(PropEd);
		RegisteredVoxelRules = FPCGVoxelRuleCustomization::RegisterAll(PropEd);

#define PCGUTILS_REGISTER_INLINE_FITTING_ENUM(_ENUM) \
		class FPCGUtilsInline##_ENUM final : public FPCGUtilsInlineEnumCustomization \
		{ \
		public: \
			explicit FPCGUtilsInline##_ENUM(const FString& InEnumName) : FPCGUtilsInlineEnumCustomization(InEnumName) {} \
			static TSharedRef<IPropertyTypeCustomization> MakeInstance() { return MakeShareable(new FPCGUtilsInline##_ENUM(TEXT(#_ENUM))); } \
		}; \
		PropEd.RegisterCustomPropertyTypeLayout(TEXT(#_ENUM), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPCGUtilsInline##_ENUM::MakeInstance));

		PCGUTILS_FOREACH_INLINE_FITTING_ENUM(PCGUTILS_REGISTER_INLINE_FITTING_ENUM)

#undef PCGUTILS_REGISTER_INLINE_FITTING_ENUM
		PropEd.RegisterCustomClassLayout(
			UPCGUtilsDynMeshProcessBaseSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(
				&FPCGUtilsDynMeshProcessBaseCustomization::MakeInstance));
		// One registration on the engine base: it adds the Node Documentation button to PCGUtils nodes only.
		PropEd.RegisterCustomClassLayout(
			UPCGSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&PCGUtilsNodeDocs::MakeCustomization));
		PropEd.NotifyCustomizationModuleChanged();
	}

	void UnregisterCustomizations()
	{
		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyEditor.UnregisterCustomPropertyTypeLayout("PCGOverrideGraph");
			PropertyEditor.UnregisterCustomPropertyTypeLayout("PCGUtilsDynMeshDotComparison");
			for (const FName StructName : RegisteredInputShorthands)
			{
				PropertyEditor.UnregisterCustomPropertyTypeLayout(StructName);
			}
			RegisteredInputShorthands.Reset();
			for (const FName StructName : RegisteredVoxelRules)
			{
				PropertyEditor.UnregisterCustomPropertyTypeLayout(StructName);
			}
			RegisteredVoxelRules.Reset();

#define PCGUTILS_UNREGISTER_INLINE_FITTING_ENUM(_ENUM) PropertyEditor.UnregisterCustomPropertyTypeLayout(TEXT(#_ENUM));
			PCGUTILS_FOREACH_INLINE_FITTING_ENUM(PCGUTILS_UNREGISTER_INLINE_FITTING_ENUM)
#undef PCGUTILS_UNREGISTER_INLINE_FITTING_ENUM

			PropertyEditor.UnregisterCustomClassLayout(
				UPCGUtilsDynMeshProcessBaseSettings::StaticClass()->GetFName());
			PropertyEditor.UnregisterCustomClassLayout(TEXT("PCGSettings"));
			PropertyEditor.NotifyCustomizationModuleChanged();
		}
	}

#undef PCGUTILS_FOREACH_INLINE_FITTING_ENUM
}
