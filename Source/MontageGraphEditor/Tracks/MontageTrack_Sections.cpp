// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_Sections.h"

#include "Algo/StableSort.h"
#include "Animation/AnimMontage.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "MontageGraphEditorStyle.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"

#define LOCTEXT_NAMESPACE "SMontageSectionsTrackTimeline"

void SMontageSectionsTrackTimeline::Construct(const FArguments& InArgs, const TSharedPtr<FDopeSheetTrackViewModel>& TrackModelPtr)
{
	SDopeSheetTrackTimeline::Construct(SDopeSheetTrackTimeline::FArguments(), TrackModelPtr);
}

void SMontageSectionsTrackTimeline::RegenerateSegments()
{
	// No child widgets: a zero-length section widget is invisible, and its resize handles would sit
	// on the marker and steal the click that drags it.  The view models still back selection and
	// the marquee.
	TrackSegmentWidgets.Reset();

	if (TrackModel.IsValid())
	{
		TrackModel->SectionModels.Reset();
		if (UDopeSheetTrackBase* Track = TrackModel->ObjPtr)
		{
			for (UDopeSheetTrackSegment* Segment : Track->Segments)
			{
				if (Segment)
				{
					TrackModel->SectionModels.Add(MakeShared<FDopeSheetSectionViewModel>(Segment, TrackModel.Get()));
				}
			}
		}
	}

	Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
}

void SMontageSectionsTrackTimeline::SelectMarker(int32 SegmentIndex)
{
	if (!TrackModel || !TrackModel->Controller || !TrackModel->ObjPtr
		|| !TrackModel->ObjPtr->Segments.IsValidIndex(SegmentIndex))
	{
		return;
	}

	const UDopeSheetTrackSegment* Segment = TrackModel->ObjPtr->Segments[SegmentIndex];
	for (TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : TrackModel->SectionModels)
	{
		if (SectionModel && SectionModel->Section == Segment)
		{
			TrackModel->Controller->SelectSection(SectionModel, false);
			return;
		}
	}
}

// ----------------------------------------------------------------
// Hit-test — returns the marker index under LocalPos, or -1
// ----------------------------------------------------------------

int32 SMontageSectionsTrackTimeline::HitTestMarker(const FGeometry& Geometry, const FVector2f& LocalPos) const
{
	UMontageTrack_Sections* Track = TrackModel ? Cast<UMontageTrack_Sections>(TrackModel->ObjPtr) : nullptr;
	if (!Track || !TrackModel->Controller)
		return -1;

	for (int32 i = 0; i < Track->Segments.Num(); i++)
	{
		UMontageSectionsTrack_Marker* Marker = Cast<UMontageSectionsTrack_Marker>(Track->Segments[i]);
		if (!Marker)
			continue;

		const float X = static_cast<float>(TrackModel->Controller->TimeToXOffset(
			Marker->StartTime + GetDisplayTimeOffset(), Geometry));
		if (FMath::Abs(LocalPos.X - X) < 8.f)
		{
			return i;
		}
	}
	return -1;
}

// ----------------------------------------------------------------
// Mouse handling
// ----------------------------------------------------------------

FReply SMontageSectionsTrackTimeline::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!TrackModel || !TrackModel->Controller)
		return FReply::Unhandled();

	// A press inside a committed marquee belongs to the group move the track area runs, so let it
	// bubble instead of collapsing the selection down to the one segment under the cursor.
	if (TrackModel->Controller->IsPointInsideCommittedSelection(InMouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Unhandled();
	}

	const FVector2f MouseLocation = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());

	// ── Left-click: start drag-scrub if the cursor is over a marker ──────────
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const int32 HitIndex = HitTestMarker(InGeometry, MouseLocation);
		if (HitIndex >= 0)
		{
			UMontageTrack_Sections*       Track  = Cast<UMontageTrack_Sections>(TrackModel->ObjPtr);
			UMontageSectionsTrack_Marker* Marker =
				Track ? Cast<UMontageSectionsTrack_Marker>(Track->Segments[HitIndex]) : nullptr;

			if (Marker)
			{
				// Through the controller, so the details panel shows the marker like any other segment.
				SelectMarker(HitIndex);

				DragMarkerIndex      = HitIndex;
				DragStartTime        = Marker->StartTime;
				bDragTransactionOpen = false;
				return FReply::Handled().CaptureMouse(SharedThis(this));
			}
		}
		return FReply::Unhandled();
	}

	// RMB is left unhandled so it bubbles up to the track area, where the controller engages
	// right-drag panning (and calls OpenContextMenuAt on release when no pan occurred).
	return FReply::Unhandled();
}

