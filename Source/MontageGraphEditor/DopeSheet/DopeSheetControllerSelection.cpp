// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "DopeSheetController.h"

#include "MontageGraphEditorStyle.h"
#include "ToolContextInterfaces.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Tracks/IDopeSheetTrackContainer.h"
#include "Tracks/SDopeSheetTrackTimeline.h"

#if WITH_EDITOR

void FDopeSheetController::OnKeyUp(const FGeometry& Geometry, const FKeyEvent& InKeyEvent)
{
	bShiftKeyDown = InKeyEvent.IsShiftDown();
}

void FDopeSheetController::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& InKeyEvent)
{
	bShiftKeyDown = InKeyEvent.IsShiftDown();
}

FReply FDopeSheetController::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		if (bIsMovingSelection)
		{
			// Shift drags freely; the default snaps the moved set to frame boundaries.
			UpdateSelectionMove(InMouseEvent.GetScreenSpacePosition(), !InMouseEvent.IsShiftDown());
		}
		else if (HasSelectionFlags(EDopeSheetSelectionFlags::Selecting))
		{
			DragSelection(InGeometry, InMouseEvent);
		}
	}

	if (InMouseEvent.IsMouseButtonDown(EKeys::RightMouseButton)
		|| InMouseEvent.IsMouseButtonDown(EKeys::MiddleMouseButton))
	{
		// The pan only engages once the drag crosses a small threshold, so a plain right-click
		// still opens the context menu on release.
		PanDragDistance += FMath::Abs(InMouseEvent.GetCursorDelta().X);

		constexpr float PanThresholdPx = 4.f;
		if (bIsPanning || PanDragDistance >= PanThresholdPx)
		{
			bIsPanning        = true;
			const float Delta = (InMouseEvent.GetCursorDelta().X / InGeometry.GetAbsoluteSize().X) * ViewTimeLength;
			SetViewRange(ViewStartTime - Delta, ViewEndTime - Delta);
		}
	}

	return FReply::Handled();
}

void FDopeSheetController::OpenContextMenuAt(const FVector2D& ScreenPos)
{
	if (Rows.IsEmpty())
	{
		return;
	}

	// Map the cursor Y to a visible track row through the shared row layout (rows stack from the
	// top of the track-area geometry, and may differ in height).
	const float LocalY   = CachedGeometry.AbsoluteToLocal(FVector2f(ScreenPos)).Y;
	const int32 RowIndex = RowAtLocalY(LocalY);

	if (!Rows.IsValidIndex(RowIndex))
	{
		return;
	}

	UDopeSheetTrackBase* TrackUnderCursor = Rows[RowIndex].Track;
	if (!TrackUnderCursor)
	{
		return;
	}

	// Find the view model for that track and dispatch through its row widget, so the virtual
	// Make*ContextMenu overrides on the row stay intact.
	for (const FDopeSheetTrackViewModelRef& RootModel : RootTracks)
	{
		TArray<FDopeSheetTrackViewModelRef> Models;
		Models.Add(RootModel);
		Models.Append(RootModel->Children);

		for (const FDopeSheetTrackViewModelRef& Model : Models)
		{
			if (Model->ObjPtr != TrackUnderCursor)
			{
				continue;
			}

			if (TSharedPtr<SDopeSheetTrackTimeline> RowWidget = Model->TimelineWidgetPtr.Pin())
			{
				RowWidget->OpenContextMenuAt(ScreenPos);
			}
			return;
		}
	}
}

