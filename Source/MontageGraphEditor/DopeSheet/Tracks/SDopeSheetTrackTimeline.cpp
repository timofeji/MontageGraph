// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SDopeSheetTrackTimeline.h"

#include "DopeSheetTrackBase.h"
#include "DopeSheetTrackViewModel.h"
#include "MontageGraphEditorStyle.h"
#include "SlateOptMacros.h"
#include "DopeSheet/DopeSheetController.h"
#include "DopeSheet/SDopeSheetTrackSection.h"



#define LOCTEXT_NAMESPACE "DopeSheetTrackTimeline"

TSharedPtr<SWidget> FDopeSheetSegmentDragDropOp::GetDefaultDecorator() const
{
	return SegmentBeingDragged.Pin();
}

void FDopeSheetSegmentDragDropOp::Construct()
{
	FDragDropOperation::Construct();

	CursorDecoratorWindow->SetOpacity(.25f);
}

void FDopeSheetSegmentDragDropOp::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (OwnerTrack.IsValid() && TrackModel.IsValid())
	{
		FSlateRect BoundingRect = OwnerTrack.Pin()->GetCachedGeometry().GetLayoutBoundingRect();
		FSlateRect SectionRect  = SegmentBeingDragged.Pin()->GetCachedGeometry().GetLayoutBoundingRect();


		FVector2D DroppedPosition = MouseEvent.GetScreenSpacePosition();
		DroppedPosition.X = FMath::Clamp((DroppedPosition + Offset).X,
		                                 BoundingRect.Left,
		                                 BoundingRect.Right - SectionRect.GetSize().X);

		double MoveDelta = TrackModel->Controller->AbsoluteXCoordToTime(DroppedPosition.X) - TrackModel->Controller->AbsoluteXCoordToTime(StartingScreenPos.X);

		// Snap the section's start edge to the nearest frame by default; hold Shift to move freely.
		if (!MouseEvent.IsShiftDown() && TrackModel->SectionModels.IsValidIndex(SegmentIndex))
		{
			const double CurrentStart = TrackModel->SectionModels[SegmentIndex]->StartTime;
			const double SnappedStart = TrackModel->Controller->SnapTimeToNearestFrame(CurrentStart + MoveDelta);
			MoveDelta = SnappedStart - CurrentStart;
		}

		OwnerTrack.Pin()->DropDraggedSegment(SegmentIndex, MoveDelta);
	}


	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}


void FDopeSheetSegmentDragDropOp::OnDragged(const class FDragDropEvent& DragDropEvent)
{
	FSlateRect BoundingRect = OwnerTrack.Pin()->GetCachedGeometry().GetLayoutBoundingRect();
	FSlateRect SectionRect  = SegmentBeingDragged.Pin()->GetCachedGeometry().GetLayoutBoundingRect();


	FVector2D MousePos = DragDropEvent.GetScreenSpacePosition();
	FVector2D DecoratorPos;
	DecoratorPos.X = FMath::Clamp((MousePos + Offset).X,
	                                     BoundingRect.Left,
	                                     BoundingRect.Right - SectionRect.GetSize().X);
	DecoratorPos.Y = StartingScreenPos.Y;
	CursorDecoratorWindow->MoveWindowTo(DecoratorPos);
}

