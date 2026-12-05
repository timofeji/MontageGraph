// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphEditor.h"

#include "AnimationEditorPreviewActor.h"
#include "BlueprintEditor.h"
#include "ContentBrowserDataSource.h"
#include "ContentBrowserModule.h"
#include "DetailLayoutBuilder.h"
#include "EdGraphUtilities.h"

#include "EditorViewportCommands.h"
#include "FileHelpers.h"
#include "GraphEditorActions.h"
#include "IContentBrowserSingleton.h"
#include "MontageGraphDebugger.h"
#include "PersonaModule.h"
#include "AnimPreviewInstance.h"
#include "PersonaCommonCommands.h"
#include "Framework/Commands/GenericCommands.h"
#include "GenericPlatform/GenericApplication.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/MontageGraphSchema.h"
#include "Graph/EdNodes/MGEdNode.h"
#include "Graph/EdNodes/MGEdNode_Edge.h"
#include "Graph/MontageGraphPayloadPackages.h"
#include "Kismet2/BlueprintEditorUtils.h"

#include "IPersonaToolkit.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaViewport.h"
#include "IEditableSkeleton.h"
#include "ISkeletonEditorModule.h"
#include "ISkeletonTree.h"
#include "ISkeletonTreeItem.h"
#include "Algo/Transform.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "MaterialDomain.h"
#include "MontageGraphEditorModes.h"
#include "MontageGraphEditorToolbar.h"
#include "PersonaTabs.h"
#include "Animation/AnimMontage.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "MontageGraph/Collision/MGStrikeKinematics.h"
#include "MontageGraph/Collision/MGCollisionBodyProvider.h"
#include "MontageGraph/Collision/MGCollisionDebugComponent.h"
#include "Tracks/MontageTrack_CollisionCache.h"
#include "Collision/CollisionShapeEditMode.h"
#include "DopeSheet/DopeSheetController.h"


#include "Engine/StaticMeshActor.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "MontageGraph/Nodes/MGNode.h"

#include "Misc/ScopedSlowTask.h"

#include "HAL/Platform.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformCrt.h"

#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/MontageGraphComponent.h"
#include "MontageGraph/MontageGraphDelegates.h"
#include "Slate/SMontageGraphDopeSheet.h"
#include "Slate/SMontageGraphAnimationModifiers.h"
#include "UObject/AssetRegistryTagsContext.h"

const FName FMontageGraphEditor::DetailsTabID(TEXT("MontageGraph_Details"));
const FName FMontageGraphEditor::AnimationModifiersTabID(TEXT("MontageGraph_AnimationModifiers"));
const FName FMontageGraphEditor::ViewportTabID(TEXT("MontageGraph_Viewport"));
const FName FMontageGraphEditor::GraphViewportTabID(TEXT("MontageGraph_GraphViewport"));
const FName FMontageGraphEditor::AnimTimelineTabID(TEXT("MontageGraph_AnimTimeline"));

const FName FMontageGraphEditorModes::Rules("Selection");
#define LOCTEXT_NAMESPACE "FMontageGraphAssetEditor"

FMontageGraphEditor::~FMontageGraphEditor()
{
	FMontageGraphDelegates::OnGraphRecompiled.RemoveAll(this);
	ReleaseCollisionEditMode();

	if (GraphBeingEdited)
	{
		if (UMontageEdGraph* EdGraph = Cast<UMontageEdGraph>(GraphBeingEdited->EditorGraph))
		{
			if (EdGraph->Debugger.Pin() == Debugger)
			{
				EdGraph->Debugger.Reset();
			}
		}
	}
	Debugger.Reset();

	if (TimelineController.IsValid())
	{
		TimelineController->OnSectionSelected.RemoveAll(this);
		TimelineController->OnTimeChanged.RemoveAll(this);
	}

	if (PersonaToolkit.IsValid())
	{
		constexpr bool bSetPreviewMeshInAsset = false;
		PersonaToolkit->SetPreviewMesh(nullptr, bSetPreviewMeshInAsset);
	}

}

