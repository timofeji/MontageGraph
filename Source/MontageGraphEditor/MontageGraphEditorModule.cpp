// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphEditorModule.h"

#include "AssetToolsModule.h"
#include "EdGraphUtilities.h"
#include "IAssetTools.h"
#include "MessageLogInitializationOptions.h"
#include "MessageLogModule.h"

#include "AssetTypeActions_MontageGraph.h"
#include "MontageGraphAssetWatcher.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraphEditorStyle.h"
#include "Collision/CollisionShapeEditMode.h"
#include "DopeSheet/SAnimDopeSheet.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"

#include "Graph/MontageGraphCompiler.h"
#include "Graph/MontageGraphNodePanelFactory.h"
#include "Graph/EdNodes/MGEdNode.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "Details/MontageGraphDetails.h"
#include "Tracks/MontageTrack_Sections.h"

#define LOCTEXT_NAMESPACE "FMontageGraphEditorModule"

static void RefreshSlateStyles()
{
	FMontageGraphEditorStyle::ReloadTextures();
	UE_LOG(LogMontageGraphEditor, Log, TEXT("Slate styles and textures refreshed."));
}

// Register the console command
FAutoConsoleCommand RefreshStyleCommand(
	TEXT("MontageGraphEditor.RefreshStyles"),
	TEXT("Refreshes all registered Slate styles and forces textures to update."),
	FConsoleCommandDelegate::CreateStatic(RefreshSlateStyles)
);

void FMontageGraphEditorModule::StartupModule()
{
	IModuleInterface::StartupModule();

	FMontageGraphEditorStyle::Initialize();
	FMontageGraphEditorStyle::ReloadTextures();
	FDopeSheetCommands::Register();

	// Compile problems (validation, cycles, shared names) go to their own Message Log page, with
	// the nodes they name badged in the graph.
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	FMessageLogInitializationOptions LogOptions;
	LogOptions.bShowPages  = true;
	LogOptions.bAllowClear = true;
	MessageLogModule.RegisterLogListing(MontageGraphCompiler::GetMessageLogName(),
	                                    LOCTEXT("MontageGraphMessageLog", "Montage Graph"), LogOptions);

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked
		<FAssetToolsModule>("AssetTools").Get();

	EAssetTypeCategories::Type GameplayAssetCategory = AssetTools.
		RegisterAdvancedAssetCategory(
			FName(TEXT("Gameplay")),
			FText::FromName(TEXT("Gameplay")));

	MontageGraphAssetTypeActions = MakeShared<FAssetTypeActions_MontageGraph>(GameplayAssetCategory);
	AssetTools.RegisterAssetTypeActions(MontageGraphAssetTypeActions.ToSharedRef());


	GraphNodeFactory = MakeShareable(new FMontageGraphNodePanelFactory());
	FEdGraphUtilities::RegisterVisualNodeFactory(GraphNodeFactory);

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(
		"PropertyEditor");
	PropertyEditorModule.RegisterCustomClassLayout(UMGEdNode_Montage::StaticClass()->GetFName(),
	                                               FOnGetDetailCustomizationInstance::CreateStatic(
		                                               &FMontageGraphDetails::MakeInstance));


	// Registered after the editor exists: Register() reaches for GEditor's import subsystem, and a
	// module can start up before there is one (a commandlet, -game).  It no-ops in that case, which
	// is why the commandlet path calls InvalidateGraphsReferencing directly instead.
	AssetWatcher = MakeShared<FMontageGraphAssetWatcher>();
	AssetWatcher->Register();

	FEditorModeRegistry::Get().RegisterMode<FCollisionShapeEditMode>(
		FCollisionShapeEditMode::EM_MontageCollisionShape,
		LOCTEXT("MontageCollisionShapeEditMode", "Montage Collision Shape"),
		FSlateIcon(),
		false);
}

void FMontageGraphEditorModule::ShutdownModule()
{
	IModuleInterface::ShutdownModule();

	if (AssetWatcher.IsValid())
	{
		AssetWatcher->Unregister();
		AssetWatcher.Reset();
	}

	FEditorModeRegistry::Get().UnregisterMode(FCollisionShapeEditMode::EM_MontageCollisionShape);

	FDopeSheetCommands::Unregister();
	FMontageGraphEditorStyle::Shutdown();

	if (FModuleManager::Get().IsModuleLoaded("MessageLog"))
	{
		FModuleManager::GetModuleChecked<FMessageLogModule>("MessageLog")
			.UnregisterLogListing(MontageGraphCompiler::GetMessageLogName());
	}

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(
			"PropertyEditor");
		PropertyEditorModule.UnregisterCustomClassLayout(UMGEdNode_Montage::StaticClass()->GetFName());
	}

	if (MontageGraphAssetTypeActions.IsValid() && FModuleManager::Get().IsModuleLoaded("AssetTools"))
	{
		FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get()
			.UnregisterAssetTypeActions(MontageGraphAssetTypeActions.ToSharedRef());
	}
	MontageGraphAssetTypeActions.Reset();

	FEdGraphUtilities::UnregisterVisualNodeFactory(GraphNodeFactory);

}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FMontageGraphEditorModule, MontageGraphEditor)