FReply FDopeSheetController::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& MouseEvent,
	TSharedRef<SWidget>                                       InWidget)
{
	FReply Reply = FReply::Unhandled();

	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bIsLMB_Pressed = false;

		if (bIsMovingSelection)
		{
			EndSelectionMove();
			Reply = FReply::Handled().ReleaseMouseCapture();
		}
		else if (HasSelectionFlags(EDopeSheetSelectionFlags::Selecting))
		{
			EndSelection();
		}
	}
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (bIsRMB_Pressed)
		{
			const bool bWasPanning = bIsPanning;
			bIsPanning             = false;
			bIsRMB_Pressed         = false;
			InWidget->SetCursor(EMouseCursor::Default);

			if (!bWasPanning)
			{
				OpenContextMenuAt(MouseEvent.GetScreenSpacePosition());
			}

			Reply = FReply::Handled().ReleaseMouseCapture();
		}
	}

	if (MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
	{
		if (bIsMMB_Pressed)
		{
			bIsPanning     = false;
			bIsMMB_Pressed = false;
			InWidget->SetCursor(EMouseCursor::Default);

			Reply = FReply::Handled().ReleaseMouseCapture();
		}
	}

	return Reply;
}

FReply FDopeSheetController::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
	TSharedRef<SWidget>                                         InWidget)
{
	FReply Reply = FReply::Unhandled();
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bIsLMB_Pressed = true;

		// Pressing inside a committed marquee grabs it: the whole selection slides along the
		// timeline instead of a fresh marquee being drawn over it. Capture is required here — the
		// cursor routinely leaves the track area mid-drag.
		if (IsPointInsideCommittedSelection(InMouseEvent.GetScreenSpacePosition()))
		{
			BeginSelectionMove(InMouseEvent.GetScreenSpacePosition());
			if (bIsMovingSelection)
			{
				return FReply::Handled().CaptureMouse(InWidget);
			}
		}

		SetSelectionFlags(EDopeSheetSelectionFlags::Selecting);
		BeginSelection(InGeometry, InMouseEvent);
	}

	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		bIsRMB_Pressed  = true;
		bIsPanning      = false;
		PanDragDistance = 0.f;
		InWidget->SetCursor(EMouseCursor::GrabHandClosed);
		Reply = FReply::Handled().CaptureMouse(InWidget);
	}

	if (InMouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
	{
		bIsMMB_Pressed  = true;
		bIsPanning      = false;
		PanDragDistance = 0.f;
		InWidget->SetCursor(EMouseCursor::GrabHandClosed);
		Reply = FReply::Handled().CaptureMouse(InWidget);
	}

	return Reply;
}

void FDopeSheetController::KeySelection()
{
	if (HasSelectionFlags(EDopeSheetSelectionFlags::RangeSelected))
	{
		// One undo step for the whole marquee, however many rows it keyed.
		const FScopedTransaction Transaction(
			NSLOCTEXT("DopeSheet", "KeyDopeSheetSelection_Transaction", "Add Timeline Sections"));

		bool bKeyedAny = false;
		for (int i = SelectionStartRow; i <= SelectionEndRow; i++)
		{
			if (Rows.IsValidIndex(i))
			{
				UDopeSheetTrackBase* SelectedTrack = Rows[i].Track;
				if (SelectedTrack)
				{
					// The marquee is in display time; a side-by-side row is drawn shifted by its offset.
					const TSharedPtr<FDopeSheetTrackViewModel> TrackModel = FindTrackModel(SelectedTrack);
					const double Offset = TrackModel ? TrackModel->DisplayTimeOffset : 0.0;

					// KeyTimeRange notifies the track itself, which is what queues the bake.
					SelectedTrack->KeyTimeRange(SelectionStartTime - Offset, SelectionEndTime - Offset);
					bKeyedAny = true;
				}
			}
		}

		if (bKeyedAny)
		{
			AddDirtyFlags(EDopeSheetFlags::RebuildTracks);
			ForceUpdate();
		}

		ClearSelection();
	}
}

void FDopeSheetController::SetSelectionFlags(EDopeSheetSelectionFlags InFlags)
{
	SelectionFlags |= InFlags;
}

bool FDopeSheetController::HasSelectionFlags(EDopeSheetSelectionFlags FlagsToCheck) const
{
	return (SelectionFlags & FlagsToCheck) > EDopeSheetSelectionFlags::None;
}

