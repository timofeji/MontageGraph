// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Widgets/Views/STreeView.h"


DECLARE_DELEGATE_TwoParams(FOnItemExpansionStateChanged, FDopeSheetTrackViewModelRef, bool)

class SDopeSheetOutliner : public STreeView<FDopeSheetTrackViewModelRef>
{
	SLATE_BEGIN_ARGS(SDopeSheetOutliner)
		{
		}

		SLATE_ARGUMENT(TSharedPtr<SScrollBar>, ExternalScrollbar)
	SLATE_END_ARGS()

	void   Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController);
	FReply OnAddTrackClicked(FDopeSheetTrackViewModelRef ParentTrack);
	FReply OnRemoveTrackClicked();

	TSharedRef<ITableRow> MakeTableRowWidget(FDopeSheetTrackViewModelRef       InItem,
	                                         const TSharedRef<STableViewBase>& TableViewBase);
	void HandleGetChildren(FDopeSheetTrackViewModelRef InItem, TArray<FDopeSheetTrackViewModelRef>& OutChildren);

	void SetExpansionRecursive(FDopeSheetTrackViewModelRef InItem, bool bShouldBeExpanded);
	void OnExpansionChanged(TSharedRef<FDopeSheetTrackViewModel> ItemExpanded, bool bArg);

	void SetFilterText(const FText& Text);

	void OnAddTrackSelected(UClass* TrackClass, FDopeSheetTrackViewModelRef ObjPtr);

	/** Mirrors the selected rows into the controller (FDopeSheetController::SelectedTracks). */
	void OnSelectionChanged(TSharedPtr<FDopeSheetTrackViewModel> Item, ESelectInfo::Type SelectInfo);

	TSharedPtr<SWidget> OnContextMenuOpening();
	void AssignSelectedTracksToCollection(FName CollectionName);
	void OnAddRootTrackSelected(UClass* TrackClass);

	/** Track reordering: rows start the drag, and the controller decides where a track may go. */
	FReply                   OnRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, FDopeSheetTrackViewModelRef Item);
	void                     OnRowDragLeave(const FDragDropEvent& DragDropEvent);
	TOptional<EItemDropZone> OnRowCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, FDopeSheetTrackViewModelRef TargetItem);
	FReply                   OnRowAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, FDopeSheetTrackViewModelRef TargetItem);

private:

	TSharedPtr<FDopeSheetController>                   Controller;
	TSharedPtr<STreeView<FDopeSheetTrackViewModelRef>> TreeView;
};
