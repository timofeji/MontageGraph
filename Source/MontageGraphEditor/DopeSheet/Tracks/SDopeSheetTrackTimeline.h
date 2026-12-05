// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class FDopeSheetTrackViewModel;
class SDopeSheetTrackSegment;
class SDopeSheetTrackTimeline;

/** Implements drag and drop operation. */
struct FDopeSheetSegmentDragDropOp : public FDragDropOperation
{
	DRAG_DROP_OPERATOR_TYPE(FDopeSheetSegmentDragDrop , FDragDropOperation);
	
	virtual void Construct() override;

	virtual void OnDrop( bool bDropWasHandled, const FPointerEvent& MouseEvent ) override;

	virtual void OnDragged( const class FDragDropEvent& DragDropEvent ) override;


	static TSharedRef<FDopeSheetSegmentDragDropOp> New(
		TSharedRef<SDopeSheetTrackTimeline>  ParentTrack,
		TSharedPtr<FDopeSheetTrackViewModel> TrackModel,
		TSharedRef<SWidget>                  SegmentWidget,
		int32                                DraggedSegmentIndex,
		const FVector2D&                     CursorPosition,
		const FVector2D&                     ScreenPositionOfNode);

	/** Gets the widget that will serve as the decorator unless overridden. If you do not override, you will have no decorator */
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;

	friend class SDopeSheetTrack;
	friend class SDopeSheetSegment;

protected:
	TSharedPtr<FDopeSheetTrackViewModel> TrackModel;
	int32 SegmentIndex = -1;
	TWeakPtr<SDopeSheetTrackTimeline> OwnerTrack;
	TWeakPtr<SWidget> SegmentBeingDragged;
	FVector2D         StartingScreenPos;
	FVector2D         Offset;
	
};


/**
 * 
 */


class MONTAGEGRAPHEDITOR_API SDopeSheetTrackTimeline : public SPanel
{
public:
	SLATE_BEGIN_ARGS(SDopeSheetTrackTimeline)
		{
		}

	SLATE_END_ARGS()

	SDopeSheetTrackTimeline();
	~SDopeSheetTrackTimeline();


	
	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetTrackViewModel> InTrackModel);

	virtual bool PassesAssetReferenceFilter(const TArray<FAssetData>& Array) { return false; }
	virtual void RegenerateSegments();
	virtual void MakeSegmentContextMenu(FMenuBuilder& ContextMenuBuilder);
	virtual void MakeTrackContextMenu(FMenuBuilder& ContextMenuBuilder);

	/** SPanel */
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual void
	OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual FVector2D  ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual FChildren* GetChildren() override;

	virtual FReply      OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply      OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** Opens the segment/track context menu at the given screen position. Called by the controller
	 *  on right-button release when no pan occurred (the row no longer captures RMB itself, so that
	 *  right-drag panning works everywhere). Hit-tests and selects the segment first. */
	virtual void OpenContextMenuAt(const FVector2D& ScreenPos);

	void DropDraggedSegment(int32 SegmentIndex, double MoveDelta);

	int32 GetSegmentIndexUnderCursor(const FPointerEvent& InMouseEvent);

	/** Same as GetSegmentIndexUnderCursor but takes a screen-space position directly. */
	int32 GetSegmentIndexAtScreenPos(const FVector2D& ScreenCursorPos);

protected:
	/** Builds the appropriate menu (segment vs track, via the virtual Make*ContextMenu hooks) and
	 *  pushes it at ScreenPos. */
	void ShowContextMenu(const FVector2D& ScreenPos, bool bSegmentHit);

	/** Where this row's time zero sits on the shared timeline (side-by-side layout); 0 otherwise. */
	double GetDisplayTimeOffset() const;

	TSlotlessChildren<SWidget>           TrackSegmentWidgets;
	TSharedPtr<FDopeSheetTrackViewModel> TrackModel;
	
	int32 SelectedSegmentIndex = -1;

	bool bIsDraggingSegment = false;
};


