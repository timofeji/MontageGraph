// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphModule.h"
#include "MontageGraphComponent.h"
#include "MontageGraphGlobals.h"
#include "GameFramework/HUD.h"

class FMontageGraphModule : public IMontageGraphModule
{
	// Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	// End IModuleInterface


	virtual UMontageGraphGlobals* GetMontageGraphGlobals() override
	{
		// Defer loading of globals to the first time it is requested
		if (!MontageGraphGlobals)
		{
			MontageGraphGlobals = NewObject<UMontageGraphGlobals>(GetTransientPackage(),
			                                                      UMontageGraphGlobals::StaticClass(), NAME_None);
			MontageGraphGlobals->AddToRoot();
		}

		check(MontageGraphGlobals);
		return MontageGraphGlobals;
	}

	virtual bool IsMontageGraphGlobalsAvailable() override
	{
		return MontageGraphGlobals != nullptr;
	}

	UMontageGraphGlobals* MontageGraphGlobals = nullptr;

#if !UE_BUILD_SHIPPING
	FDelegateHandle ShowDebugInfoHandle;
#endif
};

void FMontageGraphModule::StartupModule()
{
	// This is loaded upon first request
	MontageGraphGlobals = nullptr;

#if !UE_BUILD_SHIPPING
	// ShowDebug MontageGraph.  Registered here rather than in the editor module so it works in -game and
	// packaged development builds too.
	if (!IsRunningDedicatedServer())
	{
		ShowDebugInfoHandle = AHUD::OnShowDebugInfo.AddStatic(&UMontageGraphComponent::OnShowDebugInfo);
	}
#endif
}

void FMontageGraphModule::ShutdownModule()
{
#if !UE_BUILD_SHIPPING
	if (ShowDebugInfoHandle.IsValid())
	{
		AHUD::OnShowDebugInfo.Remove(ShowDebugInfoHandle);
		ShowDebugInfoHandle.Reset();
	}
#endif

	if (MontageGraphGlobals && UObjectInitialized())
	{
		MontageGraphGlobals->RemoveFromRoot();
	}
	MontageGraphGlobals = nullptr;
}

IMPLEMENT_MODULE(FMontageGraphModule, MontageGraph)

