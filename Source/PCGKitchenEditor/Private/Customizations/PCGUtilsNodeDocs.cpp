// Copyright Max Harris

#include "Customizations/PCGUtilsNodeDocs.h"

#include "Customizations/PCGUtilsCategoryOrder.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "HAL/PlatformProcess.h"
#include "IDetailCustomization.h"
#include "PCGSettings.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PCGUtilsNodeDocs"

namespace PCGUtilsNodeDocs
{
	namespace
	{
		const TCHAR* InteropPackagePrefix = TEXT("/Script/PCGKitchenPCGEx");
		const TCHAR* PackagePrefix = TEXT("/Script/PCGKitchen");

		/**
		 * The one place the documentation address is decided. To move the documentation, change these two
		 * roots (and MakeDocumentationURL below if the new site does not use repository-relative paths).
		 */
		FString GetDocumentationRoot(const bool bInterop)
		{
			return bInterop
				? TEXT("https://github.com/mharris382/PCGUtilsPCGExInterop/blob/main/")
				: TEXT("https://github.com/mharris382/PCGUtils/blob/main/");
		}

		FString MakeDocumentationURL(const FString& RepositoryRelativePath, const bool bInterop)
		{
			return GetDocumentationRoot(bInterop) + RepositoryRelativePath.Replace(TEXT(" "), TEXT("%20"));
		}

		bool IsInteropClass(const UClass* Class)
		{
			return Class && Class->GetOutermost()->GetName().StartsWith(InteropPackagePrefix);
		}

		/** Nodes that have a page of their own, by class name (without the U prefix). Paths are relative to Docs/. */
		const TMap<FName, FString>& GetNodePages()
		{
			static const TMap<FName, FString> Pages = {
				{TEXT("PCGDynMeshDisplaceSettings"), TEXT("PCGUtilsDynMesh/Displace.md")},
				{TEXT("PCGDynMeshOffsetSurfaceSettings"), TEXT("PCGUtilsDynMesh/OffsetSurface.md")},
				{TEXT("PCGDynMeshRefitBuilderSettings"), TEXT("PCGUtilsDynMesh/BuilderRefitting.md")},
				{TEXT("PCGDynMeshRepairMeshSettings"), TEXT("Mesh Repair.md")},
				{TEXT("PCGUtilsBitPackAttributesSettings"), TEXT("PCGUtils/BitPackAttributes.md")},
				{TEXT("PCGUtilsCaptureRestorePointPropertySettings"), TEXT("PCGUtils/CaptureRestorePointProperties.md")},
				{TEXT("PCGGetMPCValuesSettings"), TEXT("PCGUtils/GetMPCValues.md")},
				{TEXT("PCGGetISMDataSettings"), TEXT("PCGUtils/ISMDataAndCopySockets.md")},
				{TEXT("PCGCopySocketsSettings"), TEXT("PCGUtils/ISMDataAndCopySockets.md")},
				{TEXT("PCGUtilsPathNeighborAttributesSettings"), TEXT("PCGUtils/PathNeighborAttributes.md")},
				{TEXT("PCGSwizzleBoundsSettings"), TEXT("PCGUtils/SwizzleBounds.md")},
				{TEXT("PCGDecomposeClosedPathSettings"), TEXT("ClosedPathDecomposition.md")},
				{TEXT("PCGGetActorBakeSaveParametersSettings"), TEXT("Actor Bake Save Parameters.md")},
				{TEXT("PCGGeometryCollectionDataflowSettings"), TEXT("PCGUtilsDataflowProcessor.md")},
				// Lives in PCGUtilsComponents but is documented with the brush cache in the DynMesh page.
				{TEXT("PCGGetStaticMeshBrushDataSettings"), TEXT("PCGUtilsDynMesh.md")},
			};
			return Pages;
		}