FReply SMontageSectionsTrackTimeline::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// ── Left-release: commit drag ─────────────────────────────────────────────
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
	{
		// Close the transaction (commits the move to the undo stack).
		ActiveDragTransaction.Reset();
		bDragTransactionOpen = false;
		DragMarkerIndex      = -1;
		return FReply::Handled().ReleaseMouseCapture();
	}

	return FReply::Unhandled().ReleaseMouseCapture();
}

void SMontageSectionsTrackTimeline::OpenContextMenuAt(const FVector2D& ScreenPos)
{
	if (!TrackModel || !TrackModel->Controller)
	{
		return;
	}

	const FGeometry& Geometry   = GetCachedGeometry();
	const FVector2f  LocalPos   = Geometry.AbsoluteToLocal(FVector2f(ScreenPos));

	ContextSegmentIndex = HitTestMarker(Geometry, LocalPos);

	const FSlateRect ViewRect   = TrackModel->Controller->EditableRect;
	const float      SetAtCoord = FMath::Clamp(LocalPos.X, ViewRect.Left, ViewRect.Right);
	LastRightClickTime          = TrackModel->Controller->ConvertXCoordToTime(SetAtCoord, Geometry) - GetDisplayTimeOffset();

	if (ContextSegmentIndex >= 0)
	{
		SelectMarker(ContextSegmentIndex);
	}

	ShowContextMenu(ScreenPos, ContextSegmentIndex >= 0);
}

FReply SMontageSectionsTrackTimeline::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Only process drag-scrub when we own the mouse and a marker is being dragged
	if (!HasMouseCapture() || DragMarkerIndex < 0 || !TrackModel || !TrackModel->Controller)
	{
		return SDopeSheetTrackTimeline::OnMouseMove(MyGeometry, MouseEvent);
	}

	UMontageTrack_Sections* Track = Cast<UMontageTrack_Sections>(TrackModel->ObjPtr);
	if (!Track || !Track->Segments.IsValidIndex(DragMarkerIndex))
		return FReply::Handled();

	UMontageSectionsTrack_Marker* Marker =
		Cast<UMontageSectionsTrack_Marker>(Track->Segments[DragMarkerIndex]);

	// "Default" section is pinned to 0 — never let it move, and never open an empty transaction for it.
	if (!Marker || Marker->SectionName == FName("Default"))
		return FReply::Handled();

	// Open the undo transaction on first movement
	if (!bDragTransactionOpen)
	{
		ActiveDragTransaction = MakeUnique<FScopedTransaction>(
			NSLOCTEXT("MontageTrack", "MoveSectionMarkerTx", "Move Section Marker"));
		Track->Modify();
		Marker->Modify();
		bDragTransactionOpen = true;
	}

	// Convert pixel position → timeline time
	const FVector2f  LocalPos = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	const FSlateRect ViewRect = TrackModel->Controller->EditableRect;
	const float      ClampedX = FMath::Clamp(LocalPos.X, ViewRect.Left, ViewRect.Right);
	const double     NewTime  = TrackModel->Controller->ConvertXCoordToTime(ClampedX, MyGeometry) - GetDisplayTimeOffset();

	// Snap markers to keyframes by default; hold Shift for free, precise positioning.
	const double SnappedTime = MouseEvent.IsShiftDown()
		? NewTime
		: TrackModel->Controller->SnapTimeToNearestFrame(NewTime + GetDisplayTimeOffset()) - GetDisplayTimeOffset();

	Marker->StartTime = SnappedTime;
	Marker->EndTime   = SnappedTime;

	Track->NotifyTrackPropertiesChanged();
	return FReply::Handled();
}

FCursorReply SMontageSectionsTrackTimeline::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	// Show a horizontal resize cursor whenever the pointer is over a draggable marker
	if (TrackModel && TrackModel->Controller)
	{
		const FVector2f LocalPos = MyGeometry.AbsoluteToLocal(CursorEvent.GetScreenSpacePosition());
		const int32     HitIndex = HitTestMarker(MyGeometry, LocalPos);
		if (HitIndex >= 0)
		{
			UMontageTrack_Sections* Track = Cast<UMontageTrack_Sections>(TrackModel->ObjPtr);
			if (Track && Track->Segments.IsValidIndex(HitIndex))
			{
				UMontageSectionsTrack_Marker* Marker =
					Cast<UMontageSectionsTrack_Marker>(Track->Segments[HitIndex]);
				// "Default" is pinned — keep default cursor to hint it can't be moved
				if (Marker && Marker->SectionName != FName("Default"))
				{
					return FCursorReply::Cursor(EMouseCursor::ResizeLeftRight);
				}
			}
		}
	}
	return SDopeSheetTrackTimeline::OnCursorQuery(MyGeometry, CursorEvent);
}

