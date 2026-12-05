// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once
#include "Debug/DebugDrawService.h"

#include "CoreMinimal.h"
#include "IMontageGraphEditor.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MGCollisionDebug.h"
#include "MontageGraph/Collision/MotionCollisionBank.h"
#include "Slate/SMontageGraphDopeSheet.h"

class UMontageGraph;
class UMGNode_Montage;
class IPersonaPreviewScene;
class IPersonaToolkit;
class IPersonaViewport;
class ISkeletonTree;
class ISkeletonTreeItem;

class UMGCollisionDebugComponent;
class UMotionTrackCollisionSegment;
struct FViewportClick;
class UMGEdNode_Montage;
class FMontageGraphDebugger;
class FEditorViewportClient;

struct FMontageGraphEditorModes
{
	// Mode constants
	static const FName Rules;

	static FText GetLocalizedMode(const FName InMode)
	{
		check(InMode == Rules);
		return NSLOCTEXT("MGEditorModes", "MGEditorModes_Rules", "Rules");
	}

private:
	FMontageGraphEditorModes()
	{
	}
};


/**
 * The viewport's collision overlay settings.  Only how LOUD it is: what each colour means is fixed
 * (MGCollisionDebug::GetToneColor), so the overlay reads the same on every graph and in game.
 */
struct FCollisionVisSettings
{
	/** Seconds of animation behind the playhead that the swept surface still shows. */
	float TrailSeconds  = 0.5f;
	float FillOpacity   = 0.32f;
	float LineThickness = 2.f;
	bool  bShowForecast = true;
	bool  bShowLabels   = true;

	FMGCollisionDebugStyle ToStyle() const
	{
		FMGCollisionDebugStyle Style;
		Style.FillOpacity      = FillOpacity;
		Style.OutlineThickness = LineThickness;
		Style.GhostThickness   = LineThickness * 0.5f;
		Style.bForecast        = bShowForecast;
		Style.bLabels          = bShowLabels;
		return Style;
	}
};

class FMontageGraphEditor : public IMontageGraphEditor, public FGCObject, public FNotifyHook,
                            public FEditorUndoClient, public FTickableEditorObject
{
public:
	~FMontageGraphEditor();
	void CreateInternalWidgets();

	//~ Begin FAssetEditorToolkit Interface
	virtual void OnClose() override;
	//~ End FAssetEditorToolkit Interface

	void OnSectionSelected(TArray<UObject*> Objects);
	void OnNodeTitleCommitted(const FText& Text, ETextCommit::Type Arg, UEdGraphNode* EdGraphNode) const;


	void OnGraphSelectionChanged(const TSet<UObject*>& Objects);

	void OnNodeTitleCommitted(const FText& NewText, ETextCommit::Type CommitInfo, UEdGraphNode* NodeBeingChanged);

	void CreateEditorGraph();


	/** FGCObject interface */
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;

	virtual FString GetReferencerName() const override
	{
		return TEXT("FMontageGraphAssetEditor");
	}

	
	//~ Begin FTickableEditorObject Interface
	virtual void Tick(float DeltaTime) override;
	virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Always; }
	virtual TStatId GetStatId() const override;
	//~ End FTickableEditorObject Interface

	void AddPersonaToolbar();
	bool IsPIESimulating() const;
	void CreateDefaultCommands();
	void BindToolkitCommands();

	void InitMontageGraphEditor(EToolkitMode::Type              Mode,
	                            const TSharedPtr<IToolkitHost>& InitToolkitHost,
	                            UMontageGraph*                  GraphToEdit);

	void HandlePreviewSceneCreated(const TSharedRef<IPersonaPreviewScene>& InPersonaPreviewScene);
	void HandleOnPreviewSceneSettingsCustomized(IDetailLayoutBuilder& DetailLayoutBuilder);
	void HandlePreviewMeshChanged(USkeletalMesh* SkeletalMesh, USkeletalMesh* SkeletalMesh1);
	void HandleSkeletonTreeSelectionChanged(const TArrayView<TSharedPtr<ISkeletonTreeItem>>& InSelectedItems,
	                                        ESelectInfo::Type                                InSelectInfo);

	FGraphPanelSelectionSet GetSelectedNodes() const;


	TSharedRef<SWidget> OnGetDebuggerActorsMenu();
	FText GetDebuggerActorDesc() const;
	bool IsDebuggerReady() const;

	void SelectAllNodes() const;
	bool CanSelectAllNodes();
	void DeleteSelectedNodes() const;
	bool CanDeleteNodes() const;
	void DeleteSelectedDuplicateNodes() const;
	void CutSelectedNodes();
	bool CanCutNodes();
	void CopySelectedNodes() const;
	bool CanCopyNodes() const;
	void PasteNodes();
	void PasteNodesHere(const FVector2D& Location);
	bool CanPasteNodes();
	void DuplicateNodes();
	bool CanDuplicateNodes();
	void OnRenameNode();
	bool CanRenameNodes() const;

	bool CanCreateComment() const;
	void OnCreateComment() const;
	
	


	TObjectPtr<UAnimMontage>         SelectedMontage = nullptr;
	TSharedPtr<FDopeSheetController> TimelineController;

	/** Follows a PIE instance of this graph.  Owned here; the ed-graph holds it weakly. */
	TSharedPtr<FMontageGraphDebugger> Debugger;


	static const FName ViewportTabID;
	static const FName GraphViewportTabID;
	static const FName AnimTimelineTabID;
	static const FName DetailsTabID;
	static const FName AnimationModifiersTabID;
	void OpenAnimationModifiers();

	// IToolkit interface
	//

	TSharedRef<SDockTab> SpawnTab_AssetBrowser(const FSpawnTabArgs& SpawnTabArgs);
	TSharedRef<SDockTab> SpawnTab_GraphViewport(const FSpawnTabArgs& SpawnTabArgs);
	TSharedRef<SDockTab> SpawnTab_AnimTimeline(const FSpawnTabArgs& SpawnTabArgs);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& SpawnTabArgs) const;
	TSharedRef<SDockTab> SpawnTab_AnimationModifiers(const FSpawnTabArgs& SpawnTabArgs) const;
	
	
	void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	FText GetBaseToolkitName() const override;
	FText GetToolkitName() const override;
	FName GetToolkitFName() const override { return FName(TEXT("MontageGraphEditor")); }

	FText GetToolkitToolTipText() const override
	{
		return GetToolTipTextForObject(Cast<UObject>(GraphBeingEdited));
	}

	FLinearColor GetWorldCentricTabColorScale() const override
	{
		return FLinearColor::White;
	}

	FString GetWorldCentricTabPrefix() const override
	{
		return FString(TEXT("MontageGraphEditor"));
	}

	bool OnShouldFilterAsset(const FAssetData& AssetData);

	/** Run any scoped rebuild the ed-graph has queued, cancelling its debounce.  Called before a save. */
	void FlushPendingRebuilds();
	
	TSharedRef<SWidget> BuildCollisionVisSettingsMenu();

	virtual void SaveAsset_Execute() override;

	/** Save the per-node payload packages this graph's bakes have dirtied.  The toolkit alone saves only the graph. */
	void SaveDirtyPayloadPackages() const;

	/** The command list for this asset editor with common functionality such as copy paste and so on */
	TSharedPtr<FUICommandList> DefaultCommands;