void FDopeSheetController::BeginSelection(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FVector2f MouseLocationAbsolute = InMouseEvent.GetScreenSpacePosition();
	FVector2f MouseLocation         = InGeometry.AbsoluteToLocal(MouseLocationAbsolute);

	Selection_Start = MouseLocation;
	Selection_End   = Selection_Start;

	SelectionStartRow = -1;
	SelectionEndRow   = -1;

	SelectionFlags &= ~EDopeSheetSelectionFlags::RangeSelected;
}

void FDopeSheetController::DragSelection(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FVector2f MouseLocationAbsolute = InMouseEvent.GetScreenSpacePosition();
	FVector2f MouseLocation         = InGeometry.AbsoluteToLocal(MouseLocationAbsolute);
	Selection_End                   = MouseLocation;

	const double StartTime = ConvertXCoordToTime(Selection_Start.X, InGeometry);
	const double EndTime   = ConvertXCoordToTime(Selection_End.X, InGeometry);

	// Snaps to frames like the group move does; Shift drags freely.
	const bool bSnapToFrame = !InMouseEvent.IsShiftDown();
	SelectionStartTime      = bSnapToFrame ? SnapTimeToNearestFrame(StartTime) : StartTime;
	SelectionEndTime        = bSnapToFrame ? SnapTimeToNearestFrame(EndTime) : EndTime;

	SetPlayHeadTime(SelectionEndTime, true);

	if (Rows.IsEmpty())
	{
		return;
	}

	const float TopY    = FMath::Min(Selection_Start.Y, Selection_End.Y);
	const float BottomY = FMath::Max(Selection_Start.Y, Selection_End.Y);

	// Find which rows the selection spans. Both ends default to the last row so a drag that runs
	// off the bottom of the track area selects through to the end rather than falling back to 0.
	const int LastRow = Rows.Num() - 1;

	const int32 StartRow = RowAtLocalY(TopY);
	SelectionStartRow = (StartRow != INDEX_NONE) ? StartRow : LastRow;

	// The bottom edge is exclusive: a drag ending exactly on a row boundary must not pull in the
	// row below it, which RowAtLocalY (whose test is `Y < Bottom`) would otherwise do.
	int32 EndRow = LastRow;
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		if (BottomY <= Rows[i].Bottom())
		{
			EndRow = i;
			break;
		}
	}
	SelectionEndRow = EndRow;

	SelectionStartRow = FMath::Clamp(SelectionStartRow, 0, LastRow);
	SelectionEndRow   = FMath::Clamp(SelectionEndRow, SelectionStartRow, LastRow);
}

void FDopeSheetController::EndSelection()
{
	SelectionFlags &= ~EDopeSheetSelectionFlags::Selecting;

	// Normalise the range so nothing downstream (keying, the committed box, the group move) has to
	// cope with an inverted one from a right-to-left drag.
	if (SelectionStartTime > SelectionEndTime)
	{
		Swap(SelectionStartTime, SelectionEndTime);
	}

	// A click rather than a drag reads as "deselect" — leaving a zero-width box behind would give
	// the user an invisible thing to grab.
	constexpr float ClickSlopPx = 3.f;
	if (FMath::Abs(Selection_End.X - Selection_Start.X) < ClickSlopPx
		&& FMath::Abs(Selection_End.Y - Selection_Start.Y) < ClickSlopPx)
	{
		ClearSelection();
		OnSectionSelected.Broadcast(TArray<UObject*>());
		return;
	}

	// The marquee always commits its segment selection; the snapped range box then stays on screen
	// as the handle the user grabs to move that selection.
	ProcessBoxSelection();

	if (HasSelectionFlags(EDopeSheetSelectionFlags::BoxSelect))
	{
		SelectionFlags &= ~EDopeSheetSelectionFlags::BoxSelect;
	}
	else
	{
		SetSelectionFlags(EDopeSheetSelectionFlags::RangeSelected);
	}
}

