// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class AActor;
class UPCGComponent;

/**
 * How an actor class that manages its own PCG (APCGActorBase, which lives in the optional PCGUtilsComponents module)
 * takes part in auto-regeneration without PCGUtils depending on the module that defines it. PCGUtilsComponents registers
 * these at startup and clears them at shutdown. With nothing registered, every actor is an ordinary actor whose PCG
 * component is found by class.
 */
struct FPCGUtilsManagedActorHooks
{
	/** True when Actor is a managed PCG actor. The other hooks are only called for actors this accepts. */
	TFunction<bool(const AActor*)> IsManagedActor;

	/** The managed actor's own PCG component. May return null. */
	TFunction<UPCGComponent*(const AActor*)> GetPCGComponent;

	/** True when the managed actor opts out of edit-triggered regeneration (bForceDisableComponentPCGAutoRegen). */
	TFunction<bool(const AActor*)> IsAutoRegenDisabled;

	/** Rebuilds the managed actor's automatic bounds after one of its components was edited. */
	TFunction<void(AActor*)> RefreshBounds;
};

/**
 * The one gate for PCG regeneration caused by edits. An edit is suppressed when the session switch is on (an editor tool
 * such as a route mode sets it; never saved) or the owning APCGActorBase has bForceDisableComponentPCGAutoRegen.
 *
 * It covers both ways an edit regenerates PCG: PCGUtils components calling UPCGUtilsHelpers::TryRefreshPCGGeneration, and
 * the engine's change tracking refreshing OTHER actors whose graphs read the edited actor, which no flag on the edited
 * actor stops. A suppressed edit is never lost: the engine still clears the caches, and the actor is recorded as owing a
 * regeneration. Explicit generate calls are not gated; when the actor next generates, the components its edits left
 * dirty refresh too.
 */
class PCGKITCHEN_API FPCGUtilsAutoRegen
{
public:
	/** Turns suppression on or off for every APCGActorBase, without touching any actor. Not saved. */
	static void SetSuppressedForSession(bool bSuppressed);
	static bool IsSuppressedForSession();

	/** True when an edit of this actor must not regenerate PCG. Always false outside the editor. */
	static bool IsSuppressedFor(const AActor* Actor);

	/** Records that an edit of the actor was suppressed. With bCaptureDependents, also the components it left dirty. */
	static void NoteSuppressedEdit(AActor* Actor, bool bCaptureDependents = false);

	/** True while the actor has a suppressed edit that its PCG has not generated yet. */
	static bool IsRegenOwed(const AActor* Actor);

	/** Registers the managed actor hooks (PCGUtilsComponents startup). Replaces any registered before. */
	static void SetManagedActorHooks(FPCGUtilsManagedActorHooks InHooks);

	/** Removes the managed actor hooks (PCGUtilsComponents shutdown). */
	static void ClearManagedActorHooks();

	/** True when a registered hook recognises Actor as a managed PCG actor (an APCGActorBase). */
	static bool IsManagedActor(const AActor* Actor);

	/** The managed actor's own PCG component, or null when Actor is not managed. */
	static UPCGComponent* GetManagedPCGComponent(const AActor* Actor);

	/** Rebuilds a managed actor's automatic bounds. Returns false, doing nothing, when Actor is not managed. */
	static bool RefreshManagedActorBounds(AActor* Actor);

#if WITH_EDITOR
	/** Module startup and shutdown: the engine change tracker that holds back refreshes for suppressed actors. */
	static void RegisterChangeTracker();
	static void UnregisterChangeTracker();
#endif
};