private:
	/** Toolbar extender */
	TSharedPtr<FExtender> ToolbarExtender;
	
	TSharedPtr<class FMontageGraphEditorToolbar> ToolbarBuilder;
	int ActionIndex = 0;


	TSharedPtr<IPersonaToolkit> PersonaToolkit;
	TSharedPtr<ISkeletonTree>   SkeletonTree;

	/** Guards the reopen in HandlePreviewMeshChanged against firing while the toolkit is still being built */
	bool bEditorInitialized = false;

	AStaticMeshActor* WeakGroundActorPtr;




	void OnFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent);
	void CreatePropertyWidget();

	TSharedPtr<IDetailsView>                    DetailsView;
	TSharedPtr<class SMontageGraphAnimationModifiers> AnimationModifiers;
	TSharedPtr<SGraphEditor>                    GraphEditorView;
	TSharedPtr<class FAnimTimeSliderController> TimeSliderController;
	TSharedPtr<class SMontageGraphDopeSheet>    AnimDopeSheet;
	TSharedPtr<SBox>                            AssetBrowserBox;

	/** Space, from anywhere in the editor: the dope sheet's play/pause. */
	void TogglePlayback();

	/** Playhead at the previous tick, so a paused, unchanged preview is not redrawn every frame. */
	float LastTickPlayHeadTime = -1.f;

	/** Ticks left to redraw a non-realtime viewport after something changed what it shows. */
	int32 RedrawTicks = 2;

	/** Whether the collision overlay drew last tick, so the tick that clears it still redraws. */
	bool bCollisionOverlayShown = false;

	/** Set by OnClose: the toolkit is going away and must not re-arm anything from its tick. */
	bool bClosed = false;

	/** A recompile can change the pose under a parked playhead. */
	void HandleGraphRecompiled(UMontageGraph* Graph);

	void HandlePlayHeadTimeChanged(float NewTime);

	/**
	 * Poses the preview at the dope sheet's playhead.
	 *
	 * The preview only ever holds a pose.  Its montage stays paused and time comes from the dope sheet's
	 * controller alone; it used to advance itself, be pushed by the controller and be read back into the
	 * playhead, and it started playing whenever a node was selected.
	 *
	 * @return true if it moved the preview.
	 */
	bool SyncPreviewToPlayhead();

	bool bShowDebugVisualizations = false;
	bool bShowGizmos = true;
	bool bShowCollisionShapes = false;
	FCollisionVisSettings CollisionVisSettings;

	/** The collision overlay: painted every tick, drawn by a component living in the preview scene. */
	FMGCollisionDebugDraw                  CollisionDebugDraw;
	TObjectPtr<UMGCollisionDebugComponent> CollisionDebugComponent;

	/** Collision windows selected in the dope sheet.  Drawn whether or not the overlay toggle is on. */
	TArray<TWeakObjectPtr<UMotionTrackCollisionSegment>> SelectedCollisionWindows;

	/** A body the overlay drew this tick, and the window a click on it selects. */
	struct FCollisionPickTarget
	{
		TWeakObjectPtr<const UMotionTrackCollisionSegment> Window;
		FCollisionShape Shape;
		FVector         Location = FVector::ZeroVector;
		FQuat           Rotation = FQuat::Identity;

		/** A body where it is now.  A click tests these first, then the samples along a window's arc. */
		bool bPrimary = true;
	};
	TArray<FCollisionPickTarget> CollisionPickTargets;

	/**
	 * Each window's baked samples, as the bake would record them (UMotionTrackCollisionSegment::BuildSamples),
	 * rebuilt only when what they depend on changes.  The adaptive sampler evaluates the animation dozens of
	 * times a window; the overlay repaints every tick.
	 */
	struct FCachedWindowSamples
	{
		uint32 Key = 0;
		TArray<FMGStrikeSample> Samples;
	};
	TMap<TWeakObjectPtr<const UMotionTrackCollisionSegment>, FCachedWindowSamples> CollisionSampleCache;

	const TArray<FMGStrikeSample>& GetWindowSamples(const UMotionTrackCollisionSegment& Window, const UAnimMontage& Montage,
	                                                const USkeletalMesh* Mesh);

	/** The overlay's component in the current preview scene, created on first use.  Null with no world. */
	UMGCollisionDebugComponent* GetCollisionDebugComponent();

	/** Selected windows, plus every window of a collision track selected in the outliner. */
	void GatherCollisionFocus(TSet<const UMotionTrackCollisionSegment*>& OutFocus) const;

	/** Keep the picking mode active exactly while the overlay draws something. */
	void SyncCollisionEditMode(bool bWanted);

	/** Take the picking mode down and stop it calling back into this editor. */
	void ReleaseCollisionEditMode();

	/** Paint (when shown) and flush the overlay.  Every tick, so switching it off clears it.  True if it drew. */
	bool DrawCollisionPreview();

	/** The selected node's collision windows, in the game's debug vocabulary.  Also fills CollisionPickTargets. */
	void PaintCollisionPreview(FMGCollisionDebugFrame& Out, const TSet<const UMotionTrackCollisionSegment*>& Focus);

	TWeakObjectPtr<class UMGEdNode_Montage> SelectedMontageNode;

