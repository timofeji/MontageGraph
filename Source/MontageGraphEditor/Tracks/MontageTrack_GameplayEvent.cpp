// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_GameplayEvent.h"

#include "MontageGraphEditorStyle.h"
#include "ScopedTransaction.h"
#include "DopeSheet/DopeSheetController.h"
#include "DopeSheet/Tracks/DopeSheetTrackViewModel.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "MontageGraph/Notifies/MG_AnimNotify_GameplayEvent.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Animation/AnimMontage.h"

#if WITH_EDITOR

#define LOCTEXT_NAMESPACE "MontageTrack_GameplayEvent"

// ============================================================
// FMGKeyframeDragDropOp
// ============================================================

TSharedRef<FMGKeyframeDragDropOp> FMGKeyframeDragDropOp::New(
	TWeakObjectPtr<UMontageTrackSection_GameplayEvent> InSection,
	TSharedPtr<FDopeSheetController>                  InController,
	const FVector2D&                                  InStartPos)
{
	TSharedRef<FMGKeyframeDragDropOp> Op = MakeShareable(new FMGKeyframeDragDropOp);
	Op->SectionPtr    = InSection;
	Op->ControllerPtr = InController;
	Op->StartScreenPos = InStartPos;
	if (UMontageTrackSection_GameplayEvent* S = InSection.Get())
	{
		// Held for the whole drag and closed on drop.  Modify() used to run with no transaction open,
		// which recorded nothing, so moving an event could not be undone.
		Op->Transaction = MakeUnique<FScopedTransaction>(LOCTEXT("MoveEventTx", "Move Gameplay Event"));
		S->Modify();
		Op->InitialTime = S->StartTime;
	}
	Op->Construct();
	return Op;
}

void FMGKeyframeDragDropOp::Construct()
{
	FDragDropOperation::Construct();
}

TSharedPtr<SWidget> FMGKeyframeDragDropOp::GetDefaultDecorator() const
{
	UMontageTrackSection_GameplayEvent* S = SectionPtr.Get();
	const FString Label = S && S->EventTag.IsValid()
		? FString::Printf(TEXT("Event: %s"), *S->EventTag.GetTagName().ToString())
		: TEXT("Gameplay Event");

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[SNew(STextBlock).Text(FText::FromString(Label))];
}

void FMGKeyframeDragDropOp::OnDragged(const FDragDropEvent& DragDropEvent)
{
	UMontageTrackSection_GameplayEvent* S = SectionPtr.Get();
	if (!S || !ControllerPtr) { return; }

	const FVector2D MousePos = DragDropEvent.GetScreenSpacePosition();
	const double    Delta    = ControllerPtr->AbsoluteXCoordToTime(MousePos.X)
	                         - ControllerPtr->AbsoluteXCoordToTime(StartScreenPos.X);

	S->StartTime = FMath::Max(0.0, InitialTime + Delta);
	S->EndTime   = S->StartTime;

	CursorDecoratorWindow->MoveWindowTo(MousePos + FVector2D(12.f, -12.f));
}

void FMGKeyframeDragDropOp::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (UMontageTrackSection_GameplayEvent* S = SectionPtr.Get())
	{
		if (UMontageTrack_GameplayEvent* Track = S->GetTypedOuter<UMontageTrack_GameplayEvent>())
		{
			Track->NotifyTrackPropertiesChanged();
		}
	}
	Transaction.Reset();
	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}

// ============================================================
// SMGGameplayEventTrack
// ============================================================

void SMGGameplayEventTrack::Construct(const FArguments& InArgs,
                                      const TSharedPtr<FDopeSheetTrackViewModel>& TrackModelPtr)
{
	// Base Construct hooks up OnTrackPropertiesChanged → RegenerateSegments.
	SDopeSheetTrackTimeline::Construct(SDopeSheetTrackTimeline::FArguments(), TrackModelPtr);
}