void FMontageGraphEditor::InitMontageGraphEditor(EToolkitMode::Type Mode,
	const TSharedPtr<IToolkitHost>&
	InitToolkitHost,
	UMontageGraph* GraphToEdit)
{
	check(GraphToEdit);
	GraphBeingEdited = GraphToEdit;

	CreateDefaultCommands();
	BindToolkitCommands();

	FPersonaToolkitArgs PersonaToolkitArgs;
	PersonaToolkitArgs.OnPreviewSceneCreated = FOnPreviewSceneCreated::FDelegate::CreateSP(
		this, &FMontageGraphEditor::HandlePreviewSceneCreated);
	PersonaToolkitArgs.OnPreviewSceneSettingsCustomized = FOnPreviewSceneSettingsCustomized::FDelegate::CreateSP(
		this, &FMontageGraphEditor::HandleOnPreviewSceneSettingsCustomized);
	PersonaToolkitArgs.bPreviewMeshCanUseDifferentSkeleton = true;

	// The toolkit only builds an editable skeleton when it is handed one, and without that the preview scene
	// cannot restore assets attached to the skeleton, nor pick up the skeleton's additional preview meshes.
	// A brand-new graph has no preview mesh and so no skeleton, but the toolkit must exist regardless: the
	// viewport tab, the preview scene and every GetPersonaToolkit() caller dereference it unconditionally.
	// Picking a mesh later reopens the editor around its skeleton (HandlePreviewMeshChanged).
	USkeletalMesh* GraphPreviewMesh = GraphToEdit->GetPreviewMesh();
	USkeleton*     PreviewSkeleton  = GraphPreviewMesh ? GraphPreviewMesh->GetSkeleton() : nullptr;

	FPersonaModule& PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
	PersonaToolkit                = PersonaModule.CreatePersonaToolkit(GraphToEdit, PersonaToolkitArgs, PreviewSkeleton);

	// Set a default preview mesh, if any
	PersonaToolkit->SetPreviewMesh(GraphPreviewMesh, false);
	PersonaToolkit->GetPreviewScene()->SetDefaultAnimationMode(EPreviewSceneDefaultAnimationMode::Animation);
	PersonaToolkit->GetPreviewScene()->RegisterOnPreviewMeshChanged(
		FOnPreviewMeshChanged::CreateSP(this, &FMontageGraphEditor::HandlePreviewMeshChanged));

	// The skeleton tree is what writes attachments into the skeleton/mesh containers that the preview
	// scene restores from, so it is required for attached assets to persist at all. No skeleton, no tree:
	// the modes skip the skeleton tree tab when GetSkeletonTree() is null.
	if (const TSharedPtr<IEditableSkeleton> EditableSkeleton = PersonaToolkit->GetEditableSkeleton())
	{
		FSkeletonTreeArgs SkeletonTreeArgs;
		SkeletonTreeArgs.PreviewScene       = PersonaToolkit->GetPreviewScene();
		SkeletonTreeArgs.ContextName        = GetToolkitFName();
		SkeletonTreeArgs.OnSelectionChanged = FOnSkeletonTreeSelectionChanged::CreateSP(
			this, &FMontageGraphEditor::HandleSkeletonTreeSelectionChanged);

		ISkeletonEditorModule& SkeletonEditorModule = FModuleManager::LoadModuleChecked<ISkeletonEditorModule>(
			"SkeletonEditor");
		SkeletonTree = SkeletonEditorModule.CreateSkeletonTree(EditableSkeleton.ToSharedRef(), SkeletonTreeArgs);
	}

	FEditorViewportCommands::Register();
	FGenericCommands::Register();
	FGraphEditorCommands::Register();

	CreateEditorGraph();
	CreateInternalWidgets();
	CreatePropertyWidget();
	AnimationModifiers = SNew(SMontageGraphAnimationModifiers);

	// Initialize the asset editor and spawn nothing (dummy layout)
	constexpr bool bCreateDefaultStandaloneMenu = true;
	constexpr bool bCreateDefaultToolbar        = true;

	FAssetEditorToolkit::InitAssetEditor(Mode,
		InitToolkitHost,
		FName(TEXT("MontageGraphEditor")),
		FTabManager::FLayout::NullLayout,
		// StandaloneDefaultLayout,
		bCreateDefaultStandaloneMenu,
		bCreateDefaultToolbar,
		GraphBeingEdited);

	UMontageEdGraph* MontageEdGraph = Cast<UMontageEdGraph>(GraphBeingEdited->EditorGraph);
	check(MontageEdGraph);

	Debugger = MakeShared<FMontageGraphDebugger>();
	Debugger->Setup(GraphBeingEdited, SharedThis(this));
	MontageEdGraph->Debugger = Debugger;

	FMontageGraphDelegates::OnGraphRecompiled.AddSP(this, &FMontageGraphEditor::HandleGraphRecompiled);

	if (!ToolbarBuilder.IsValid())
	{
		ToolbarBuilder = MakeShareable(new FMontageGraphEditorToolbar(SharedThis(this)));
	}

	AddApplicationMode(
		FMontageGraphEditorModes::Rules,
		MakeShareable(new FMontageGraphEditorMode_Selection(SharedThis(this))));

	SetCurrentMode(FMontageGraphEditorModes::Rules);

	// extend menus and toolbar
	AddPersonaToolbar();
	RegenerateMenusAndToolbars();

	bEditorInitialized = true;
}

void FMontageGraphEditor::CreateInternalWidgets()
{
	SGraphEditor::FGraphEditorEvents InEvents;
	InEvents.OnSelectionChanged = SGraphEditor::FOnSelectionChanged::CreateSP(
		this, &FMontageGraphEditor::OnGraphSelectionChanged);
	InEvents.OnTextCommitted     = FOnNodeTextCommitted::CreateSP(this, &FMontageGraphEditor::OnNodeTitleCommitted);

	UEdGraph* EditorGraph = GraphBeingEdited->EditorGraph;
	check(EditorGraph);

	FGraphAppearanceInfo AppearanceInfo;
	AppearanceInfo.CornerText = FText::FromString(GraphBeingEdited->GetName());

	// Make full graph editor
	const bool bGraphIsEditable = EditorGraph->bEditable;
	GraphEditorView             = SNew(SGraphEditor)
		.AdditionalCommands(DefaultCommands)
		.IsEditable(true)
		.Appearance(AppearanceInfo)
		.GraphToEdit(EditorGraph)
		.GraphEvents(InEvents)
		.AutoExpandActionMenu(true)
		.ShowGraphStateOverlay(true);

	TimelineController = MakeShareable(new FDopeSheetController);
	TimelineController->OnSectionSelected.AddSP(SharedThis(this), &FMontageGraphEditor::OnSectionSelected);
	TimelineController->OnTimeChanged.AddSP(SharedThis(this), &FMontageGraphEditor::HandlePlayHeadTimeChanged);

	// No OnUpdateNodes hook, and no graph handed to the dope sheet: every edit queues its own scoped
	// rebuild from the model (UDopeSheetTrackBase::NotifyTrackPropertiesChanged,
	// UMGEdNode_Montage::NotifyTracksChanged), so a change bakes whether or not any widget is alive to
	// hear it.  Routing it through the dope sheet made the bake depend on which tracks the widget had
	// bound, and a track added after the node was selected was never one of them.
	AnimDopeSheet = SNew(SMontageGraphDopeSheet, TimelineController);

	// setup filtering
	FAssetPickerConfig AssetPickerConfig;
	AssetPickerConfig.Filter.ClassPaths.Add(UAnimMontage::StaticClass()->GetClassPathName());
	AssetPickerConfig.Filter.ClassPaths.Add(UAnimSequence::StaticClass()->GetClassPathName());
	AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;

	AssetPickerConfig.bCanShowClasses            = true;
	AssetPickerConfig.bShowBottomToolbar         = true;
	AssetPickerConfig.bAddFilterUI               = true;
	AssetPickerConfig.SelectionMode              = ESelectionMode::Single;
	AssetPickerConfig.DefaultFilterMenuExpansion = EAssetTypeCategories::Animation;
	AssetPickerConfig.OnShouldFilterAsset        = FOnShouldFilterAsset::CreateSP(this, &FMontageGraphEditor::OnShouldFilterAsset);
	AssetPickerConfig.bShowPathInColumnView = false;
	AssetPickerConfig.bShowTypeInColumnView = false;
	// The list shows names only: every fixed column and every animation registry tag starts hidden.
	TArray<FString>& Hidden = AssetPickerConfig.HiddenColumnNames;
	Hidden.Append({
		ContentBrowserItemAttributes::ItemDiskSize.ToString(),
		ContentBrowserItemAttributes::VirtualizedData.ToString(),
		TEXT("Path"),
		TEXT("Class"),
		TEXT("RevisionControl"),
	});

	UObject* SequenceCDO = GetMutableDefault<UAnimSequence>();
	FAssetRegistryTagsContextData SequenceTags(SequenceCDO, EAssetRegistryTagsCaller::Uncategorized);
	SequenceCDO->GetAssetRegistryTags(SequenceTags);
	for (const auto& Entry : SequenceTags.Tags)
	{
		Hidden.Add(Entry.Key.ToString());
	}

	const FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

	AssetBrowserBox = SNew(SBox)
	[
		ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
	];

}