void SMontageSectionsTrackTimeline::MakeTrackContextMenu(FMenuBuilder& MenuBuilder)
{
	UMontageTrack_Sections* Track = TrackModel ? Cast<UMontageTrack_Sections>(TrackModel->ObjPtr) : nullptr;
	if (!Track)
		return;

	// The menu is a floating window that can outlive this row, so its actions capture what they edit
	// weakly and by value rather than through `this`.
	const TWeakObjectPtr<UMontageTrack_Sections> WeakTrack = Track;
	const double                                 AtTime    = LastRightClickTime;

	MenuBuilder.BeginSection("AddSection", LOCTEXT("AddSectionHeader", "Add Section"));
	{
		TSharedRef<SEditableTextBox> NameBox =
			SNew(SEditableTextBox)
			.HintText(LOCTEXT("SectionNameHint", "New Section name..."))
			.OnTextCommitted_Lambda([WeakTrack, AtTime](const FText& Text, ETextCommit::Type CommitType) {
				if (CommitType != ETextCommit::OnEnter || Text.IsEmpty())
					return;

				UMontageTrack_Sections* SectionsTrack = WeakTrack.Get();
				if (!SectionsTrack)
					return;

				const FScopedTransaction Transaction(LOCTEXT("AddSectionTx", "Add Montage Section"));
				SectionsTrack->Modify();

				UMontageSectionsTrack_Marker* NewMarker = NewObject<UMontageSectionsTrack_Marker>(SectionsTrack, NAME_None, RF_Transactional);
				NewMarker->SectionName                  = FName(*Text.ToString());
				NewMarker->StartTime                    = AtTime;
				NewMarker->EndTime                      = AtTime;
				SectionsTrack->Segments.Add(NewMarker);
				SectionsTrack->NotifyTrackPropertiesChanged();
				FSlateApplication::Get().DismissAllMenus();
			});

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(4.f, 2.f).FillWidth(1.f)
			[
				NameBox
			],
			FText::GetEmpty(), false);
	}
	MenuBuilder.EndSection();
}

