// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DopeSheet/SAnimDopeSheet.h"
#include "Widgets/SCompoundWidget.h"

class UMontageEdGraph;


/**
 * 
 */
class MONTAGEGRAPHEDITOR_API SMontageGraphDopeSheet : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMontageGraphDopeSheet)
		{
		}
	SLATE_END_ARGS()

public:
	void SetSelection(class UMGEdNode_Montage* NewSelection);
	void SetMultiSelection(const TArray<TArray<class UMGEdNode_Montage*>>& OrderedChains);

	/** Constructs this widget with InArgs */
	void  Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> TimelineController);
	virtual int32 OnPaint(const FPaintArgs&        Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	              FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle&        InWidgetStyle,
	              bool                     bParentEnabled) const override;


	TSharedPtr<FDopeSheetController> Controller;
	TSharedPtr<SAnimDopeSheet>       DopeSheetWidget;

	/**
	 * One track on one node reported a change.  View upkeep only: the track queued its own bake
	 * (UDopeSheetTrackBase::NotifyTrackPropertiesChanged) before it broadcast, so a change bakes
	 * whether or not this widget is alive, or has that track bound.
	 */
	void OnTrackChanged(TWeakObjectPtr<class UMGEdNode_Montage> Node, TWeakObjectPtr<class UDopeSheetTrackBase> Track);

	/** A selected node's track lists changed shape (UMGEdNode_Montage::OnTracksChanged). */
	void OnNodeTracksChanged();

	void                             SetMontageCellViews();

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/**
	 * Rebuilds the rows when the selected nodes' track lists no longer match what the rows show.
	 *
	 * The rows come from a flattened copy of the nodes' lists, and nothing updates that copy when an undo or
	 * redo restores a list -- a track reorder, most visibly.  The tracks an undo touched report in through
	 * OnTrackChanged, and the nodes through OnNodeTracksChanged, which queue this for the next tick.  It also
	 * re-binds when a shown track is not bound -- one the controller just added, typically.
	 */
	void SyncTracksWithNodes();
	/** Re-applies current layout mode without rebuilding selection (call after toggling bHorizontalLayout). */
	void RefreshLayout();

	/** Sets DisplayTimeOffset on each track's ViewModel so node B sections appear to the right of node A. */
	void RefreshTrackOffsets();

	/** When true, selected nodes are shown side-by-side horizontally with blend-time overlap. */
	bool bHorizontalLayout = false;

protected:
	/** Bind OnTrackChanged to every track and sub-track under the selected nodes. */
	void BindTrackDelegates();

	/** Drop the bindings BindTrackDelegates made, before the selection changes underneath them. */
	void UnbindTrackDelegates();

	TArray<UMGEdNode_Montage*>   SelectedNodes;
	TArray<UDopeSheetTrackBase*> CombinedTracks;

	/**
	 * Every track currently bound, including sub-tracks.
	 *
	 * Kept separately from CombinedTracks: that list holds only what the dope sheet displays as
	 * rows, and a sub-track is edited through its parent's row without ever appearing in it.
	 */
	TArray<TWeakObjectPtr<UDopeSheetTrackBase>> BoundTracks;

	/** Nodes whose OnTracksChanged is bound, so the bindings can be dropped with the selection. */
	TArray<TWeakObjectPtr<UMGEdNode_Montage>> BoundNodes;

	/** Set by OnTrackChanged.  The sync re-binds every track delegate, which must not happen inside a broadcast of one. */
	bool bTrackSyncPending = false;
};