void FDopeSheetController::ClearSelection()
{
	// A pending group move must not outlive the selection it is carrying. Dropping the transaction
	// here closes it, keeping whatever was applied so far as one undo step.
	bIsMovingSelection = false;
	SelectionMoveEntries.Reset();
	SelectionMoveTransaction.Reset();

	SelectionFlags = EDopeSheetSelectionFlags::None;

	Selection_Start = FVector2f(0, 0);
	Selection_End   = FVector2f(0, 0);

	SelectionStartRow   = -1;
	SelectionEndRow     = -1;
	SelectionStartFrame = -1;
	SelectionEndFrame   = -1;

	SelectionStartTime = -1;
	SelectionEndTime   = -1;

	SelectedSections.Empty();
}

void FDopeSheetController::SelectSection(TSharedPtr<FDopeSheetSectionViewModel>& SelectedSection, bool bIsAdditive)
{
	if (!bIsAdditive)
	{
		SelectedSections.Reset();

		// Clicking a single segment supersedes any committed marquee, so the box must go with it.
		SelectionFlags &= ~EDopeSheetSelectionFlags::RangeSelected;
	}

	SelectedSections.AddUnique(SelectedSection);

	TArray<UObject*> NewSelection;
	for (auto SectionModel : SelectedSections)
	{
		NewSelection.Add(SectionModel->Section);
	}

	OnSectionSelected.Broadcast(NewSelection);
}

bool FDopeSheetController::SelectSegment(const UDopeSheetTrackSegment* Segment)
{
	const TSharedPtr<FDopeSheetTrackViewModel> TrackModel = Segment ? FindTrackModel(Segment->GetOwningTrack()) : nullptr;
	if (!TrackModel)
	{
		return false;
	}

	for (TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : TrackModel->SectionModels)
	{
		if (SectionModel && SectionModel->Section == Segment)
		{
			SelectSection(SectionModel, /*bIsAdditive=*/false);
			return true;
		}
	}
	return false;
}

void FDopeSheetController::DeleteSelection()
{
	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "DeleteDopeSheetSelection_Transaction",
		"Delete Selection"));

	for (auto SectionModel : SelectedSections)
	{
		UDopeSheetTrackBase* Track = SectionModel->TrackModelPtr->ObjPtr;

		if (!Track || !SectionModel->Section)
		{
			continue;
		}

		// Modify BEFORE the write -- it snapshots what the undo restores -- and no MarkAsGarbage: the
		// undo puts this segment back into Segments, and a garbage-flagged object there is a crash
		// waiting for the next GC.  The transaction buffer keeps it alive for redo; nothing else does.
		Track->Modify();
		Track->Segments.Remove(SectionModel->Section);
		Track->NotifyTrackPropertiesChanged();

	}

	ClearSelection();
	OnSectionSelected.Broadcast(TArray<UObject*>());
}

//////////////////////////////////////////////////////////////////////////
// Marquee selection
//////////////////////////////////////////////////////////////////////////
void FDopeSheetController::ProcessBoxSelection()
{
	SelectedSections.Reset();

	if (SelectionStartRow < 0 || SelectionEndRow < 0)
	{
		OnSectionSelected.Broadcast(TArray<UObject*>());
		return;
	}

	const double MinTime = FMath::Min(SelectionStartTime, SelectionEndTime);
	const double MaxTime = FMath::Max(SelectionStartTime, SelectionEndTime);

	for (int32 Row = SelectionStartRow; Row <= SelectionEndRow; ++Row)
	{
		if (!Rows.IsValidIndex(Row))
		{
			continue;
		}

		TSharedPtr<FDopeSheetTrackViewModel> TrackModel = FindTrackModel(Rows[Row].Track);
		if (!TrackModel)
		{
			continue;
		}

		// The box is in display time; a side-by-side row is drawn shifted by its offset.
		const double Offset = TrackModel->DisplayTimeOffset;

		for (TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : TrackModel->SectionModels)
		{
			if (!SectionModel || !SectionModel->Section)
			{
				continue;
			}

			// Overlap, not containment — a segment only partly under the box still counts, and a
			// zero-length one (a keyframe or a section marker) counts when the box crosses it.
			const double SectionStart = FMath::Min(SectionModel->StartTime, SectionModel->EndTime) + Offset;
			const double SectionEnd   = FMath::Max(SectionModel->StartTime, SectionModel->EndTime) + Offset;

			if (SectionStart <= MaxTime && SectionEnd >= MinTime)
			{
				SelectedSections.Add(SectionModel);
			}
		}
	}

	TArray<UObject*> NewSelection;
	NewSelection.Reserve(SelectedSections.Num());
	for (const TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : SelectedSections)
	{
		NewSelection.Add(SectionModel->Section);
	}
	OnSectionSelected.Broadcast(NewSelection);
}