TSharedRef<FDopeSheetSegmentDragDropOp> FDopeSheetSegmentDragDropOp::New(
	TSharedRef<SDopeSheetTrackTimeline>  ParentTrack,
	TSharedPtr<FDopeSheetTrackViewModel> TrackModel,
	TSharedRef<SWidget>                  SectionWidget,
	int32                                DraggedSegmentIndex,
	const FVector2D&                     CursorPosition,
	const FVector2D&                     ScreenPositionOfNode)
{
	TSharedRef<FDopeSheetSegmentDragDropOp> Operation = MakeShareable(new FDopeSheetSegmentDragDropOp);


	Operation->OwnerTrack          = ParentTrack;
	Operation->SegmentBeingDragged = SectionWidget;
	Operation->SegmentIndex        = DraggedSegmentIndex;
	Operation->TrackModel          = TrackModel;
	Operation->Offset              = ScreenPositionOfNode - CursorPosition;
	Operation->StartingScreenPos   = ScreenPositionOfNode;

	Operation->Construct();


	return Operation;
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SDopeSheetTrackTimeline::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetTrackViewModel> InTrackModel)
{
	TrackModel = InTrackModel;

	if (TrackModel.IsValid())
	{
		// Register so the controller can dispatch context menus through this row with the
		// virtual Make*ContextMenu overrides intact.
		TrackModel->TimelineWidgetPtr = SharedThis(this);
	}

	if (TrackModel.IsValid() && TrackModel->ObjPtr)
	{
		TrackModel->ObjPtr->OnTrackPropertiesChanged.AddSP(
			this, &SDopeSheetTrackTimeline::RegenerateSegments);
	}


	RegenerateSegments();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

SDopeSheetTrackTimeline::SDopeSheetTrackTimeline()
	: TrackSegmentWidgets(this)
{
}

SDopeSheetTrackTimeline::~SDopeSheetTrackTimeline()
{
	if (TrackModel.IsValid() && TrackModel->ObjPtr)
	{
		TrackModel->ObjPtr->OnTrackPropertiesChanged.RemoveAll(this);
	}
}

void SDopeSheetTrackTimeline::RegenerateSegments()
{
	if ((TrackModel != nullptr) && (TrackModel->ObjPtr))
	{
		if (UDopeSheetTrackBase* Track = (TrackModel->ObjPtr))
		{
			const int NumOfSections = Track->Segments.Num();
			TrackSegmentWidgets.Reset(NumOfSections);
			TrackModel->SectionModels.Reset(NumOfSections);

			for (int i = 0; i < NumOfSections; i++)
			{
				if (UDopeSheetTrackSegment* Section = Track->Segments[i])
				{
					int SegmentIndex = TrackModel->SectionModels.Add(MakeShared<FDopeSheetSectionViewModel>(Section, TrackModel.Get()));
					TrackSegmentWidgets.Add(SNew(SDopeSheetTrackSection, TrackModel, SegmentIndex));
				}
			}
		}

		Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
	}
}


void SDopeSheetTrackTimeline::MakeSegmentContextMenu(FMenuBuilder& ContextMenuBuilder)
{
	if (!(TrackModel) || !(TrackModel->ObjPtr))
	{
		return;
	}

	// The menu is a floating window that can outlive this row; hold the view model weakly.
	const TWeakPtr<FDopeSheetTrackViewModel> WeakModel = TrackModel;
	const int32                              SegmentIndex = SelectedSegmentIndex;
	FUIAction ItemAction(FExecuteAction::CreateLambda([WeakModel, SegmentIndex]()
	{
		if (const TSharedPtr<FDopeSheetTrackViewModel> Model = WeakModel.Pin())
		{
			Model->DeleteSection(SegmentIndex);
		}
	}));
	ContextMenuBuilder.AddMenuEntry(FText::FromString("Delete Section"), TAttribute<FText>(),
	                                FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimMontage"),
	                                ItemAction);
}

void SDopeSheetTrackTimeline::MakeTrackContextMenu(FMenuBuilder& MenuBuilder)
{

	if (!(TrackModel) || !(TrackModel->ObjPtr) || !TrackModel->Controller)
	{
		return;
	}

	const TWeakPtr<FDopeSheetController> WeakController = TrackModel->Controller;
	FUIAction ItemAction(FExecuteAction::CreateLambda([WeakController]()
	{
		if (const TSharedPtr<FDopeSheetController> Controller = WeakController.Pin())
		{
			Controller->KeySelection();
		}
	}));
	
	MenuBuilder.AddMenuEntry(LOCTEXT("AddSection", "Add Section"), TAttribute<FText>(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimMontage"),
		ItemAction);
}

double SDopeSheetTrackTimeline::GetDisplayTimeOffset() const
{
	return TrackModel.IsValid() ? TrackModel->DisplayTimeOffset : 0.0;
}

int32 SDopeSheetTrackTimeline::GetSegmentIndexUnderCursor(const FPointerEvent& InMouseEvent)
{
	return GetSegmentIndexAtScreenPos(InMouseEvent.GetScreenSpacePosition());
}

int32 SDopeSheetTrackTimeline::GetSegmentIndexAtScreenPos(const FVector2D& ScreenCursorPos)
{
	int32 ReturnIndex = -1;

	for (int32 ChildIndex = 0; ChildIndex < TrackSegmentWidgets.Num(); ++ChildIndex)
	{
		const TSharedRef<SWidget> ChildWidget = TrackSegmentWidgets[ChildIndex];

		const EVisibility ChildVisibility = ChildWidget->GetVisibility();
		if (ChildVisibility != EVisibility::Visible) { continue; }

		FSlateRect SectionRect = ChildWidget->GetCachedGeometry().GetRenderBoundingRect();
		if (SectionRect.Left < ScreenCursorPos.X && SectionRect.Right > ScreenCursorPos.X)
		{
			ReturnIndex = ChildIndex;
			break;
		}
	}
	return ReturnIndex;
}

void SDopeSheetTrackTimeline::OpenContextMenuAt(const FVector2D& ScreenPos)
{
	const int32 HitSegmentIndex = GetSegmentIndexAtScreenPos(ScreenPos);

	if (HitSegmentIndex >= 0 && TrackModel && TrackModel->SectionModels.IsValidIndex(HitSegmentIndex))
	{
		TrackModel->Controller->SelectSection(TrackModel->SectionModels[HitSegmentIndex], false);
		SelectedSegmentIndex = HitSegmentIndex;
	}

	ShowContextMenu(ScreenPos, HitSegmentIndex >= 0);
}

void SDopeSheetTrackTimeline::ShowContextMenu(const FVector2D& ScreenPos, bool bSegmentHit)
{
	FMenuBuilder ContextMenuBuilder(true, nullptr);
	if (bSegmentHit)
	{
		MakeSegmentContextMenu(ContextMenuBuilder);
	}
	else
	{
		MakeTrackContextMenu(ContextMenuBuilder);
	}

	// Show the floating menu
	FSlateApplication::Get().PushMenu(
		AsShared(),
		FWidgetPath(),
		ContextMenuBuilder.MakeWidget(),
		ScreenPos,
		FPopupTransitionEffect::ContextMenu
		);
}

FReply SDopeSheetTrackTimeline::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FReply Reply = FReply::Unhandled();

	// A press inside a committed marquee belongs to the group move the track area runs, so let it
	// bubble instead of collapsing the selection down to the one segment under the cursor.
	if (TrackModel && TrackModel->Controller
		&& TrackModel->Controller->IsPointInsideCommittedSelection(InMouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Unhandled();
	}

	// Only LMB selects/drags segments here. RMB is left unhandled so it bubbles up to the track
	// area, where the controller engages right-drag panning (and opens the context menu on
	// release when no pan occurred).
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		int32 SectionToSelectIndex = GetSegmentIndexUnderCursor(InMouseEvent);
		if (SectionToSelectIndex >= 0)
		{
			const TSharedRef<SDopeSheetTrackSection> SectionToSelectWidget = StaticCastSharedRef<SDopeSheetTrackSection>(
				TrackSegmentWidgets[SectionToSelectIndex]);


			if (TSharedPtr<FDopeSheetSectionViewModel>& SelectedSection = TrackModel->SectionModels[SectionToSelectIndex])
			{
				TrackModel->Controller->SelectSection(SelectedSection, InMouseEvent.IsShiftDown());
			}


			SelectedSegmentIndex = SectionToSelectIndex;

			Reply = FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
		}
	}
	return Reply;
}


FReply SDopeSheetTrackTimeline::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Unhandled().ReleaseMouseCapture();
}

