// Copyright Max Harris

#pragma once

/**
 * Editor support for the PCGUtils authoring modules (PCGUtilsComponents and PCGUtilsModifiers): component visualizers
 * and any details customizations for those modules' types. Everything in PCGUtilsEditor that names a type from those
 * modules lives in this folder, and the editor module reaches it only through these two calls, so removing the
 * authoring modules means deleting this folder, the two calls and the include of this header.
 * PCGUtils.Modules.AuthoringBoundary enforces that.
 */
struct FPCGUtilsComponentsEditor
{
	/** Registers the component visualizers. Called once from FPCGUtilsEditor::StartupModule. */
	static void Register();

	/** Unregisters everything Register added. Called once from FPCGUtilsEditor::ShutdownModule. */
	static void Unregister();
};