void SMGGameplayEventTrack::RegenerateSegments()
{
	// No child widgets: a zero-length section widget is invisible, and its resize handles would sit
	// on the diamond and steal the click that drags it.  The view models still back selection and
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

void SMGGameplayEventTrack::SelectKeyframe(int32 SegmentIndex)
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
// Hit-test — returns keyframe index under LocalPos, or -1
// ----------------------------------------------------------------

int32 SMGGameplayEventTrack::HitTestKeyframe(const FGeometry& Geometry, const FVector2D& LocalPos) const
{
	constexpr float HitRadius = 10.f;

	UMontageTrack_GameplayEvent* Track = Cast<UMontageTrack_GameplayEvent>(
		TrackModel ? TrackModel->ObjPtr : nullptr);
	if (!Track || !TrackModel->Controller) { return -1; }

	for (int32 i = 0; i < Track->Segments.Num(); i++)
	{
		const UMontageTrackSection_GameplayEvent* S = Cast<UMontageTrackSection_GameplayEvent>(Track->Segments[i]);
		if (!S) { continue; }

		const float X = static_cast<float>(TrackModel->Controller->TimeToXOffset(
			S->StartTime + GetDisplayTimeOffset(), Geometry));
		if (FMath::Abs(LocalPos.X - X) <= HitRadius)
		{
			return i;
		}
	}
	return -1;
}

// ----------------------------------------------------------------
// Mouse handling
// ----------------------------------------------------------------

FReply SMGGameplayEventTrack::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (!TrackModel || !TrackModel->Controller) { return FReply::Unhandled(); }

	// A press inside a committed marquee belongs to the group move the track area runs, so let it
	// bubble instead of collapsing the selection down to the one segment under the cursor.
	if (TrackModel->Controller->IsPointInsideCommittedSelection(MouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Unhandled();
	}

	const FVector2D LocalPos = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	const int32     HitIdx   = HitTestKeyframe(MyGeometry, LocalPos);

	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HitIdx >= 0)
	{
		SelectKeyframe(HitIdx);
		DragKeyframeIndex = HitIdx;
		return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
	}

	// RMB is left unhandled so it bubbles up to the track area, where the controller engages
	// right-drag panning (and calls OpenContextMenuAt on release when no pan occurred).
	return FReply::Unhandled();
}

FReply SMGGameplayEventTrack::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return FReply::Unhandled().ReleaseMouseCapture();
}

void SMGGameplayEventTrack::OpenContextMenuAt(const FVector2D& ScreenPos)
{
	if (!TrackModel || !TrackModel->Controller) { return; }

	ContextKeyframeIndex = HitTestKeyframe(GetCachedGeometry(), GetCachedGeometry().AbsoluteToLocal(FVector2f(ScreenPos)));
	LastRightClickTime   = FMath::Max(0.0,
		TrackModel->Controller->AbsoluteXCoordToTime(ScreenPos.X) - GetDisplayTimeOffset());

	if (ContextKeyframeIndex >= 0)
	{
		SelectKeyframe(ContextKeyframeIndex);
	}

	ShowContextMenu(ScreenPos, ContextKeyframeIndex >= 0);
}

FReply SMGGameplayEventTrack::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && DragKeyframeIndex >= 0)
	{
		UMontageTrack_GameplayEvent* Track = Cast<UMontageTrack_GameplayEvent>(
			TrackModel ? TrackModel->ObjPtr : nullptr);
		if (Track && Track->Segments.IsValidIndex(DragKeyframeIndex))
		{
			if (UMontageTrackSection_GameplayEvent* S = Cast<UMontageTrackSection_GameplayEvent>(
				Track->Segments[DragKeyframeIndex]))
			{
				return FReply::Handled()
					.BeginDragDrop(FMGKeyframeDragDropOp::New(
						S, TrackModel->Controller,
						MouseEvent.GetScreenSpacePosition()))
					.ReleaseMouseCapture();
			}
		}
	}
	return FReply::Unhandled();
}

// ----------------------------------------------------------------
// Context menus
// ----------------------------------------------------------------