void FMontageGraphEditor::OnSectionSelected(TArray<UObject*> Objects)
{
	SelectedCollisionWindows.Reset();
	for (UObject* Object : Objects)
	{
		if (UMotionTrackCollisionSegment* Window = Cast<UMotionTrackCollisionSegment>(Object))
		{
			SelectedCollisionWindows.Add(Window);
		}
	}

	if (Objects.IsEmpty())
	{
		return;
	}

	// A window's shape lives on the weapon's physics asset (or the fighter's own), so selecting one opens
	// its timing and mount here and nothing in the viewport to drag: edit bodies in PhAT.
	DetailsView->SetObjects(Objects);
}

TStatId FMontageGraphEditor::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FMontageGraphEditor, STATGROUP_Tickables);
}

void FMontageGraphEditor::Tick(float DeltaTime)
{
	if (bClosed || !PersonaToolkit.IsValid())
	{
		return;
	}

	// Advanced here rather than by a widget, so playback keeps its pace whether or not the dope sheet is on
	// screen.  The pose is re-applied every tick even when paused: a re-bake can re-initialise the preview
	// instance under a parked playhead.
	bool bPlaying = false;
	float PlayHeadTime = 0.f;
	if (TimelineController.IsValid())
	{
		TimelineController->TickPlayback(DeltaTime);
		bPlaying     = TimelineController->GetPlaybackMode() != EPlaybackMode::Stopped;
		PlayHeadTime = TimelineController->GetPlayHeadTime();
	}
	const bool bPosed = SyncPreviewToPlayhead();
	const bool bDrew  = DrawCollisionPreview();

	const bool bPlayHeadMoved = PlayHeadTime != LastTickPlayHeadTime;
	LastTickPlayHeadTime = PlayHeadTime;

	// A realtime viewport redraws itself.  Otherwise redraw only when something changed, and once more on the
	// tick after: a pose set here reaches the mesh on the preview scene's own tick.
	if (bPosed || bPlaying || bPlayHeadMoved)
	{
		RedrawTicks = 2;
	}
	const FEditorViewportClient* ViewportClient = GetViewportClient();
	if ((RedrawTicks > 0 || bDrew) && !(ViewportClient && ViewportClient->IsRealtime()))
	{
		GetPersonaToolkit()->GetPreviewScene()->InvalidateViews();
	}
	RedrawTicks = FMath::Max(RedrawTicks - 1, 0);
}

void FMontageGraphEditor::HandleGraphRecompiled(UMontageGraph* Graph)
{
	if (Graph == GraphBeingEdited)
	{
		RedrawTicks = 2;
	}
}

FEditorViewportClient* FMontageGraphEditor::GetViewportClient() const
{
	const TSharedPtr<IPersonaViewport> Viewport = PersonaViewport.Pin();
	return Viewport.IsValid() ? &Viewport->GetViewportClient() : nullptr;
}

void FMontageGraphEditor::OnClose()
{
	// The mode outlives this toolkit in the viewport's mode tools; it must not keep a pointer back to it.
	bClosed = true;
	ReleaseCollisionEditMode();
	PersonaViewport.Reset();
	FPersonaAssetEditorToolkit::OnClose();
}

void FMontageGraphEditor::AddPersonaToolbar()
{
	// If the ToolbarExtender is valid, remove it before rebuilding it
	if (ToolbarExtender.IsValid())
	{
		RemoveToolbarExtender(ToolbarExtender);
		ToolbarExtender.Reset();
	}

	FName              ParentName;
	static const FName MenuName = GetToolMenuToolbarName(ParentName);

	UToolMenu*            ToolMenu = UToolMenus::Get()->ExtendMenu(MenuName);
	const FToolMenuInsert SectionInsertLocation("Asset", EToolMenuInsertType::After);

	ToolMenu->AddDynamicSection("Persona", FNewToolMenuDelegate::CreateLambda([](UToolMenu* InToolMenu) {
		FPersonaModule&                             PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
		FPersonaModule::FCommonToolbarExtensionArgs Args;
		Args.bReferencePose = true;
		PersonaModule.AddCommonToolbarExtensions(InToolMenu, Args);
	}), SectionInsertLocation);

	ToolbarExtender = MakeShareable(new FExtender);
	ToolbarExtender->AddToolBarExtension(
		"Asset",
		EExtensionHook::After,
		GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& ParentToolbarBuilder) {
				// Second toolbar on right side
				FPersonaModule&                PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
				TSharedRef<class IAssetFamily> AssetFamily   = PersonaModule.CreatePersonaAssetFamily(GraphBeingEdited);
				AddToolbarWidget(PersonaModule.CreateAssetFamilyShortcutWidget(SharedThis(this), AssetFamily));
			}
			));
	AddToolbarExtender(ToolbarExtender);
}