void FDopeSheetController::ReconcileSelectedSections()
{
	TArray<UDopeSheetTrackSegment*> SelectedSegments;
	SelectedSegments.Reserve(SelectedSections.Num());
	for (const TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : SelectedSections)
	{
		if (SectionModel && SectionModel->Section)
		{
			SelectedSegments.AddUnique(SectionModel->Section);
		}
	}

	if (SelectedSegments.IsEmpty())
	{
		return;
	}

	SelectedSections.Reset();
	for (const FDopeSheetTrackViewModelRef& Root : RootTracks)
	{
		TArray<FDopeSheetTrackViewModelRef> Models;
		Models.Add(Root);
		Models.Append(Root->Children);

		for (const FDopeSheetTrackViewModelRef& Model : Models)
		{
			for (TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : Model->SectionModels)
			{
				if (SectionModel && SelectedSegments.Contains(SectionModel->Section))
				{
					SelectedSections.Add(SectionModel);
				}
			}
		}
	}
}

//////////////////////////////////////////////////////////////////////////
// Group move — dragging a committed marquee along the timeline
//////////////////////////////////////////////////////////////////////////
FSlateRect FDopeSheetController::GetCommittedSelectionLocalRect() const
{
	// X is rebuilt from the time range rather than kept as pixels, so the box tracks its segments
	// through pan, zoom and the move itself.
	const float Left = static_cast<float>(
		TimeToXOffset(FMath::Min(SelectionStartTime, SelectionEndTime), CachedGeometry));
	const float Right = static_cast<float>(
		TimeToXOffset(FMath::Max(SelectionStartTime, SelectionEndTime), CachedGeometry));

	float Top    = FMath::Min(Selection_Start.Y, Selection_End.Y);
	float Bottom = FMath::Max(Selection_Start.Y, Selection_End.Y);

	// Y snaps to whole rows whenever the row span is known.  Top is the first row's CONTENT top so
	// the box hugs the rows rather than swallowing the divider above them.
	if (Rows.IsValidIndex(SelectionStartRow)
		&& Rows.IsValidIndex(SelectionEndRow)
		&& SelectionStartRow <= SelectionEndRow)
	{
		Top    = RowTop(SelectionStartRow);
		Bottom = RowBottom(SelectionEndRow);
	}

	return FSlateRect(Left, Top, Right, Bottom);
}

bool FDopeSheetController::IsPointInsideCommittedSelection(const FVector2D& ScreenPos) const
{
	if (!HasSelectionFlags(EDopeSheetSelectionFlags::RangeSelected) || SelectedSections.IsEmpty())
	{
		return false;
	}

	const FSlateRect Rect  = GetCommittedSelectionLocalRect();
	const FVector2f  Local = CachedGeometry.AbsoluteToLocal(FVector2f(ScreenPos));

	return Local.X >= Rect.Left && Local.X <= Rect.Right
		&& Local.Y >= Rect.Top && Local.Y <= Rect.Bottom;
}

