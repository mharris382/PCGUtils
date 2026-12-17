// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class UClass;
class IDetailCustomization;

/**
 * Where a PCGUtils node's documentation lives.
 *
 * Every PCGUtils node shows a "Node Documentation" button at the top of its Details panel. The address it
 * opens is built here and nowhere else, so moving the documentation (for example to GitBook) is one edit to
 * GetDocumentationRoot / MakeDocumentationURL, not one per node.
 *
 * A node picks its page in this order:
 *   1. `PCGUtilsDoc` class metadata, on the class or the nearest parent that has it:
 *      UCLASS(meta=(PCGUtilsDoc="PCGUtilsDynMesh/Displace.md"))   (path relative to the repository's Docs folder)
 *   2. the table of nodes that have a page of their own (GetDocumentationPath in the .cpp),
 *   3. the overview page of the module the node belongs to.
 */
namespace PCGUtilsNodeDocs
{
	/** True for a UPCGSettings class declared by PCGUtils or the PCGUtils PCGEx interop plugin. */
	PCGKITCHENEDITOR_API bool IsPCGUtilsNode(const UClass* Class);

	/** Page for this node, relative to the repository root (for example "Docs/PCGUtilsVoxel.md"). */
	PCGKITCHENEDITOR_API FString GetDocumentationPath(const UClass* Class);

	/** Full address the button opens. Empty when the class is not a PCGUtils node. */
	PCGKITCHENEDITOR_API FString GetDocumentationURL(const UClass* Class);

	/** Details customization that adds the Tools > Node Documentation button. Registered on UPCGSettings. */
	TSharedRef<IDetailCustomization> MakeCustomization();
}