void SMontageSectionsTrackTimeline::MakeSegmentContextMenu(FMenuBuilder& MenuBuilder)
{
	UMontageTrack_Sections* Track = TrackModel ? Cast<UMontageTrack_Sections>(TrackModel->ObjPtr) : nullptr;
	if (!Track || !Track->Segments.IsValidIndex(ContextSegmentIndex))
		return;

	UMontageSectionsTrack_Marker* Marker =
		Cast<UMontageSectionsTrack_Marker>(Track->Segments[ContextSegmentIndex]);
	if (!Marker)
		return;

	const TWeakObjectPtr<UMontageTrack_Sections>       WeakTrack  = Track;
	const TWeakObjectPtr<UMontageSectionsTrack_Marker> WeakMarker = Marker;

	// ── Section name & rename ────────────────────────────────────────────────
	MenuBuilder.BeginSection("SectionOps", FText::FromName(Marker->SectionName));
	{
		// Inline rename
		TSharedRef<SEditableTextBox> NameBox =
			SNew(SEditableTextBox)
			.Text(FText::FromName(Marker->SectionName))
			.OnTextCommitted_Lambda([WeakTrack, WeakMarker](const FText& Text, ETextCommit::Type CommitType) {
				if (CommitType != ETextCommit::OnEnter || Text.IsEmpty())
					return;

				UMontageTrack_Sections*       SectionsTrack  = WeakTrack.Get();
				UMontageSectionsTrack_Marker* EditedMarker = WeakMarker.Get();
				if (!SectionsTrack || !EditedMarker)
					return;

				const FName OldName = EditedMarker->SectionName;
				const FName NewName = FName(*Text.ToString());

				const FScopedTransaction Transaction(LOCTEXT("RenameSectionTx", "Rename Montage Section"));
				SectionsTrack->Modify();
				EditedMarker->Modify();
				EditedMarker->SectionName = NewName;

				// Patch any NextSectionName references that pointed at the old name
				for (UDopeSheetTrackSegment* Seg : SectionsTrack->Segments)
				{
					if (UMontageSectionsTrack_Marker* OtherMarker = Cast<UMontageSectionsTrack_Marker>(Seg))
					{
						if (OtherMarker != EditedMarker && OtherMarker->NextSectionName == OldName)
						{
							OtherMarker->Modify();
							OtherMarker->NextSectionName = NewName;
						}
					}
				}

				SectionsTrack->NotifyTrackPropertiesChanged();
				FSlateApplication::Get().DismissAllMenus();
			});

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(4.f, 2.f).FillWidth(1.f)
			[
				NameBox
			],
			LOCTEXT("RenameLabel", "Name"));
	}
	MenuBuilder.EndSection();

	// ── Next-section link ─────────────────────────────────────────────────────
	// Collect all section names so we can offer them as link targets
	TArray<FName> AllSectionNames;
	for (UDopeSheetTrackSegment* Seg : Track->Segments)
	{
		if (const UMontageSectionsTrack_Marker* M = Cast<UMontageSectionsTrack_Marker>(Seg))
		{
			AllSectionNames.AddUnique(M->SectionName);
		}
	}

	const auto SetNextSection = [WeakTrack, WeakMarker](const FName NextName, const FText& TransactionText)
	{
		UMontageTrack_Sections*       SectionsTrack  = WeakTrack.Get();
		UMontageSectionsTrack_Marker* EditedMarker = WeakMarker.Get();
		if (!SectionsTrack || !EditedMarker)
			return;

		const FScopedTransaction Transaction(TransactionText);
		SectionsTrack->Modify();
		EditedMarker->Modify();
		EditedMarker->NextSectionName = NextName;
		SectionsTrack->NotifyTrackPropertiesChanged();
	};

	MenuBuilder.BeginSection("SectionLink", LOCTEXT("SectionLinkHeader", "Link — Next Section"));
	{
		const FName CurrentNext = Marker->NextSectionName;

		// "None (fall through)" entry — clears the link
		MenuBuilder.AddMenuEntry(
			LOCTEXT("NextSectionNone", "None  (fall through)"),
			LOCTEXT("NextSectionNoneTT", "Play the following section in timeline order when this section ends."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([SetNextSection]() {
					SetNextSection(NAME_None, LOCTEXT("LinkSectionTx", "Clear Section Link"));
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([CurrentNext]() {
					return CurrentNext == NAME_None;
				})),
			NAME_None,
			EUserInterfaceActionType::RadioButton);

		// One entry per section name (including self — a self-link creates a loop)
		for (const FName& TargetName : AllSectionNames)
		{
			const bool bIsSelf = (TargetName == Marker->SectionName);

			FText EntryLabel = bIsSelf
								   ? FText::Format(LOCTEXT("NextSectionLoopFmt", "{0}  (loop)"), FText::FromName(TargetName))
								   : FText::FromName(TargetName);

			FText EntryTooltip = bIsSelf
									 ? LOCTEXT("NextSectionLoopTT", "Loop back to the start of this section.")
									 : FText::Format(LOCTEXT("NextSectionLinkTT", "Jump to section '{0}' when this section ends."),
										 FText::FromName(TargetName));

			MenuBuilder.AddMenuEntry(
				EntryLabel,
				EntryTooltip,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([SetNextSection, TargetName]() {
						SetNextSection(TargetName, LOCTEXT("LinkSectionTx2", "Link Montage Sections"));
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([CurrentNext, TargetName]() {
						return CurrentNext == TargetName;
					})),
				NAME_None,
				EUserInterfaceActionType::RadioButton);
		}
	}
	MenuBuilder.EndSection();

	// ── Danger zone ───────────────────────────────────────────────────────────
	MenuBuilder.BeginSection("SectionDelete", FText::GetEmpty());
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("DeleteSection", "Delete Section"),
			FText::GetEmpty(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateLambda([WeakTrack, WeakMarker]() {
				UMontageTrack_Sections*       SectionsTrack  = WeakTrack.Get();
				UMontageSectionsTrack_Marker* EditedMarker = WeakMarker.Get();
				if (!SectionsTrack || !EditedMarker || !SectionsTrack->Segments.Contains(EditedMarker))
					return;

				const FName NameBeingDeleted = EditedMarker->SectionName;

				const FScopedTransaction Transaction(LOCTEXT("DeleteSectionTx", "Delete Montage Section"));
				SectionsTrack->Modify();

				// Clear any NextSectionName refs pointing at the deleted section
				for (UDopeSheetTrackSegment* Seg : SectionsTrack->Segments)
				{
					if (UMontageSectionsTrack_Marker* OtherMarker = Cast<UMontageSectionsTrack_Marker>(Seg))
					{
						if (OtherMarker->NextSectionName == NameBeingDeleted)
						{
							OtherMarker->Modify();
							OtherMarker->NextSectionName = NAME_None;
						}
					}
				}

				SectionsTrack->Segments.Remove(EditedMarker);
				SectionsTrack->NotifyTrackPropertiesChanged();
			})));
	}
	MenuBuilder.EndSection();
}