public:
	/**
	 * A viewport click, from FCollisionShapeEditMode: selects the window of the body under the cursor in
	 * the dope sheet, as clicking its section would.  False when nothing the overlay drew was hit.
	 */
	bool HandleCollisionClick(const FViewportClick& Click);
	void HandleViewportCreated(const TSharedRef<IPersonaViewport>& InViewport);

	/** Access the toolbar builder for this editor */
	TSharedPtr<class FMontageGraphEditorToolbar> GetToolbarBuilder() { return ToolbarBuilder; }
	
	/** Get the Graph Editor Widget */
	TSharedPtr<SGraphEditor> GetGraphEditorWidget() const { return GraphEditorView; }
	

	

	/** Get the Skeleton Tree. Invalid when the graph has no preview mesh to resolve a skeleton from. */
	TSharedPtr<ISkeletonTree> GetSkeletonTree() const { return SkeletonTree; }
	
	TSharedRef<IPersonaToolkit> GetPersonaToolkit() const override
	{
		return PersonaToolkit.ToSharedRef();
	}

protected:
	TObjectPtr<UMontageGraph> GraphBeingEdited;
private:
	/** The skeleton we are editing */
	TObjectPtr<USkeletalMesh> SkeletalMesh;

	/** The Persona viewport, held weakly: closing its tab destroys it and its client. */
	TWeakPtr<IPersonaViewport> PersonaViewport;

	/** The viewport's client while the viewport is alive, otherwise null. */
	FEditorViewportClient* GetViewportClient() const;

};
