// Copyright Max Harris

#include "PCGUtilsComponents.h"

#include "PCGActorBase.h"
#include "PCGComponent.h"
#include "PCGUtilsAutoRegen.h"

DEFINE_LOG_CATEGORY(LogPCGUtilsComponents);

void FPCGUtilsComponentsModule::StartupModule()
{
	// PCGUtils gates edit-triggered regeneration but cannot name APCGActorBase (it lives here), so it asks through these.
	FPCGUtilsManagedActorHooks Hooks;
	Hooks.IsManagedActor = [](const AActor* Actor)
	{
		return Actor && Actor->IsA<APCGActorBase>();
	};
	Hooks.GetPCGComponent = [](const AActor* Actor) -> UPCGComponent*
	{
		const APCGActorBase* PCGActor = Cast<APCGActorBase>(Actor);
		return PCGActor ? PCGActor->PCGComponent.Get() : nullptr;
	};
	Hooks.IsAutoRegenDisabled = [](const AActor* Actor)
	{
#if WITH_EDITORONLY_DATA
		const APCGActorBase* PCGActor = Cast<APCGActorBase>(Actor);
		return PCGActor && PCGActor->bForceDisableComponentPCGAutoRegen;
#else
		return false;
#endif
	};
	Hooks.RefreshBounds = [](AActor* Actor)
	{
		if (APCGActorBase* PCGActor = Cast<APCGActorBase>(Actor))
		{
			PCGActor->RefreshBounds();
		}
	};
	FPCGUtilsAutoRegen::SetManagedActorHooks(MoveTemp(Hooks));
}

void FPCGUtilsComponentsModule::ShutdownModule()
{
	FPCGUtilsAutoRegen::ClearManagedActorHooks();
}

IMPLEMENT_MODULE(FPCGUtilsComponentsModule, PCGKitchenComponents)