TSharedRef<SWidget> FMontageGraphEditor::OnGetDebuggerActorsMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	if (Debugger.IsValid())
	{
		const TWeakPtr<FMontageGraphDebugger> WeakDebugger = Debugger;

		TArray<UMontageGraphComponent*> MatchingInstances;
		Debugger->GetMatchingInstances(MatchingInstances);

		for (auto MatchingInstance : MatchingInstances)
		{
			AActor*                MatchingActor = MatchingInstance->GetOwner();
			TWeakObjectPtr<AActor> InstancePtr   = MatchingActor;

			FUIAction ItemAction(FExecuteAction::CreateLambda([InstancePtr, WeakDebugger]() {
				if (const TSharedPtr<FMontageGraphDebugger> Pinned = WeakDebugger.Pin())
				{
					Pinned->OnInstanceSelectedInDropdown(InstancePtr.Get());
				}
			}));

			const FText InstanceName = FText::FromString(Debugger->GetActorLabel(MatchingActor));
			MenuBuilder.AddMenuEntry(InstanceName, TAttribute<FText>(),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimMontage"),
				ItemAction);
		}

		// Failsafe when no components match
		if (MatchingInstances.Num() == 0)
		{
			const FText            ActorDesc = LOCTEXT("NoMatchForDebug", "Can't find matching actors");
			TWeakObjectPtr<AActor> InstancePtr;

			FUIAction ItemAction(FExecuteAction::CreateLambda([InstancePtr, WeakDebugger]() {
				if (const TSharedPtr<FMontageGraphDebugger> Pinned = WeakDebugger.Pin())
				{
					Pinned->OnInstanceSelectedInDropdown(InstancePtr.Get());
				}
			}));
			MenuBuilder.AddMenuEntry(ActorDesc, TAttribute<FText>(), FSlateIcon(), ItemAction);
		}
	}

	return MenuBuilder.MakeWidget();
}

FText FMontageGraphEditor::GetDebuggerActorDesc() const
{
	if (Debugger.IsValid())
	{
		return FText::FromString(Debugger->GetDebuggedInstanceDesc());
	}
	return LOCTEXT("NoDebugObject", "No debug object");
}

bool FMontageGraphEditor::IsDebuggerReady() const
{
	return Debugger.IsValid() && Debugger->IsDebuggerReady();
}

bool FMontageGraphEditor::IsPIESimulating() const
{
	return GEditor->bIsSimulatingInEditor || GEditor->PlayWorld;
}

void FMontageGraphEditor::CreateDefaultCommands()
{
	if (DefaultCommands.IsValid())
	{
		return;
	}

	DefaultCommands = MakeShareable(new FUICommandList);

	// Common generic commands
	DefaultCommands->MapAction(
		FGenericCommands::Get().SelectAll,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::SelectAllNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanSelectAllNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::DeleteSelectedNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanDeleteNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Copy,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::CopySelectedNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanCopyNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Cut,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::CutSelectedNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanCutNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Paste,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::PasteNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanPasteNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::DuplicateNodes),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanDuplicateNodes)
		);

	DefaultCommands->MapAction(
		FGenericCommands::Get().Rename,
		FExecuteAction::CreateSP(this, &FMontageGraphEditor::OnRenameNode),
		FCanExecuteAction::CreateSP(this, &FMontageGraphEditor::CanRenameNodes)
		);

	DefaultCommands->MapAction(
		FGraphEditorCommands::Get().CreateComment,
		FExecuteAction::CreateRaw(this, &FMontageGraphEditor::OnCreateComment),
		FCanExecuteAction::CreateRaw(this, &FMontageGraphEditor::CanCreateComment)
		);
}

void FMontageGraphEditor::BindToolkitCommands()
{
	// Space plays and pauses from anywhere in the editor, as in Persona's own editors -- but through the dope
	// sheet's controller rather than the preview scene, which no longer owns playback.
	GetToolkitCommands()->MapAction(FPersonaCommonCommands::Get().TogglePlay,
		FExecuteAction::CreateSP(this, &FMontageGraphEditor::TogglePlayback));
}

void FMontageGraphEditor::HandlePreviewSceneCreated(
	const TSharedRef<IPersonaPreviewScene>& InPersonaPreviewScene)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	// The ground the preview character stands on, and what collision traces land on: the engine's plane
	// under its world-grid material, so the plugin ships no preview content of its own.
	UStaticMesh* FloorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* GroundMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
	check(FloorMesh);
	check(GroundMaterial);

	UWorld* World = InPersonaPreviewScene->GetWorld();
	if (World)
	{
		World->bAllowAudioPlayback = false;

		// The plane is 100 cm square; 40x is a 40 m floor.
		FTransform GroundTransform = FTransform::Identity;
		GroundTransform.SetScale3D(FVector(40.f));

		AStaticMeshActor* GroundActor = World->SpawnActor<AStaticMeshActor>(
			AStaticMeshActor::StaticClass(), GroundTransform);
		GroundActor->SetFlags(RF_Transient);
		GroundActor->GetStaticMeshComponent()->SetStaticMesh(FloorMesh);
		GroundActor->GetStaticMeshComponent()->SetMaterial(0, GroundMaterial);
		GroundActor->SetMobility(EComponentMobility::Static);
		GroundActor->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		GroundActor->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		GroundActor->GetStaticMeshComponent()->bSelectable = false;

		WeakGroundActorPtr = GroundActor;
	}

	AAnimationEditorPreviewActor* Actor = InPersonaPreviewScene->GetWorld()->SpawnActor<AAnimationEditorPreviewActor>(
		AAnimationEditorPreviewActor::StaticClass(), FTransform::Identity);
	Actor->SetFlags(RF_Transient);
	InPersonaPreviewScene->SetActor(Actor);

	// Create the preview component
	UDebugSkelMeshComponent* EditorSkelComp = NewObject<UDebugSkelMeshComponent>(Actor);
	EditorSkelComp->SetSkeletalMesh(InPersonaPreviewScene->GetPersonaToolkit()->GetPreviewMesh());
	InPersonaPreviewScene->SetPreviewMeshComponent(EditorSkelComp);
	bool bWasCreated = false;
	InPersonaPreviewScene->AddComponent(EditorSkelComp, FTransform::Identity);

	// set root component, so we can attach to it. 
	Actor->SetRootComponent(EditorSkelComp);
	EditorSkelComp->bSelectable = false;
	EditorSkelComp->MarkRenderStateDirty();
	
	

	UMontageGraphComponent* MontageGraphComponent = NewObject<UMontageGraphComponent>(Actor);
	MontageGraphComponent->Init(EditorSkelComp->GetAnimInstance());
	MontageGraphComponent->SetGraph(GraphBeingEdited);
	
	InPersonaPreviewScene->AddComponent(MontageGraphComponent, FTransform::Identity, true);
	InPersonaPreviewScene->SetAllowMeshHitProxies(false);
	InPersonaPreviewScene->SetAdditionalMeshesSelectable(false);


}