void SMGGameplayEventTrack::MakeTrackContextMenu(FMenuBuilder& MenuBuilder)
{
	UMontageTrack_GameplayEvent* MenuTrack = Cast<UMontageTrack_GameplayEvent>(
		TrackModel ? TrackModel->ObjPtr : nullptr);
	if (!MenuTrack) { return; }

	// The menu is a floating window that can outlive this row, so its actions capture what they edit
	// weakly and by value rather than through `this`.
	const TWeakObjectPtr<UMontageTrack_GameplayEvent> WeakTrack = MenuTrack;
	const double                                      AtTime    = LastRightClickTime;

	MenuBuilder.BeginSection("AddEvent", LOCTEXT("AddEventHeader", "Add Event"));
	{
		TSharedRef<SEditableTextBox> TagBox =
			SNew(SEditableTextBox)
			.HintText(LOCTEXT("TagHint", "gameplay.tag.name"))
			.OnTextCommitted_Lambda([WeakTrack, AtTime](const FText& Text, ETextCommit::Type CommitType)
			{
				if (CommitType != ETextCommit::OnEnter || Text.IsEmpty()) { return; }

				const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(
					FName(*Text.ToString()), /*bErrorIfNotFound=*/false);
				if (!Tag.IsValid()) { return; }

				UMontageTrack_GameplayEvent* Track = WeakTrack.Get();
				if (!Track) { return; }

				const FScopedTransaction Transaction(LOCTEXT("AddEventTx", "Add Gameplay Event"));
				Track->Modify();

				UMontageTrackSection_GameplayEvent* NewSection = Cast<UMontageTrackSection_GameplayEvent>(Track->MakeSegment());
				NewSection->EventTag  = Tag;
				NewSection->StartTime = AtTime;
				NewSection->EndTime   = AtTime;
				Track->Segments.Add(NewSection);
				Track->NotifyTrackPropertiesChanged();
				FSlateApplication::Get().DismissAllMenus();
			});

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(4.f, 2.f).FillWidth(1.f)[TagBox],
			FText::GetEmpty(), false);
	}
	MenuBuilder.EndSection();
}

void SMGGameplayEventTrack::MakeSegmentContextMenu(FMenuBuilder& MenuBuilder)
{
	UMontageTrack_GameplayEvent* Track = Cast<UMontageTrack_GameplayEvent>(
		TrackModel ? TrackModel->ObjPtr : nullptr);
	if (!Track || !Track->Segments.IsValidIndex(ContextKeyframeIndex)) { return; }

	UMontageTrackSection_GameplayEvent* S = Cast<UMontageTrackSection_GameplayEvent>(
		Track->Segments[ContextKeyframeIndex]);
	if (!S) { return; }

	const TWeakObjectPtr<UMontageTrack_GameplayEvent>        WeakTrack   = Track;
	const TWeakObjectPtr<UMontageTrackSection_GameplayEvent> WeakSection = S;

	MenuBuilder.BeginSection("EventOps", FText::FromName(S->EventTag.GetTagName()));
	{
		// Inline tag rename
		TSharedRef<SEditableTextBox> TagBox =
			SNew(SEditableTextBox)
			.Text(FText::FromName(S->EventTag.GetTagName()))
			.OnTextCommitted_Lambda([WeakTrack, WeakSection](const FText& Text, ETextCommit::Type CommitType)
			{
				if (CommitType != ETextCommit::OnEnter || Text.IsEmpty()) { return; }
				const FGameplayTag NewTag = FGameplayTag::RequestGameplayTag(
					FName(*Text.ToString()), false);
				if (!NewTag.IsValid()) { return; }

				UMontageTrack_GameplayEvent*        EventTrack = WeakTrack.Get();
				UMontageTrackSection_GameplayEvent* Section    = WeakSection.Get();
				if (!EventTrack || !Section) { return; }

				const FScopedTransaction Tx(LOCTEXT("RenameEventTagTx", "Change Event Tag"));
				Section->Modify();
				Section->EventTag = NewTag;
				EventTrack->NotifyTrackPropertiesChanged();
				FSlateApplication::Get().DismissAllMenus();
			});

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(4.f, 2.f).FillWidth(1.f)[TagBox],
			LOCTEXT("TagLabel", "Tag"));

		// Delete
		MenuBuilder.AddMenuEntry(
			LOCTEXT("DeleteEvent", "Delete Event"),
			FText::GetEmpty(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateLambda([WeakTrack, WeakSection]()
			{
				UMontageTrack_GameplayEvent*        EventTrack = WeakTrack.Get();
				UMontageTrackSection_GameplayEvent* Section    = WeakSection.Get();
				if (!EventTrack || !Section || !EventTrack->Segments.Contains(Section)) { return; }

				const FScopedTransaction Tx(LOCTEXT("DeleteEventTx", "Delete Gameplay Event"));
				EventTrack->Modify();
				EventTrack->Segments.Remove(Section);
				EventTrack->NotifyTrackPropertiesChanged();
			})));
	}
	MenuBuilder.EndSection();
}