void SDopeSheetTrackTimeline::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SPanel::OnMouseEnter(MyGeometry, MouseEvent);

	if (TrackModel && TrackModel->Controller && TrackModel->ObjPtr)
	{
		TrackModel->Controller->SetHoveredTrack(TrackModel->ObjPtr);
	}
}

void SDopeSheetTrackTimeline::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SPanel::OnMouseLeave(MouseEvent);

	if (TrackModel && TrackModel->Controller && TrackModel->ObjPtr)
	{
		TrackModel->Controller->ClearHoveredTrack(TrackModel->ObjPtr);
	}
}

FReply SDopeSheetTrackTimeline::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		int32 SectionToSelectIndex = GetSegmentIndexUnderCursor(MouseEvent);
		if (SectionToSelectIndex >= 0)
		{
			const TSharedRef<SDopeSheetTrackSection> SectionToDragWidget = StaticCastSharedRef<
				SDopeSheetTrackSection>(TrackSegmentWidgets[SectionToSelectIndex]);

			FVector2D ScreenCursorPos = MouseEvent.GetScreenSpacePosition();
			FVector2D SectionOffset   = FVector2D(SectionToDragWidget->GetCachedGeometry().GetAbsolutePosition());


			bIsDraggingSegment = true;

			return FReply::Handled().BeginDragDrop(
				FDopeSheetSegmentDragDropOp::New(SharedThis(this),
				                                 TrackModel,
				                                 SectionToDragWidget,
				                                 SectionToSelectIndex,
				                                 ScreenCursorPos,
				                                 SectionOffset)).ReleaseMouseCapture();
		}
	}

	return SPanel::OnDragDetected(MyGeometry, MouseEvent);
}