void FDopeSheetController::BeginSelectionMove(const FVector2D& ScreenPos)
{
	SelectionMoveEntries.Reset();

	for (const TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : SelectedSections)
	{
		if (!SectionModel || !SectionModel->Section || !SectionModel->TrackModelPtr)
		{
			continue;
		}

		UDopeSheetTrackBase* Track = SectionModel->TrackModelPtr->ObjPtr;

		// Sequence-style tracks lay their segments out end to end, so segment times there are
		// derived from that layout rather than authored — moving them would dirty the asset
		// without moving anything on screen.
		if (!Track || !Track->CanMoveSegmentsFreely())
		{
			continue;
		}

		FDopeSheetGroupMoveEntry& Entry = SelectionMoveEntries.AddDefaulted_GetRef();
		Entry.Track             = Track;
		Entry.Segment           = SectionModel->Section;
		Entry.OriginalStartTime = SectionModel->Section->StartTime;
		Entry.OriginalEndTime   = SectionModel->Section->EndTime;
	}

	if (SelectionMoveEntries.IsEmpty())
	{
		return;
	}

	bIsMovingSelection       = true;
	SelectionMoveDelta       = 0.0;
	SelectionMoveGrabTime    = AbsoluteXCoordToTime(ScreenPos.X);
	SelectionMoveOriginStart = SelectionStartTime;
	SelectionMoveOriginEnd   = SelectionEndTime;

	SelectionMoveTransaction = MakeUnique<FScopedTransaction>(
		NSLOCTEXT("DopeSheet", "MoveDopeSheetSelection_Transaction", "Move Timeline Selection"));

	// Modifying the track as well as the segments makes its PostEditUndo fire, which rebuilds the dope
	// sheet from the restored times and re-queues the bake.
	for (const FDopeSheetGroupMoveEntry& Entry : SelectionMoveEntries)
	{
		if (UDopeSheetTrackBase* Track = Entry.Track.Get())
		{
			Track->Modify();
		}
		if (UDopeSheetTrackSegment* Segment = Entry.Segment.Get())
		{
			Segment->Modify();
		}
	}
}

void FDopeSheetController::UpdateSelectionMove(const FVector2D& ScreenPos, bool bSnapToFrame)
{
	if (!bIsMovingSelection)
	{
		return;
	}

	double Delta = AbsoluteXCoordToTime(ScreenPos.X) - SelectionMoveGrabTime;

	// Snap the earliest start edge in the set to a frame boundary and shift everything by that same
	// amount, so the selection keeps its internal spacing instead of collapsing onto one frame.
	if (bSnapToFrame && !SelectionMoveEntries.IsEmpty())
	{
		double EarliestStart = TNumericLimits<double>::Max();
		for (const FDopeSheetGroupMoveEntry& Entry : SelectionMoveEntries)
		{
			EarliestStart = FMath::Min(EarliestStart, Entry.OriginalStartTime);
		}
		Delta = SnapTimeToNearestFrame(EarliestStart + Delta) - EarliestStart;
	}

	if (FMath::IsNearlyEqual(Delta, SelectionMoveDelta))
	{
		return;
	}
	SelectionMoveDelta = Delta;

	TArray<UDopeSheetTrackBase*> TouchedTracks;
	for (const FDopeSheetGroupMoveEntry& Entry : SelectionMoveEntries)
	{
		UDopeSheetTrackSegment* Segment = Entry.Segment.Get();
		if (!Segment)
		{
			continue;
		}

		Segment->StartTime = Entry.OriginalStartTime + Delta;
		Segment->EndTime   = Entry.OriginalEndTime + Delta;

		if (UDopeSheetTrackBase* Track = Entry.Track.Get())
		{
			TouchedTracks.AddUnique(Track);
		}
	}

	// Keep the box glued to the segments it is carrying.
	SelectionStartTime = SelectionMoveOriginStart + Delta;
	SelectionEndTime   = SelectionMoveOriginEnd + Delta;

	// Rows are rebuilt from the segments, which is what gives the live preview — but that also
	// replaces every section view model, so the selection has to be re-pointed at the new ones.
	for (UDopeSheetTrackBase* Track : TouchedTracks)
	{
		Track->NotifyTrackPropertiesChanged();
	}
	ReconcileSelectedSections();
}