// ─────────────────────────────────────────────────────────────────────────────
// Helper: approximate a cubic bezier as a polyline (N+1 points, N segments).
// P0/P3 = endpoints, P1/P2 = control points.
// ─────────────────────────────────────────────────────────────────────────────
static TArray<FVector2D> MakeBezierPolyline(
	FVector2D P0, FVector2D P1, FVector2D P2, FVector2D P3, int32 Steps = 16)
{
	TArray<FVector2D> Points;
	Points.Reserve(Steps + 1);
	for (int32 i = 0; i <= Steps; ++i)
	{
		const float t  = static_cast<float>(i) / static_cast<float>(Steps);
		const float u  = 1.f - t;
		const float b0 = u * u * u;
		const float b1 = 3.f * u * u * t;
		const float b2 = 3.f * u * t * t;
		const float b3 = t * t * t;
		Points.Add(FVector2D(
			b0 * P0.X + b1 * P1.X + b2 * P2.X + b3 * P3.X,
			b0 * P0.Y + b1 * P1.Y + b2 * P2.Y + b3 * P3.Y));
	}
	return Points;
}

// ─────────────────────────────────────────────────────────────────────────────
// Helper: approximate a semicircular arc centred at (CX, CY) with given radius,
// going from StartAngleDeg to EndAngleDeg (degrees, CCW).
// ─────────────────────────────────────────────────────────────────────────────
static TArray<FVector2D> MakeArcPolyline(
	float CX, float CY, float Radius, float StartAngleDeg, float EndAngleDeg, int32 Steps = 20)
{
	TArray<FVector2D> Points;
	Points.Reserve(Steps + 1);
	const float StartRad = FMath::DegreesToRadians(StartAngleDeg);
	const float EndRad   = FMath::DegreesToRadians(EndAngleDeg);
	for (int32 i = 0; i <= Steps; ++i)
	{
		const float A = FMath::Lerp(StartRad, EndRad, static_cast<float>(i) / static_cast<float>(Steps));
		Points.Add(FVector2D(CX + Radius * FMath::Cos(A), CY - Radius * FMath::Sin(A)));
	}
	return Points;
}