void FMontageGraphEditor::HandleOnPreviewSceneSettingsCustomized(IDetailLayoutBuilder& DetailLayoutBuilder)
{
}

void FMontageGraphEditor::HandlePreviewMeshChanged(USkeletalMesh* Old, USkeletalMesh* New)
{
	GraphBeingEdited->SetPreviewMesh(New);
	RedrawTicks = 2;

	// A graph opened without a preview mesh has no skeleton to build an editable skeleton from, so it comes up
	// without a skeleton tree. Once a mesh gives us one, reopen so the toolkit rebuilds around it. Persona does
	// the same in FPersonaToolkit::SetPreviewMesh when the skeleton itself changes.
	if (bEditorInitialized && New && New->GetSkeleton() && PersonaToolkit.IsValid()
		&& !PersonaToolkit->GetEditableSkeleton().IsValid())
	{
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		UMontageGraph*         AssetToReopen        = GraphBeingEdited;
		AssetEditorSubsystem->CloseAllEditorsForAsset(AssetToReopen);
		AssetEditorSubsystem->OpenEditorForAsset(AssetToReopen);
	}
}

void FMontageGraphEditor::HandleSkeletonTreeSelectionChanged(
	const TArrayView<TSharedPtr<ISkeletonTreeItem>>& InSelectedItems,
	ESelectInfo::Type                               InSelectInfo)
{
	if (DetailsView.IsValid())
	{
		TArray<UObject*> Objects;
		Algo::TransformIf(InSelectedItems, Objects,
			[](const TSharedPtr<ISkeletonTreeItem>& InItem) { return InItem->GetObject() != nullptr; },
			[](const TSharedPtr<ISkeletonTreeItem>& InItem) { return InItem->GetObject(); });
		DetailsView->SetObjects(Objects);
	}
}

TSharedRef<SDockTab> FMontageGraphEditor::SpawnTab_Details(const FSpawnTabArgs& SpawnTabArgs) const
{
	check(SpawnTabArgs.GetTabId() == DetailsTabID);

	const auto* IconBrush = FAppStyle::GetBrush(TEXT("GenericEditor.Tabs.Properties"));

	TSharedRef<SDockTab> NewTab = SNew(SDockTab)
		.Label(LOCTEXT("MontageGraphDetailsTitle",
			"Details"))
		.TabColorScale(GetTabColorScale())
		[

			DetailsView.ToSharedRef()
		];

	NewTab->SetTabIcon(IconBrush);

	return NewTab;
}

TSharedRef<SDockTab> FMontageGraphEditor::SpawnTab_AnimTimeline(const FSpawnTabArgs& SpawnTabArgs)
{
	check(SpawnTabArgs.GetTabId() == FMontageGraphEditor::AnimTimelineTabID);

	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("MontageGraphAnimTimelineTab_Title", "Montage Timeline"));

	if (AnimDopeSheet.IsValid())
	{
		SpawnedTab->SetContent(AnimDopeSheet.ToSharedRef());
	}

	return SpawnedTab;
}

TSharedRef<SDockTab> FMontageGraphEditor::SpawnTab_AssetBrowser(const FSpawnTabArgs& SpawnTabArgs)
{
	check(SpawnTabArgs.GetTabId() == FPersonaTabs::AssetBrowserID);

	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("MontageGraphAnimAssetBrowserTab_Title", "Animation Asset Browser"));

	if (AssetBrowserBox.IsValid())
	{
		SpawnedTab->SetContent(AssetBrowserBox.ToSharedRef());
	}

	return SpawnedTab;
}

TSharedRef<SDockTab> FMontageGraphEditor::SpawnTab_GraphViewport(const FSpawnTabArgs& SpawnTabArgs)
{
	check(SpawnTabArgs.GetTabId() == FMontageGraphEditor::GraphViewportTabID);

	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("MontageGraphViewportTab_Title", "GraphViewport"));

	if (GraphEditorView.IsValid())
	{
		SpawnedTab->SetContent(GraphEditorView.ToSharedRef());
	}

	return SpawnedTab;
}

void FMontageGraphEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = TabManager->AddLocalWorkspaceMenuCategory(LOCTEXT(
		"WorkspaceMenu_MontageGraphEditor",
		"Montage Graph Editor"));
	TSharedRef<FWorkspaceItem> WorkspaceMenuCategoryRef = WorkspaceMenuCategory.
		ToSharedRef();
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	InTabManager->RegisterTabSpawner(AnimationModifiersTabID,
		FOnSpawnTab::CreateSP(this, &FMontageGraphEditor::SpawnTab_AnimationModifiers))
		.SetDisplayName(LOCTEXT("AnimationModifiersTab", "Animation Modifiers"))
		.SetGroup(WorkspaceMenuCategoryRef)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

	InTabManager->RegisterTabSpawner(FMontageGraphEditor::GraphViewportTabID,
					FOnSpawnTab::CreateSP(this, &FMontageGraphEditor::SpawnTab_GraphViewport))
				.SetDisplayName(LOCTEXT("MontageGraphViewportTab", "GraphViewport"))
				.SetGroup(WorkspaceMenuCategoryRef)
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x"));

	InTabManager->RegisterTabSpawner(FPersonaTabs::AssetBrowserID,
					FOnSpawnTab::CreateSP(this, &FMontageGraphEditor::SpawnTab_AssetBrowser))
				.SetDisplayName(LOCTEXT("MontageGraphAssetBrowserTab", "AssetBrowser"))
				.SetGroup(WorkspaceMenuCategoryRef)
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"));

	InTabManager->RegisterTabSpawner(FMontageGraphEditor::AnimTimelineTabID,
					FOnSpawnTab::CreateSP(this, &FMontageGraphEditor::SpawnTab_AnimTimeline))
				.SetDisplayName(LOCTEXT("MontageGraphAnimTimelineTab", "AnimTimeline"))
				.SetGroup(WorkspaceMenuCategoryRef)
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x"));

	InTabManager->RegisterTabSpawner(FMontageGraphEditor::DetailsTabID,
					FOnSpawnTab::CreateSP(this, &FMontageGraphEditor::SpawnTab_Details))
				.SetDisplayName(LOCTEXT("MontageGraphDetailsTab", "PropertyDetails"))
				.SetGroup(WorkspaceMenuCategoryRef)
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
}

void FMontageGraphEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	InTabManager->UnregisterTabSpawner(AnimationModifiersTabID);
	InTabManager->UnregisterTabSpawner(GraphViewportTabID);
	InTabManager->UnregisterTabSpawner(FPersonaTabs::AssetBrowserID);
	InTabManager->UnregisterTabSpawner(AnimTimelineTabID);
	InTabManager->UnregisterTabSpawner(DetailsTabID);
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
}

TSharedRef<SDockTab> FMontageGraphEditor::SpawnTab_AnimationModifiers(const FSpawnTabArgs& SpawnTabArgs) const
{
	return SNew(SDockTab).Label(LOCTEXT("AnimationModifiersTitle", "Animation Modifiers"))
		[AnimationModifiers.ToSharedRef()];
}

void FMontageGraphEditor::OpenAnimationModifiers()
{
	AnimationModifiers->SetSelectedNodes(GetSelectedNodes().Array());
	TabManager->TryInvokeTab(AnimationModifiersTabID);
}

FText FMontageGraphEditor::GetBaseToolkitName() const
{
	return LOCTEXT("MontageGraphEditorAppLabel", "Montage Graph Editor");
}

FText FMontageGraphEditor::GetToolkitName() const
{
	const TArray<UObject*>& EditingObjs = GetEditingObjects();
	check(EditingObjs.Num() > 0);

	const UObject* EditingObject = EditingObjs[0];
	check(EditingObject);

	FFormatNamedArguments Args;
	Args.Add(TEXT("MontageGraphName"), FText::FromString(EditingObject->GetName()));
	Args.Add(TEXT("DirtyState"), EditingObject->GetOutermost()->IsDirty()
									 ? FText::FromString(TEXT("*"))
									 : FText::GetEmpty());
	return FText::Format(LOCTEXT("MontageGraphAssetEditorToolkitName", "{MontageGraphName}{DirtyState}"), Args);
}

bool FMontageGraphEditor::OnShouldFilterAsset(const FAssetData& InAssetData)
{
	if (PersonaToolkit.IsValid())
	{
		if (InAssetData.IsInstanceOf(UAnimationAsset::StaticClass()))
		{
			if (auto Mesh = GetPersonaToolkit()->GetPreviewMesh())
			{
				const USkeleton* DesiredSkeleton = Mesh->GetSkeleton();
				if (DesiredSkeleton)
				{
					return !DesiredSkeleton->IsCompatibleForEditor(InAssetData);
				}
			}

		}
	}

	return false;
}

void FMontageGraphEditor::FlushPendingRebuilds()
{
	if (!GraphBeingEdited)
	{
		return;
	}

	if (auto Graph{CastChecked<UMontageEdGraph>(GraphBeingEdited->EditorGraph)})
	{
		// Drain what is queued instead of re-baking the whole graph.
		//
		// Ctrl+S used to cost a full 27-node rebake regardless of what had changed, which is the
		// reported "open the graph and press save to rebake" workflow.  Every edit now schedules its
		// own scoped rebuild, so by the time a save happens there is usually nothing pending at all
		// -- and if a debounce window is still open, this closes it so the asset never goes to disk
		// holding a bake that a pending tick was about to replace.
		Graph->FlushPendingRebuilds();
	}
}

void FMontageGraphEditor::SaveAsset_Execute()
{
	if (GraphBeingEdited)
	{
		FlushPendingRebuilds();
		FMontageGraphPayloadPackages::DeleteOrphanedPayloadPackages(GraphBeingEdited);
		SaveDirtyPayloadPackages();
	}

	FAssetEditorToolkit::SaveAsset_Execute();
}

void FMontageGraphEditor::SaveDirtyPayloadPackages() const
{
	// The toolkit saves the graph's own package and nothing else, but a bake writes into one generated
	// package per node.  Saving the graph alone put a compiled table on disk whose payload changes existed
	// only in memory: right in PIE, stale in every cook.
	//
	// Dirty ones only.  They are LFS-lockable read-only files, and offering a clean one would ask for it to
	// be made writable for nothing.
	const UPackage* GraphPackage = GraphBeingEdited ? GraphBeingEdited->GetOutermost() : nullptr;
	if (!GraphPackage)
	{
		return;
	}

	TArray<UPackage*> PayloadPackages;
	for (const FMGCompiledNode& Node : GraphBeingEdited->CompiledNodes)
	{
		const UAnimMontage* Montage = Node.Montage.Get();
		UPackage* Package = Montage ? Montage->GetOutermost() : nullptr;
		if (Package && Package != GraphPackage && Package->IsDirty())
		{
			PayloadPackages.AddUnique(Package);
		}
	}

	if (!PayloadPackages.IsEmpty())
	{
		FEditorFileUtils::PromptForCheckoutAndSave(PayloadPackages, /*bCheckDirty=*/true, /*bPromptToSave=*/false);
	}
}

void FMontageGraphEditor::OnFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent)
{
	// The edited node's PostEditChangeProperty queues whatever rebuild the edit needs; this only redraws it.
	if (GraphEditorView)
	{
		for (UObject* Object : GraphEditorView->GetSelectedNodes())
		{
			if (UEdGraphNode* Node = Cast<UEdGraphNode>(Object))
			{
				GraphEditorView->RefreshNode(*Node);
			}
		}
	}
	RedrawTicks = 2;
}