// ----------------------------------------------------------------
// Painting — diamond icon at each keyframe time
// ----------------------------------------------------------------

int32 SMGGameplayEventTrack::OnPaint(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 LayerId = SDopeSheetTrackTimeline::OnPaint(Args, AllottedGeometry, MyCullingRect,
	                                                  OutDrawElements, InLayerId, InWidgetStyle, bParentEnabled);

	UMontageTrack_GameplayEvent* Track = Cast<UMontageTrack_GameplayEvent>(
		TrackModel ? TrackModel->ObjPtr : nullptr);
	if (!Track || !TrackModel->Controller) { return LayerId; }

	const float Height = AllottedGeometry.GetLocalSize().Y;
	const float CY     = Height * 0.5f;
	constexpr float S  = 8.f;   // diamond half-extent

	static const FLinearColor DiamondColor(1.0f, 0.85f, 0.0f, 1.0f);   // gold-yellow
	static const FLinearColor DiamondHighlight(1.f, 1.f, 0.6f, 1.f);

	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", 7);

	for (int32 i = 0; i < Track->Segments.Num(); i++)
	{
		const UMontageTrackSection_GameplayEvent* Kf = Cast<UMontageTrackSection_GameplayEvent>(Track->Segments[i]);
		if (!Kf) { continue; }

		const float X = static_cast<float>(TrackModel->Controller->TimeToXOffset(
			Kf->StartTime + GetDisplayTimeOffset(), AllottedGeometry));

		// Vertical tick line
		const TArray<FVector2D> TickLine = { FVector2D(X, 0.f), FVector2D(X, Height) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(),
			TickLine, ESlateDrawEffect::None,
			DiamondColor.CopyWithNewOpacity(0.4f), true, 1.f);

		// Diamond outline (5-point closed polygon)
		const TArray<FVector2D> Diamond = {
			FVector2D(X,     CY - S),  // top
			FVector2D(X + S, CY),      // right
			FVector2D(X,     CY + S),  // bottom
			FVector2D(X - S, CY),      // left
			FVector2D(X,     CY - S),  // close
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			Diamond, ESlateDrawEffect::None, DiamondColor, true, 2.f);

		// Inner fill (smaller diamond, slightly lighter)
		constexpr float InnerS = S - 3.f;
		const TArray<FVector2D> InnerDiamond = {
			FVector2D(X,          CY - InnerS),
			FVector2D(X + InnerS, CY),
			FVector2D(X,          CY + InnerS),
			FVector2D(X - InnerS, CY),
			FVector2D(X,          CY - InnerS),
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			InnerDiamond, ESlateDrawEffect::None,
			DiamondHighlight.CopyWithNewOpacity(0.6f), true, 1.f);

		// Tag name below the diamond
		if (Kf->EventTag.IsValid())
		{
			const FText Label = FText::FromName(Kf->EventTag.GetTagName());
			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3,
				AllottedGeometry.ToPaintGeometry(FVector2D(X + S + 2.f, CY - 6.f), FVector2D(100.f, 12.f)),
				Label, Font, ESlateDrawEffect::None,
				FLinearColor(1.f, 1.f, 1.f, 0.8f));
		}
	}

	return LayerId + 3;
}