		/** Overview page of each module, relative to Docs/. A module without one falls back to the README. */
		const TMap<FString, FString>& GetModulePages()
		{
			static const TMap<FString, FString> Pages = {
				{TEXT("/Script/PCGKitchenDynMesh"), TEXT("PCGUtilsDynMesh.md")},
				{TEXT("/Script/PCGKitchenModifiers"), TEXT("PCGUtilsComponentModifiers.md")},
				{TEXT("/Script/PCGKitchenFracture"), TEXT("PCGUtilsFracture.md")},
				{TEXT("/Script/PCGKitchenGeometryCollection"), TEXT("PCGUtilsFracture.md")},
				{TEXT("/Script/PCGKitchenPainter"), TEXT("PCGUtilsPainter.md")},
				{TEXT("/Script/PCGKitchenSelectors"), TEXT("PCGUtilsSelectors.md")},
				{TEXT("/Script/PCGKitchenVoxel"), TEXT("PCGUtilsVoxel.md")},
				{TEXT("/Script/PCGKitchenNiagara"), TEXT("PCGUtilsNiagara.md")},
				{TEXT("/Script/PCGKitchenTextures"), TEXT("PCGUtilsTextures.md")},
			};
			return Pages;
		}

		class FCustomization final : public IDetailCustomization
		{
		public:
			virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
			{
				const UClass* Class = DetailBuilder.GetBaseClass();
				// This is the one customization every PCGUtils node gets, so the shared header order is applied here.
				if (IsPCGUtilsNode(Class))
				{
					PCGUtilsCategoryOrder::Apply(DetailBuilder);
				}
				const FString URL = GetDocumentationURL(Class);
				if (URL.IsEmpty())
				{
					return;
				}

				IDetailCategoryBuilder& Tools = DetailBuilder.EditCategory(
					TEXT("Tools"), LOCTEXT("ToolsCategory", "Tools"), ECategoryPriority::Important);

				Tools.AddCustomRow(LOCTEXT("NodeDocumentationFilter", "Node Documentation"))
					.WholeRowContent()
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ToolTipText(FText::Format(
							LOCTEXT("NodeDocumentationTooltip", "Open this node's documentation page in a browser:\n{0}"),
							FText::FromString(URL)))
						.OnClicked_Lambda([URL]()
						{
							FPlatformProcess::LaunchURL(*URL, nullptr, nullptr);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Font(IDetailLayoutBuilder::GetDetailFont())
							.Text(LOCTEXT("NodeDocumentation", "Node Documentation"))
						]
					];
			}
		};
	}

	bool IsPCGUtilsNode(const UClass* Class)
	{
		return Class && Class->IsChildOf(UPCGSettings::StaticClass()) &&
			Class->GetOutermost()->GetName().StartsWith(PackagePrefix);
	}

	FString GetDocumentationPath(const UClass* Class)
	{
		if (!IsPCGUtilsNode(Class))
		{
			return FString();
		}

		static const FName DocMetaKey(TEXT("PCGUtilsDoc"));
		const TMap<FName, FString>& NodePages = GetNodePages();

		// Nearest class up the chain that names a page, by metadata first, then the table.
		for (const UClass* Current = Class; Current && IsPCGUtilsNode(Current); Current = Current->GetSuperClass())
		{
			if (Current->HasMetaData(DocMetaKey))
			{
				return TEXT("Docs/") + Current->GetMetaData(DocMetaKey);
			}
			if (const FString* Page = NodePages.Find(Current->GetFName()))
			{
				return TEXT("Docs/") + *Page;
			}
		}

		if (const FString* ModulePage = GetModulePages().Find(Class->GetOutermost()->GetName()))
		{
			return TEXT("Docs/") + *ModulePage;
		}
		return TEXT("README.md");
	}

	FString GetDocumentationURL(const UClass* Class)
	{
		const FString Path = GetDocumentationPath(Class);
		if (Path.IsEmpty())
		{
			return FString();
		}

		// The interop plugin is its own repository and has no Docs folder yet: everything there opens its README.
		const bool bInterop = IsInteropClass(Class);
		return MakeDocumentationURL(bInterop ? FString(TEXT("README.md")) : Path, bInterop);
	}

	TSharedRef<IDetailCustomization> MakeCustomization()
	{
		return MakeShared<FCustomization>();
	}
}

#undef LOCTEXT_NAMESPACE