void FMontageGraphEditor::CreatePropertyWidget()
{
	FDetailsViewArgs Args;
	Args.bUpdatesFromSelection  = false;
	Args.bLockable              = false;
	Args.bAllowSearch           = true;
	Args.NameAreaSettings       = FDetailsViewArgs::ActorsUseNameArea;
	Args.bHideSelectionTip      = true;
	Args.NotifyHook             = this;
	Args.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Show;

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView                           = PropertyModule.CreateDetailView(Args);
	DetailsView->SetObject(GraphBeingEdited);
	DetailsView->OnFinishedChangingProperties().AddSP(
		this, &FMontageGraphEditor::OnFinishedChangingProperties);
}

void FMontageGraphEditor::TogglePlayback()
{
	if (TimelineController.IsValid())
	{
		TimelineController->TogglePlayback();
	}
}

void FMontageGraphEditor::HandlePlayHeadTimeChanged(float NewTime)
{
	SyncPreviewToPlayhead();
}

bool FMontageGraphEditor::SyncPreviewToPlayhead()
{
	UDebugSkelMeshComponent* const MeshComponent = PersonaToolkit.IsValid() ? PersonaToolkit->GetPreviewMeshComponent() : nullptr;
	if (!MeshComponent || !SelectedMontage || !TimelineController.IsValid())
	{
		return false;
	}

	// Only ever our own montage.  Anything else on the preview was put there on purpose -- Persona's
	// reference pose toggle, for one -- and is left alone until it gives the montage back.
	UAnimPreviewInstance* const PreviewInstance = MeshComponent->IsPreviewOn() ? MeshComponent->PreviewInstance.Get() : nullptr;
	if (!PreviewInstance || PreviewInstance->GetCurrentAsset() != SelectedMontage.Get())
	{
		return false;
	}

	// A re-bake runs InitAnim on every instance holding the montage, which can leave the preview without a
	// montage instance to position.  Setting the asset again starts a new one.
	const bool bRestarted = PreviewInstance->GetActiveMontageInstance() == nullptr;
	if (bRestarted)
	{
		PreviewInstance->SetAnimationAsset(SelectedMontage.Get(), /*bIsLooping=*/false);
	}

	// Held, never advanced.  Setting the asset starts the montage playing, and so does selecting a node.
	if (PreviewInstance->IsPlaying())
	{
		PreviewInstance->SetPlaying(false);
	}

	const float MontageTime = FMath::Clamp(TimelineController->GetPlayHeadTime(), 0.f, static_cast<float>(SelectedMontage->GetPlayLength()));
	const float PreviewTime = PreviewInstance->GetCurrentTime();
	if (bRestarted || !FMath::IsNearlyEqual(PreviewTime, MontageTime))
	{
		// Notifies fire for time actually played forward, as they did while the montage advanced itself --
		// not for scrubs, steps, jumps, reverse play or a loop wrapping round.
		const bool bFireNotifies = !bRestarted && MontageTime > PreviewTime
			&& TimelineController->GetPlaybackMode() == EPlaybackMode::PlayingForward;
		PreviewInstance->SetPosition(MontageTime, bFireNotifies);
		return true;
	}
	return false;
}

void FMontageGraphEditor::HandleViewportCreated(const TSharedRef<IPersonaViewport>& InViewport)
{
	PersonaViewport = InViewport;

	InViewport->AddOverlayWidget(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.Padding(4)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2)
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "ToggleButtonCheckBox")
				.IsChecked_Lambda([this]() { return bShowCollisionShapes ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState InState)
				{
					// Only what is drawn changes here; the overlay brings its picking/gizmo mode up and down
					// with it on the next tick (SyncCollisionEditMode).
					bShowCollisionShapes = InState == ECheckBoxState::Checked;
				})
				.ToolTipText(LOCTEXT("CollisionShapesToggleTip",
					"Show every collision window the playhead is inside.\n"
					"Off: only the windows selected in the dope sheet (or every window of a selected collision track).\n"
					"Click a body in the viewport to select its window."))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Visible"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4, 0, 0, 0)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("Collision", "Collision"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2)
			[
				SNew(SComboButton)
				.HasDownArrow(false)
				.ToolTipText(LOCTEXT("CollisionVisSettingsTip", "Collision Visualization Settings"))
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnGetMenuContent(this, &FMontageGraphEditor::BuildCollisionVisSettingsMenu)
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Settings"))
				]
			]
		]
	);
}

void FMontageGraphEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(GraphBeingEdited);
	Collector.AddReferencedObject(SelectedMontage);
	Collector.AddReferencedObject(CollisionDebugComponent);
}

void FMontageGraphEditor::CreateEditorGraph()
{
	if (!GraphBeingEdited)
	{
		return;
	}

	if (!GraphBeingEdited)
	{
		GraphBeingEdited = NewObject<UMontageGraph>(GraphBeingEdited,
			UMontageGraph::StaticClass(),
			FName("MontageGraph"));
	}

	if (!GraphBeingEdited->EditorGraph)
	{
		//Create New Montage Graph
		GraphBeingEdited->EditorGraph = FBlueprintEditorUtils::CreateNewGraph(
			GraphBeingEdited,
			FName("MontageEdGraph"),
			UMontageEdGraph::StaticClass(),
			UMontageGraphSchema::StaticClass()
			);
		GraphBeingEdited->EditorGraph->bAllowRenaming = false;
		GraphBeingEdited->EditorGraph->bAllowDeletion = false;

		// Give the schema a chance to fill out any required nodes (like the entry node)
		const UEdGraphSchema* GraphSchema = GraphBeingEdited->EditorGraph->GetSchema();
		GraphSchema->CreateDefaultNodesForGraph(*GraphBeingEdited->EditorGraph);
	}
}

FGraphPanelSelectionSet FMontageGraphEditor::GetSelectedNodes() const
{
	FGraphPanelSelectionSet CurrentSelection;
	if (GraphEditorView.IsValid())
	{
		CurrentSelection = GraphEditorView->GetSelectedNodes();
	}

	return CurrentSelection;
}

void FMontageGraphEditor::SelectAllNodes() const
{
	if (GraphEditorView.IsValid())
	{
		GraphEditorView->SelectAllNodes();
	}
}

bool FMontageGraphEditor::CanSelectAllNodes()
{
	return true;
}