int32 SMontageSectionsTrackTimeline::OnPaint(
	const FPaintArgs&        Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	const FWidgetStyle&      InWidgetStyle, bool    bParentEnabled) const
{
	int32 LayerId = SDopeSheetTrackTimeline::OnPaint(Args, AllottedGeometry, MyCullingRect,
		OutDrawElements, InLayerId, InWidgetStyle, bParentEnabled);

	UMontageTrack_Sections* Track = Cast<UMontageTrack_Sections>(TrackModel ? TrackModel->ObjPtr : nullptr);
	if (!Track || !TrackModel->Controller)
		return LayerId;

	const FVector2D    TrackSize = AllottedGeometry.GetLocalSize();
	const float        Width     = static_cast<float>(TrackSize.X);
	const float        Height    = static_cast<float>(TrackSize.Y);
	const FSlateBrush* White     = FAppStyle::GetBrush("WhiteBrush");

	// ── Fonts ─────────────────────────────────────────────────────────────────
	const FSlateFontInfo LabelFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FSlateFontInfo SmallFont = FCoreStyle::GetDefaultFontStyle("Regular", 7);

	// ── Palette ───────────────────────────────────────────────────────────────
	static const FLinearColor DefaultColor(1.00f, 0.85f, 0.20f, 1.0f); // gold
	static const FLinearColor UserColor(0.75f, 0.55f, 1.00f, 1.0f);    // violet
	static const FLinearColor DragColor(1.00f, 0.45f, 0.15f, 1.0f);    // orange-red (drag)
	static const FLinearColor LinkColor(0.90f, 0.75f, 0.30f, 0.55f);   // warm gold, subtle
	static const FLinearColor LoopColor(0.35f, 0.90f, 0.55f, 0.60f);   // mint green, subtle
	static const FLinearColor TextDark(0.05f, 0.05f, 0.05f, 1.0f);

	// ── Layout constants ──────────────────────────────────────────────────────
	// Flag tab geometry
	static const float TabH    = 14.f; // height of the coloured label tab
	static const float TabPadX = 3.f;  // text left-padding inside tab
	static const float TabMinW = 32.f; // never shrink the tab below this
	static const float TabMaxW = 72.f; // never grow wider than this
	// Arrowhead size
	static const float AHSize = 5.f;
	// Loop arc radius (drawn below the tab, above the stem body)
	static const float LoopR = 7.f;

	// ─────────────────────────────────────────────────────────────────────────
	// Pass 1: build per-marker data we reuse across passes
	// ─────────────────────────────────────────────────────────────────────────
	struct FMarkerInfo
	{
		const UMontageSectionsTrack_Marker* Marker   = nullptr;
		float                               X        = 0.f;   // pixel X of the marker stem
		float                               TabW     = 0.f;   // final tab width (clamped, never overflow into next)
		bool                                bFlipTab = false; // draw tab to the left of the stem instead of right
		FLinearColor                        Color;
	};

	TArray<FMarkerInfo> Infos;
	TMap<FName, float>  NameToX;

	// Gather, compute X
	for (UDopeSheetTrackSegment* Raw : Track->Segments)
	{
		const UMontageSectionsTrack_Marker* M = Cast<UMontageSectionsTrack_Marker>(Raw);
		if (!M)
			continue;
		FMarkerInfo Info;
		Info.Marker = M;
		Info.X      = static_cast<float>(TrackModel->Controller->TimeToXOffset(
			M->StartTime + GetDisplayTimeOffset(), AllottedGeometry));
		NameToX.Add(M->SectionName, Info.X);
		Infos.Add(Info);
	}

	// Sort by X so we can look up the next marker's position easily
	Infos.Sort([](const FMarkerInfo& A, const FMarkerInfo& B) { return A.X < B.X; });

	// Compute tab width and flip direction for each marker
	for (int32 i = 0; i < Infos.Num(); ++i)
	{
		FMarkerInfo& Info = Infos[i];

		// Max space to the right before the next marker (or the track edge)
		const float RightBound = (i + 1 < Infos.Num()) ? (Infos[i + 1].X - 2.f) : Width;
		const float LeftBound  = (i > 0) ? (Infos[i - 1].X + 2.f) : 0.f;

		const float SpaceRight = RightBound - Info.X;
		const float SpaceLeft  = Info.X - LeftBound;

		// Decide whether to flip: flip only when near the right edge of the track
		// and there is clearly more room on the left.
		Info.bFlipTab = (SpaceRight < TabMinW) && (SpaceLeft >= TabMinW);

		if (Info.bFlipTab)
		{
			Info.TabW = FMath::Clamp(FMath::Min(SpaceLeft, TabMaxW), TabMinW, TabMaxW);
		}
		else
		{
			Info.TabW = FMath::Clamp(FMath::Min(SpaceRight, TabMaxW), TabMinW, TabMaxW);
		}

		// Colour
		const int32 GlobalIdx = Track->Segments.IndexOfByPredicate(
			[&Info](UDopeSheetTrackSegment* S) { return S == Info.Marker; });
		if (GlobalIdx == DragMarkerIndex)
		{
			Info.Color = DragColor;
		}
		else
		{
			Info.Color = (Info.Marker->SectionName == FName("Default")) ? DefaultColor : UserColor;
		}
	}

	// ─────────────────────────────────────────────────────────────────────────
	// Pass 2: connection curves and loop arcs  (LayerId + 1)
	// Drawn first so the marker stems and tabs sit on top.
	//
	// Cross-section links are routed as nested "bridges": each drops from its
	// source into a horizontal lane, travels across, and rises to an arrowhead at
	// the target. Overlapping links are stacked into separate lanes (deeper = wider
	// span) so they never draw on top of one another — that stacking is what keeps
	// the visualization readable when several sections link at once.
	// ─────────────────────────────────────────────────────────────────────────

	// The band the bridges live in: below the tab + link-hint text, down to the track floor.
	const float BridgeAnchorY = TabH + 12.f;           // just under the per-tab hint label
	const float LaneTop       = BridgeAnchorY + 4.f;
	const float LaneBottom    = FMath::Max(LaneTop + 6.f, Height - 3.f);

	struct FLinkDraw
	{
		float        FromX = 0.f;
		float        ToX   = 0.f;
		FLinearColor Color;
		int32        Lane  = 0;
	};

	TArray<FLinkDraw> Links;

	for (const FMarkerInfo& Info : Infos)
	{
		const UMontageSectionsTrack_Marker* M = Info.Marker;
		if (M->NextSectionName == NAME_None)
			continue;

		const float* ToXPtr = NameToX.Find(M->NextSectionName);
		if (!ToXPtr)
			continue;

		const bool bIsSelf = (M->NextSectionName == M->SectionName);
		if (bIsSelf)
		{
			// ── Self-loop: smooth semicircle below the tab ─────────────────
			const float       ArcCY = TabH + LoopR + 2.f; // centre Y below the tab bottom
			TArray<FVector2D> Arc   = MakeArcPolyline(Info.X, ArcCY, LoopR, 0.f, 180.f);
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
				AllottedGeometry.ToPaintGeometry(), Arc,
				ESlateDrawEffect::None, LoopColor, true, 1.5f);

			const FVector2D         ArcEnd    = Arc.Last();
			const TArray<FVector2D> ArrowHead = {
				FVector2D(ArcEnd.X - AHSize, ArcEnd.Y - AHSize),
				ArcEnd,
				FVector2D(ArcEnd.X + AHSize, ArcEnd.Y - AHSize),
			};
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
				AllottedGeometry.ToPaintGeometry(), ArrowHead,
				ESlateDrawEffect::None, LoopColor, true, 1.5f);
			continue;
		}

		// Tint the bridge with its source marker's colour so you can trace where it left from.
		FLinkDraw Link;
		Link.FromX = Info.X;
		Link.ToX   = *ToXPtr;
		Link.Color = Info.Color.CopyWithNewOpacity(0.55f);
		Links.Add(Link);
	}

	// Greedy lane assignment: shorter spans first so they take the shallow lanes and
	// wider spans nest beneath them. A link only shares a lane when its X-interval clears
	// every link already placed there.
	Links.Sort([](const FLinkDraw& A, const FLinkDraw& B)
	{
		return FMath::Abs(A.ToX - A.FromX) < FMath::Abs(B.ToX - B.FromX);
	});

	TArray<TArray<TPair<float, float>>> LaneIntervals;
	for (FLinkDraw& Link : Links)
	{
		const float MinX = FMath::Min(Link.FromX, Link.ToX);
		const float MaxX = FMath::Max(Link.FromX, Link.ToX);

		int32 Lane = 0;
		while (true)
		{
			if (!LaneIntervals.IsValidIndex(Lane))
			{
				LaneIntervals.AddDefaulted();
			}

			bool bOverlaps = false;
			for (const TPair<float, float>& Iv : LaneIntervals[Lane])
			{
				if (MinX < Iv.Value && MaxX > Iv.Key)
				{
					bOverlaps = true;
					break;
				}
			}

			if (!bOverlaps)
			{
				LaneIntervals[Lane].Emplace(MinX, MaxX);
				Link.Lane = Lane;
				break;
			}
			++Lane;
		}
	}

	const int32 NumLanes = FMath::Max(1, LaneIntervals.Num());
	const float LaneStep = (LaneBottom - LaneTop) / static_cast<float>(NumLanes);

	for (const FLinkDraw& Link : Links)
	{
		// Lane 0 sits nearest the tabs; each deeper lane dips a step further down.
		const float LaneY = FMath::Min(LaneTop + (Link.Lane + 1) * LaneStep, LaneBottom);

		// Rounded bridge: straight down out of the source, across the lane, up to the target.
		const FVector2D P0(Link.FromX, BridgeAnchorY);
		const FVector2D P1(Link.FromX, LaneY);
		const FVector2D P2(Link.ToX, LaneY);
		const FVector2D P3(Link.ToX, BridgeAnchorY);

		TArray<FVector2D> Curve = MakeBezierPolyline(P0, P1, P2, P3, 24);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(), Curve,
			ESlateDrawEffect::None, Link.Color, true, 1.5f);

		// Arrowhead at the target, pointing up into its marker stem.
		const TArray<FVector2D> ArrowHead = {
			FVector2D(Link.ToX - AHSize, BridgeAnchorY + AHSize),
			FVector2D(Link.ToX, BridgeAnchorY),
			FVector2D(Link.ToX + AHSize, BridgeAnchorY + AHSize),
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(), ArrowHead,
			ESlateDrawEffect::None, Link.Color, true, 1.5f);
	}

	// ─────────────────────────────────────────────────────────────────────────
	// Pass 3: marker stems  (LayerId + 2)
	// ─────────────────────────────────────────────────────────────────────────
	for (const FMarkerInfo& Info : Infos)
	{
		const TArray<FVector2D> Stem = {FVector2D(Info.X, 0.f), FVector2D(Info.X, Height)};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			Stem, ESlateDrawEffect::None, Info.Color, true, 1.5f);
	}

	// ─────────────────────────────────────────────────────────────────────────
	// Pass 4: flag tabs and labels  (LayerId + 3 / +4)
	// Drawn last so they are never obscured by curves or stems.
	// ─────────────────────────────────────────────────────────────────────────
	for (const FMarkerInfo& Info : Infos)
	{
		const float TabOriginX = Info.bFlipTab ? (Info.X - Info.TabW) : Info.X;

		// Filled tab rectangle
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2D(TabOriginX, 0.f), FVector2D(Info.TabW, TabH)),
			White, ESlateDrawEffect::None, Info.Color.CopyWithNewOpacity(0.85f));

		// Section name – always placed just inside the tab, leaving 3px margin
		const float TextOriginX = TabOriginX + TabPadX;
		const float TextW       = Info.TabW - TabPadX * 2.f;
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 4,
			AllottedGeometry.ToPaintGeometry(FVector2D(TextOriginX, 1.f), FVector2D(TextW, TabH - 2.f)),
			FText::FromName(Info.Marker->SectionName), LabelFont,
			ESlateDrawEffect::None, TextDark);

		// Link hint label just below the tab (only when a link is active)
		if (Info.Marker->NextSectionName != NAME_None)
		{
			const bool  bLoop    = (Info.Marker->NextSectionName == Info.Marker->SectionName);
			const FText HintText = bLoop
									   ? LOCTEXT("LoopHint", "↩ loop")
									   : FText::Format(LOCTEXT("LinkHint", "→ {0}"), FText::FromName(Info.Marker->NextSectionName));

			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 4,
				AllottedGeometry.ToPaintGeometry(FVector2D(TextOriginX, TabH + 1.f), FVector2D(TextW + 10.f, 11.f)),
				HintText, SmallFont,
				ESlateDrawEffect::None, Info.Color.CopyWithNewOpacity(0.70f));
		}
	}

	return LayerId + 4;
}