void SDopeSheetTrackTimeline::DropDraggedSegment(int32 SegmentIndex, double MoveDelta)
{
	TrackModel->ShiftSection(SegmentIndex, MoveDelta);
	bIsDraggingSegment = false;
}


void SDopeSheetTrackTimeline::OnArrangeChildren(const FGeometry&   AllottedGeometry,
                                                FArrangedChildren& ArrangedChildren) const
{
	if (!TrackModel || !TrackModel->Controller || TrackModel->Controller->ViewTimeLength <= 0.f)
	{
		return;
	}

	const float AllottedWidth  = static_cast<float>(AllottedGeometry.GetLocalSize().X);
	const float AllottedHeight = static_cast<float>(AllottedGeometry.GetLocalSize().Y);

	for (int32 ChildIndex = 0; ChildIndex < TrackSegmentWidgets.Num(); ++ChildIndex)
	{
		const TSharedRef<SWidget> ChildWidget = TrackSegmentWidgets[ChildIndex];

		const EVisibility ChildVisibility = ChildWidget->GetVisibility();
		if (!ArrangedChildren.Accepts(ChildVisibility) || !TrackModel->SectionModels.IsValidIndex(ChildIndex))
		{
			continue;
		}

		auto Section = TrackModel->SectionModels[ChildIndex];

		const float ViewedTimeCoefficient = Section->GetTimeLength() / TrackModel->Controller->ViewTimeLength;
		const float SectionWidth          = AllottedWidth * ViewedTimeCoefficient;

		const float SectionOffset = TrackModel->Controller->TimeToXOffset(
			Section->StartTime + TrackModel->DisplayTimeOffset, AllottedGeometry);


		ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(
			ChildWidget,
			FVector2D(SectionOffset, 0),
			FVector2D(SectionWidth, AllottedHeight)));
	}
}

FVector2D SDopeSheetTrackTimeline::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	// Ask the track rather than assuming 32.  The wrapping SBox's Min/Max override masked the
	// hardcoded value while every row was the same height; it stops masking it the moment one is
	// not, and the row would then size itself from the wrong number.
	const float Height = TrackModel.IsValid() ? TrackModel->GetTrackHeight() : 32.0f;
	return FVector2D(500.0f, Height);
}

FChildren* SDopeSheetTrackTimeline::GetChildren()
{
	return &TrackSegmentWidgets;
}

int32 SDopeSheetTrackTimeline::OnPaint(const FPaintArgs&   Args, const FGeometry&                  AllottedGeometry,
                                       const FSlateRect&   MyCullingRect, FSlateWindowElementList& OutDrawElements,
                                       int32               InLayerId,
                                       const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (bIsDraggingSegment && TrackModel && TrackModel->Controller
		&& SelectedSegmentIndex >= 0 && SelectedSegmentIndex < TrackSegmentWidgets.Num()
		&& TrackModel->SectionModels.IsValidIndex(SelectedSegmentIndex))
	{
		auto               SectionWidget      = TrackSegmentWidgets[SelectedSegmentIndex];
		const FSlateBrush* PreviewBorderBrush = FMontageGraphEditorStyle::Get().GetBrush(
			"MontageGraph.SequenceTrack.Section.Preview");

		const double TimeOffset = TrackModel->SectionModels[SelectedSegmentIndex]->StartTime + TrackModel->DisplayTimeOffset;

		FGeometry DraggedSection = SectionWidget->GetPaintSpaceGeometry();
		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				InLayerId++,
				AllottedGeometry.ToPaintGeometry(DraggedSection.Size,
					FSlateLayoutTransform(FVector2f(TrackModel->Controller->TimeToXOffset(TimeOffset, AllottedGeometry), 0.f))),
				PreviewBorderBrush,
				ESlateDrawEffect::None,
				TrackModel->GetTrackColor()
				);

		return InLayerId;
	}

	return SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, InLayerId, InWidgetStyle,
	                       bParentEnabled);
}
#undef LOCTEXT_NAMESPACE 