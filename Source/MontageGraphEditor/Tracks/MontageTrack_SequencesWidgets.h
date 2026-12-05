// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "MontageTrack_Sequences.h"
#include "DopeSheet/SDopeSheetTrackSection.h"
#include "DopeSheet/Tracks/SDopeSheetTrackTimeline.h"
#include "ScopedTransaction.h"

class FDopeSheetController;

#if WITH_EDITOR

class SMGSequenceTrack;
class SMGSequenceTrackSection;
class UMontageTrack_Sequences;

/** Which edge of a sequence section a blend handle represents. */
enum class EMGBlendHandleType : uint8
{
	BlendIn,
	BlendOut
};

/** Drag-drop operation that modifies blend-in or blend-out time on a sequence section. */
struct FMGBlendHandleDragDrop : public FDragDropOperation
{
	DRAG_DROP_OPERATOR_TYPE(FMGBlendHandleDragDrop, FDragDropOperation);

	/** Open from the first Modify() to the drop, so the whole drag is one undo step. */
	TUniquePtr<FScopedTransaction> Transaction;

	virtual void Construct() override;
	virtual void OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent) override;
	virtual void OnDragged(const FDragDropEvent& DragDropEvent) override;
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;

	static TSharedRef<FMGBlendHandleDragDrop> New(
		TWeakObjectPtr<UMontageTrack_Sequences> InTrackPtr,
		TSharedPtr<FDopeSheetController>               InController,
		EMGBlendHandleType                             InHandleType);

	TWeakObjectPtr<UMontageTrack_Sequences> TrackPtr;
	TSharedPtr<FDopeSheetController>      ControllerPtr;
	EMGBlendHandleType                    HandleType;
};


/** Small draggable handle widget placed at the left/right edge of a sequence section. */
class SMGSequenceBlendHandle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMGSequenceBlendHandle) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UMontageTrack_Sequences>, TrackPtr)
		SLATE_ARGUMENT(TSharedPtr<FDopeSheetController>, Controller)
		SLATE_ARGUMENT(EMGBlendHandleType, HandleType)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void   OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void   OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	TWeakObjectPtr<UMontageTrack_Sequences> TrackPtr;
	TSharedPtr<FDopeSheetController>        ControllerPtr;
	EMGBlendHandleType                      HandleType;
	bool                                    bIsHovered = false;
};


/** Implements drag and drop operation. */
struct FDopeSheetSequenceSectionDragDrop : public FDragDropOperation
{
	DRAG_DROP_OPERATOR_TYPE(FDopeSheetSequenceSectionDragDrop, FDragDropOperation);

	virtual void Construct() override;

	virtual void OnDrop( bool bDropWasHandled, const FPointerEvent& MouseEvent ) override;

	virtual void OnDragged( const class FDragDropEvent& DragDropEvent ) override;
	

	static TSharedRef<FDopeSheetSequenceSectionDragDrop> New(
		TSharedRef<SMGSequenceTrack> ParentTrack,
		TSharedRef<SWidget> SectionWidget,
		const FVector2D&    CursorPosition,
		const FVector2D&    ScreenPositionOfNode);

	/** Gets the widget that will serve as the decorator unless overridden. If you do not override, you will have no decorator */
	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;

	friend class SDopeSheetTrack;
	friend class SDopeSheetTrackSection;

protected:
	TWeakPtr<SMGSequenceTrack> OwningTrack;
	TWeakPtr<SWidget>          SegmentBeingDragged;
	FVector2D                  Offset;
	FVector2D                  StartingScreenPos;
	
};


class SMGSequenceTrackSection : public SDopeSheetTrackSection
{
public:
	SLATE_BEGIN_ARGS(SMGSequenceTrackSection)
		{
		}

		SLATE_ARGUMENT(UMontageTrackAnimSegment*, SectionData)
		SLATE_ARGUMENT(TSharedPtr<FDopeSheetTrackViewModel>, TrackViewModel)
		SLATE_ARGUMENT(bool, bIsFirstSection)
		SLATE_ARGUMENT(bool, bIsLastSection)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                      FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	                      const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void   OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void   OnMouseLeave(const FPointerEvent& MouseEvent) override;

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

	void Select();

protected:
	TWeakObjectPtr<UMontageTrackAnimSegment> SectionPtr;
	TSharedPtr<FDopeSheetTrackViewModel>  TrackModelPtr;

	const FSlateBrush* BodyBrush         = nullptr;
	const FSlateBrush* BodyBrush_Hovered = nullptr;
};


class SMGSequenceTrack : public SDopeSheetTrackTimeline
{
public:
	SLATE_BEGIN_ARGS(SMGSequenceTrack)
		{
		}

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, const TSharedPtr<FDopeSheetTrackViewModel>& TrackModelPtr);

	/** Sequence sections are laid out end to end, not at their stored times. */
	virtual void RegenerateSegments() override;

	void         RegenerateSequenceSections();
	void         OnRearrangeDrop();
	void         PreviewRearrange(FVector2D ScreenCursorPos);
	virtual void MakeSegmentContextMenu(FMenuBuilder& ContextMenuBuilder) override;


	virtual void
	OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual bool   PassesAssetReferenceFilter(const TArray<FAssetData>& Array) override;
	virtual void   OnMouseLeave(const FPointerEvent& MouseEvent) override;

	virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void   OnDragLeave(const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                      FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
	                      bool bParentEnabled) const override;


protected:
	bool bIsValidAssetDrop        = false;
	bool bPreviewSectionRearrange = false;

	TSharedRef<SWidget> SelectedSectionWidget = SNullWidget::NullWidget;
	TArray<int32>       RearrangeIndices;
};

#endif
