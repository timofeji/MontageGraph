// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphEditorModes.h"

#include "IPersonaToolkit.h"
#include "IPersonaViewport.h"
#include "ISkeletonEditorModule.h"
#include "ISkeletonTree.h"
#include "MontageGraphEditorToolbar.h"
#include "PersonaModule.h"
#include "MontageGraph/MontageGraph.h"
#include "PersonaTabs.h"


FMontageGraphEditorMode_Selection::FMontageGraphEditorMode_Selection(const TSharedRef<FMontageGraphEditor>& InMontageGraphEditor)
	: FApplicationMode(FMontageGraphEditorModes::Rules, FMontageGraphEditorModes::GetLocalizedMode)
{
	MGEditor = InMontageGraphEditor;

	FPersonaViewportArgs ViewportArgs(InMontageGraphEditor->GetPersonaToolkit()->GetPreviewScene());
	ViewportArgs.bShowStats = false;
	ViewportArgs.bShowPlaySpeedMenu = false;
	ViewportArgs.bShowTimeline = false;
	ViewportArgs.bShowTurnTable = false;
	ViewportArgs.bAlwaysShowTransformToolbar = true;
	ViewportArgs.OnViewportCreated = FOnViewportCreated::CreateSP(InMontageGraphEditor, &FMontageGraphEditor::HandleViewportCreated);

	FPersonaModule& PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
	TabFactories.RegisterFactory(PersonaModule.CreatePersonaViewportTabFactory(InMontageGraphEditor, ViewportArgs));
	TabFactories.RegisterFactory(PersonaModule.CreateAdvancedPreviewSceneTabFactory(InMontageGraphEditor, InMontageGraphEditor->GetPersonaToolkit()->GetPreviewScene()));

	// Attaching preview assets to bones/sockets happens through the skeleton tree, which is also what persists
	// them onto the skeleton/mesh for the preview scene to restore on the next open.
	if (const TSharedPtr<ISkeletonTree> SkeletonTree = InMontageGraphEditor->GetSkeletonTree())
	{
		ISkeletonEditorModule& SkeletonEditorModule = FModuleManager::LoadModuleChecked<ISkeletonEditorModule>("SkeletonEditor");
		TabFactories.RegisterFactory(SkeletonEditorModule.CreateSkeletonTreeTabFactory(InMontageGraphEditor, SkeletonTree.ToSharedRef()));
	}

	TabLayout = FTabManager::NewLayout("Standalone_MontageGraphMode_Gameplay_Layout_v1.7")
		->AddArea
		(
			// Main application area
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->SetSizeCoefficient(0.2f)
				->Split
				(
					// Left - viewport over the asset browser and skeleton tree
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.6f)
						->SetHideTabWell(true)
						->AddTab(FPersonaTabs::PreviewViewportID, ETabState::OpenedTab)
						->AddTab(FPersonaTabs::AdvancedPreviewSceneSettingsID, ETabState::ClosedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.4f)
						->AddTab(FPersonaTabs::AssetBrowserID, ETabState::OpenedTab)
						->AddTab(FPersonaTabs::SkeletonTreeViewID, ETabState::OpenedTab)
						->SetForegroundTab(FPersonaTabs::AssetBrowserID)
					)
				)
				->Split
				(
					// Middle - graph over the dope sheet
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.6f)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.8f)
						->AddTab(FMontageGraphEditor::GraphViewportTabID, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.2f)
						->AddTab(FMontageGraphEditor::AnimTimelineTabID, ETabState::OpenedTab)
					)
				)
				->Split
				(
					// Right - details
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.2f)
					->Split
					(
						FTabManager::NewStack()
						->SetHideTabWell(false)
						->SetSizeCoefficient(1.f)
						->AddTab(FMontageGraphEditor::DetailsTabID, ETabState::OpenedTab)
						->AddTab(FMontageGraphEditor::AnimationModifiersTabID, ETabState::OpenedTab)
						->SetForegroundTab(FMontageGraphEditor::DetailsTabID)
					)
				)
			)
		);

	InMontageGraphEditor->GetToolbarBuilder()->AddDebuggerToolbar(ToolbarExtender);
}

void FMontageGraphEditorMode_Selection::RegisterTabFactories(TSharedPtr<FTabManager> InTabManager)
{
	const TSharedPtr<FMontageGraphEditor> Editor = MGEditor.Pin();
	Editor->RegisterTabSpawners(InTabManager.ToSharedRef());
	Editor->PushTabFactories(TabFactories);
}