// ReSharper disable once CppMemberFunctionMayBeConst
void FMontageGraphEditor::OnGraphSelectionChanged(const TSet<UObject*>& NewSelection)
{
	if (AnimationModifiers.IsValid())
	{
		AnimationModifiers->SetSelectedNodes(NewSelection.Array());
	}

	TArray<UObject*>          SelectedObjects;
	TArray<UMGEdNode_Montage*> SelectedMontageNodes;

	for (UObject* Selection : NewSelection)
	{
		// Exactly once.  This used to add every UMGEdNode a SECOND time after a redundant cast, which
		// made the details panel run a multi-object edit over one object listed twice — and a
		// multi-object edit applies each change once per object, so "Add Element" on an array
		// property appended two entries per click.
		SelectedObjects.Add(Selection);

		if (UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Selection))
		{
			SelectedMontageNodes.Add(MontageNode);
		}
	}

	// Set preview montage from first selected montage node
	if (SelectedMontageNodes.Num() > 0)
	{
		UMGEdNode_Montage* FirstMontageNode = SelectedMontageNodes[0];
		SelectedMontageNode = FirstMontageNode;
		// Found by authoring pointer: compiled indices come from the graph's shape, not from any id
		// stored on the node.
		const FMGCompiledNode* Compiled = GraphBeingEdited->CompiledNodes.FindByPredicate(
			[&](const FMGCompiledNode& N) { return N.AuthoringNode == FirstMontageNode->RuntimeNode; });

		if (Compiled)
		{
			// Blocking-loads when the payload is not resident. Correct here: the designer just clicked
			// the node and is waiting for its preview either way.
			UAnimMontage* const NewMontage = Compiled->Montage.LoadSynchronous();
			if (NewMontage != SelectedMontage)
			{
				SelectedMontage = NewMontage;

				// Selecting a node shows it; it does not play it.  The preview scene starts the montage it is
				// given, and SyncPreviewToPlayhead below parks it on the playhead the dope sheet already has.
				TimelineController->Pause();
				GetPersonaToolkit()->GetPreviewScene()->SetPreviewAnimationAsset(SelectedMontage);
			}
			if (auto World = GetPersonaToolkit()->GetPreviewScene()->GetWorld())
			{
				World->bAllowAudioPlayback = false;
			}
		}
	}
	else
	{
		SelectedMontageNode = nullptr;
	}

	if (SelectedObjects.Num() > 0)
	{
		DetailsView->SetObjects(SelectedObjects);

		if (SelectedMontageNodes.Num() > 0 && AnimDopeSheet.IsValid())
		{
			if (SelectedMontageNodes.Num() == 1)
			{
				AnimDopeSheet->SetSelection(SelectedMontageNodes[0]);
			}
			else
			{
				// Build set of selected montage runtime nodes for quick lookup
				TSet<UMGNode*> SelectedRuntimeNodes;
				TMap<UMGNode*, UMGEdNode_Montage*> RuntimeToEdNode;
				for (UMGEdNode_Montage* MontageNode : SelectedMontageNodes)
				{
					if (MontageNode->RuntimeNode)
					{
						SelectedRuntimeNodes.Add(MontageNode->RuntimeNode);
						RuntimeToEdNode.Add(MontageNode->RuntimeNode, MontageNode);
					}
				}

				// Find roots: nodes with no parent in the selected set
				TArray<UMGEdNode_Montage*> Roots;
				for (UMGEdNode_Montage* MontageNode : SelectedMontageNodes)
				{
					if (!MontageNode->RuntimeNode)
					{
						continue;
					}
					bool bHasSelectedParent = false;
					for (UMGNode* Parent : MontageNode->RuntimeNode->ParentNodes)
					{
						if (SelectedRuntimeNodes.Contains(Parent))
						{
							bHasSelectedParent = true;
							break;
						}
					}
					if (!bHasSelectedParent)
					{
						Roots.Add(MontageNode);
					}
				}

				// Walk from each root through children to build ordered chains
				TSet<UMGEdNode_Montage*> Visited;
				TArray<TArray<UMGEdNode_Montage*>> Chains;
				for (UMGEdNode_Montage* Root : Roots)
				{
					if (Visited.Contains(Root))
					{
						continue;
					}

					TArray<UMGEdNode_Montage*> Chain;
					UMGEdNode_Montage* Current = Root;
					while (Current && !Visited.Contains(Current))
					{
						Visited.Add(Current);
						Chain.Add(Current);

						// Find next child in selected set
						UMGEdNode_Montage* Next = nullptr;
						for (UMGNode* Child : Current->RuntimeNode->ChildrenNodes)
						{
							if (SelectedRuntimeNodes.Contains(Child))
							{
								UMGEdNode_Montage** Found = RuntimeToEdNode.Find(Child);
								if (Found && !Visited.Contains(*Found))
								{
									Next = *Found;
									break;
								}
							}
						}
						Current = Next;
					}
					Chains.Add(Chain);
				}

				AnimDopeSheet->SetMultiSelection(Chains);
			}
			AnimDopeSheet->SetVisibility(EVisibility::Visible);
		}
	}
	else
	{
		DetailsView->SetObject(GraphBeingEdited);
		if (AnimDopeSheet.IsValid())
		{
			AnimDopeSheet->SetMultiSelection({});
		}
	}
	RedrawTicks = 2;

	// The new selection's sections may not reach the old playhead.  Posed now rather than on the next tick,
	// so the viewport never shows a frame of the new montage playing from its start.
	TimelineController->ClampPlayHeadToPlaybackRange();
	SyncPreviewToPlayhead();
}

void FMontageGraphEditor::OnNodeTitleCommitted(const FText& NewText, ETextCommit::Type CommitInfo,
	UEdGraphNode*                                           NodeBeingChanged)
{
	if (NodeBeingChanged)
	{
		static const FText       TransactionTitle = FText::FromString(FString(TEXT("Rename Node")));
		const FScopedTransaction Transaction(TransactionTitle);
		NodeBeingChanged->Modify();
		NodeBeingChanged->OnRenameNode(NewText.ToString());
	}
}


#undef  LOCTEXT_NAMESPACE