TSharedRef<SWidget> UMontageTrack_Sections::MakeTrackTimelineWidget(
	TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const
{
	return SNew(SMontageSectionsTrackTimeline, TrackModelPtr);
}

UDopeSheetTrackSegment* UMontageTrack_Sections::MakeSegment()
{
	// Transactional like every other segment type: these are edited from the node's details panel,
	// and an edit there now re-bakes immediately -- so it has to be undoable.
	UMontageSectionsTrack_Marker* Marker = NewObject<UMontageSectionsTrack_Marker>(this, NAME_None, RF_Transactional);

	// Names must be unique: the bake keys sections by name, and "Default" is pinned to zero.
	int32 Suffix = Segments.Num();
	FName Candidate;
	do
	{
		Candidate = FName(*FString::Printf(TEXT("Section_%d"), Suffix++));
	}
	while (Segments.ContainsByPredicate([Candidate](const UDopeSheetTrackSegment* Segment)
	{
		const UMontageSectionsTrack_Marker* Existing = Cast<UMontageSectionsTrack_Marker>(Segment);
		return Existing && Existing->SectionName == Candidate;
	}));

	Marker->SectionName = Candidate;
	return Marker;
}

UMontageTrack_Sections::UMontageTrack_Sections(const FObjectInitializer& ObjectInitializer)
{
	bAllowRename     = false;
	bAllowDelete     = false;
	bAllowAdd        = false;
	bShouldDrawCells = false;
}

const FText UMontageTrack_Sections::GetTrackName() const
{
	return FText::FromString("Montage Sections");
}

const FLinearColor UMontageTrack_Sections::GetTrackColor() const
{
	return FColor(49, 73, 44, 255);
}

const FLinearColor UMontageTrack_Sections::GetSectionColor() const
{
	return FColor(96, 104, 147, 255);
}

FSlateIcon UMontageTrack_Sections::GetTrackIcon() const
{
	return FSlateIcon(FMontageGraphEditorStyle::Get().GetStyleSetName(), "MontageGraph.Node.Icon.Selector");
}

void MontageGraphSections::BuildSections(const TConstArrayView<FMarker> Markers, TArray<FCompositeSection>& Out)
{
	static const FName DefaultName(TEXT("Default"));

	TArray<FMarker> Sorted(Markers.GetData(), Markers.Num());
	Algo::StableSortBy(Sorted, &FMarker::Time);
	if (!Sorted.ContainsByPredicate([](const FMarker& Marker) { return Marker.Name == DefaultName; }))
	{
		Sorted.Insert(FMarker{ DefaultName, 0.f, NAME_None }, 0);
	}

	Out.Reset(Sorted.Num());
	for (int32 Index = 0; Index < Sorted.Num(); ++Index)
	{
		FCompositeSection& Section = Out.AddDefaulted_GetRef();
		Section.SectionName = Sorted[Index].Name;
		Section.SetTime(Sorted[Index].Time);
		Section.NextSectionName = !Sorted[Index].Next.IsNone() ? Sorted[Index].Next
			: Sorted.IsValidIndex(Index + 1) ? Sorted[Index + 1].Name
			: NAME_None;
	}
}

void UMontageTrack_Sections::ApplyToMontage(UAnimMontage* Montage) const
{
	if (!Montage)
		return;

	TArray<MontageGraphSections::FMarker> Markers;
	for (const UDopeSheetTrackSegment* Raw : Segments)
	{
		if (const UMontageSectionsTrack_Marker* Marker = Cast<UMontageSectionsTrack_Marker>(Raw))
		{
			Markers.Add({ Marker->SectionName, static_cast<float>(Marker->StartTime), Marker->NextSectionName });
		}
	}
	MontageGraphSections::BuildSections(Markers, Montage->CompositeSections);

	FProperty*            Prop = nullptr;
	FPropertyChangedEvent PropertyEvent(Prop);
	Montage->PostEditChangeProperty(PropertyEvent);
}

void UMontageTrack_Sections::BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData, UMontageGraph* OwnerGraph, const FString& DisplayName)
{
	Super::BakeToNode(RuntimeNode, BakedData, OwnerGraph, DisplayName);

	if (BakedData.Montage)
	{
		ApplyToMontage(BakedData.Montage);
	}
}

#undef LOCTEXT_NAMESPACE