void FDopeSheetController::EndSelectionMove()
{
	if (!bIsMovingSelection)
	{
		return;
	}

	bIsMovingSelection = false;
	SelectionMoveEntries.Reset();

	// Dropping the transaction closes it, collapsing the whole drag into one undo step.
	SelectionMoveTransaction.Reset();

	ReconcileSelectedSections();

	TArray<UObject*> NewSelection;
	NewSelection.Reserve(SelectedSections.Num());
	for (const TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : SelectedSections)
	{
		if (SectionModel && SectionModel->Section)
		{
			NewSelection.Add(SectionModel->Section);
		}
	}
	OnSectionSelected.Broadcast(NewSelection);
}

FPaintGeometry FDopeSheetController::GetAdjustedSelectionGeometry(const FGeometry& InGeometry) const
{
	const FVector2f TopLeft(FMath::Min(Selection_Start.X, Selection_End.X),
	                        FMath::Min(Selection_Start.Y, Selection_End.Y));
	const FVector2f Size(FMath::Abs(Selection_Start.X - Selection_End.X),
	                     FMath::Abs(Selection_Start.Y - Selection_End.Y));

	if (HasSelectionFlags(EDopeSheetSelectionFlags::BoxSelect) || Rows.IsEmpty())
	{
		return InGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(TopLeft));
	}

	const FSlateRect Snapped = GetCommittedSelectionLocalRect();

	// Y always snaps to whole rows. X only follows the selected time range once the marquee is
	// committed — while it is still being dragged out, the raw cursor rect reads better.
	const bool  bCommitted = HasSelectionFlags(EDopeSheetSelectionFlags::RangeSelected);
	const float OffsetX    = bCommitted ? Snapped.Left : TopLeft.X;
	const float Width      = bCommitted ? Snapped.GetSize().X : Size.X;

	return InGeometry.ToPaintGeometry(FVector2f(Width, Snapped.GetSize().Y),
	                                  FSlateLayoutTransform(FVector2f(OffsetX, Snapped.Top)));
}

//////////////////////////////////////////////////////////////////////////
// Draw Selection Box
//////////////////////////////////////////////////////////////////////////
void FDopeSheetController::DrawSelection(FSlateWindowElementList& OutDrawElements, uint32 LayerId,
	const FGeometry&                                              AllottedGeometry) const
{
	if (HasSelectionFlags(EDopeSheetSelectionFlags::Selecting | EDopeSheetSelectionFlags::RangeSelected))
	{
		// Looked up per paint, not cached in statics: a static outlives a style re-initialise.
		const FSlateBrush* SelectionBoxBrush = FMontageGraphEditorStyle::Get().GetBrush(
			"MontageGraph.DopeSheet.Border.Selecting");
		const FSlateBrush* SelectionCommittedBoxBrush = FMontageGraphEditorStyle::Get().GetBrush(
			"MontageGraph.DopeSheet.Border.Selected");

		const bool bIsSelectionRange = HasSelectionFlags(EDopeSheetSelectionFlags::RangeSelected);

		FLinearColor SelectionBoxColor = FLinearColor::White;
		SelectionBoxColor.A            = bIsSelectionRange ? 1.f : 0.75f;

		FPaintGeometry SelectionBoxGeometry = GetAdjustedSelectionGeometry(AllottedGeometry);
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId + 2, // Draw above the cells
			SelectionBoxGeometry,
			bIsSelectionRange ? SelectionCommittedBoxBrush : SelectionBoxBrush,
			ESlateDrawEffect::None,
			SelectionBoxColor
			);

		const FSlateFontInfo SelectionFontInfo = FAppStyle::GetFontStyle("Graph.VectorEditableTextBox");

		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId + 1,
			SelectionBoxGeometry,
			FString::Printf(TEXT("[%.2f-%.2f]"),
				SelectionStartTime,
				SelectionEndTime),
			SelectionFontInfo,
			ESlateDrawEffect::None,
			FLinearColor::White
			);
	}
}
#endif
