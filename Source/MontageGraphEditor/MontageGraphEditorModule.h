// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"


class FMontageGraphAssetWatcher;
class IAssetTypeActions;
struct FGraphPanelNodeFactory;

class FMontageGraphEditorModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	
	
	TSharedPtr<FGraphPanelNodeFactory> GraphNodeFactory;

	/** Keeps baked montages in step with reimported AnimSequences. See FMontageGraphAssetWatcher. */
	TSharedPtr<FMontageGraphAssetWatcher> AssetWatcher;

	/** Registered with AssetTools at startup, unregistered at shutdown. */
	TSharedPtr<IAssetTypeActions> MontageGraphAssetTypeActions;
};