// ============================================================
// UMontageTrack_GameplayEvent
// ============================================================

UMontageTrack_GameplayEvent::UMontageTrack_GameplayEvent()
{
	CollectionName   = FName("Gameplay");
	bAllowRename     = false;
	bShouldDrawCells = false;
}

UDopeSheetTrackSegment* UMontageTrack_GameplayEvent::MakeSegment()
{
	return NewObject<UMontageTrackSection_GameplayEvent>(this, NAME_None, RF_Transactional);
}

void UMontageTrack_GameplayEvent::UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData)
{
	if (!BakedData.Montage) { return; }

	// Drop the notifies the event tracks put on the montage last bake, so a partial re-bake does not
	// fire every event twice.  Done here rather than in BakeToNode: a node can carry several event
	// tracks, and each one's bake would otherwise wipe the ones baked before it.  Only MG-owned
	// notifies are removed; anything authored directly on the montage is left alone.
	BakedData.Montage->Notifies.RemoveAll([](const FAnimNotifyEvent& Event)
	{
		return Event.Notify && Event.Notify->IsA<UMG_AnimNotify_GameplayEvent>();
	});
}

void UMontageTrack_GameplayEvent::BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
                                              UMontageGraph* OwnerGraph, const FString& DisplayName)
{
	if (!BakedData.Montage) { return; }

	if (Segments.IsEmpty())
	{
		FProperty* EmptyProp = nullptr;
		FPropertyChangedEvent EmptyEvt(EmptyProp);
		BakedData.Montage->PostEditChangeProperty(EmptyEvt);
		return;
	}

	const FName TrackName(TEXT("Gameplay Events"));
	TArray<FAnimNotifyTrack>& NotifyTracks = BakedData.Montage->AnimNotifyTracks;
	int32 TrackIndex = NotifyTracks.IndexOfByPredicate([TrackName](const FAnimNotifyTrack& Track)
	{
		return Track.TrackName == TrackName;
	});
	if (TrackIndex == INDEX_NONE)
	{
		TrackIndex = NotifyTracks.Emplace(TrackName, GetTrackColor());
	}

	for (UDopeSheetTrackSegment* Raw : Segments)
	{
		const UMontageTrackSection_GameplayEvent* EvtSection =
			Cast<UMontageTrackSection_GameplayEvent>(Raw);
		if (!EvtSection || !EvtSection->EventTag.IsValid()) { continue; }

		UMG_AnimNotify_GameplayEvent* Notify = NewObject<UMG_AnimNotify_GameplayEvent>(BakedData.Montage);
		Notify->EventTag = EvtSection->EventTag;

		FAnimNotifyEvent NewNotify;
		NewNotify.NotifyName = EvtSection->EventTag.GetTagName();
		NewNotify.Notify     = Notify;
		NewNotify.TrackIndex = TrackIndex;
		NewNotify.Link(BakedData.Montage, static_cast<float>(EvtSection->StartTime));

		BakedData.Montage->Notifies.Add(NewNotify);
	}

	FProperty* Prop = nullptr;
	FPropertyChangedEvent Evt(Prop);
	BakedData.Montage->PostEditChangeProperty(Evt);
}

const FText UMontageTrack_GameplayEvent::GetTrackName() const
{
	return LOCTEXT("TrackName", "Gameplay Event");
}

const FLinearColor UMontageTrack_GameplayEvent::GetTrackColor() const
{
	return FLinearColor(1.0f, 0.85f, 0.0f, 1.f);
}

const FLinearColor UMontageTrack_GameplayEvent::GetSectionColor() const
{
	return FLinearColor(1.0f, 0.85f, 0.0f, 1.f);
}

FSlateIcon UMontageTrack_GameplayEvent::GetTrackIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.GameplayAbility");
}

TSharedRef<SWidget> UMontageTrack_GameplayEvent::MakeTrackTimelineWidget(
	TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const
{
	return SNew(SMGGameplayEventTrack, TrackModelPtr);
}

#undef LOCTEXT_NAMESPACE
#endif
