// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_SequencesWidgets.h"

#include "AlphaBlend.h"
#include "AssetSelection.h"
#include "AssetThumbnail.h"
#include "AssetToolsModule.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraphEditorStyle.h"
#include "ScopedTransaction.h"
#include "DopeSheet/DopeSheetController.h"
#include "DopeSheet/Tracks/SDopeSheetTrackTimeline.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "Slate/SAnimMontageSlotPicker.h"

namespace FDopeSheetStyle
{
	static const FVector2D BlendHandleSize = FVector2D(10.f, 10.f);
	static const FLinearColor AnimSequenceColor = FColor(80, 123, 72, 255);

	/** Fill strips per blend curve; one per pixel only until the curve gets wider than this. */
	static constexpr int32 MaxBlendCurveStrips = 128;
}

#if WITH_EDITOR

#define LOCTEXT_NAMESPACE "MontageTrack_Sequences"
TSharedPtr<SWidget> FDopeSheetSequenceSectionDragDrop::GetDefaultDecorator() const
{
	return SegmentBeingDragged.Pin();
}

void FDopeSheetSequenceSectionDragDrop::Construct()
{
	FDragDropOperation::Construct();

	CursorDecoratorWindow->SetOpacity(.25f);
}

void FDopeSheetSequenceSectionDragDrop::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (const TSharedPtr<SMGSequenceTrack> Track = OwningTrack.Pin())
	{
		Track->OnRearrangeDrop();
	}

	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}


void FDopeSheetSequenceSectionDragDrop::OnDragged(const class FDragDropEvent& DragDropEvent)
{
	const TSharedPtr<SMGSequenceTrack> Track   = OwningTrack.Pin();
	const TSharedPtr<SWidget>          Segment = SegmentBeingDragged.Pin();
	if (!Track || !Segment)
	{
		return;
	}

	FSlateRect BoundingRect = Track->GetCachedGeometry().GetLayoutBoundingRect();
	FSlateRect SectionRect  = Segment->GetCachedGeometry().GetLayoutBoundingRect();


	FVector2D MousePos = DragDropEvent.GetScreenSpacePosition();
	FVector2D SectionDerotatowPos;
	SectionDerotatowPos.X = FMath::Clamp((MousePos + Offset).X,
	                                     BoundingRect.Left,
	                                     BoundingRect.Right - SectionRect.GetSize().X);
	SectionDerotatowPos.Y = StartingScreenPos.Y;
	CursorDecoratorWindow->MoveWindowTo(SectionDerotatowPos);

	Track->PreviewRearrange(MousePos);
}

TSharedRef<FDopeSheetSequenceSectionDragDrop> FDopeSheetSequenceSectionDragDrop::New(
	TSharedRef<SMGSequenceTrack> ParentTrack,
	TSharedRef<SWidget>          SectionWidget, const FVector2D& CursorPosition, const FVector2D& ScreenPositionOfNode)
{
	TSharedRef<FDopeSheetSequenceSectionDragDrop> Operation = MakeShareable(new FDopeSheetSequenceSectionDragDrop);

	Operation->OwningTrack         = ParentTrack;
	Operation->SegmentBeingDragged = SectionWidget;
	Operation->Offset              = ScreenPositionOfNode - CursorPosition;
	Operation->StartingScreenPos   = ScreenPositionOfNode;

	Operation->Construct();


	return Operation;
}

// ============================================================
// FMGBlendHandleDragDrop
// ============================================================

TSharedPtr<SWidget> FMGBlendHandleDragDrop::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(STextBlock)
			.Text_Lambda([this]() -> FText
			{
				UMontageTrack_Sequences* Data = TrackPtr.Get();
				if (!Data) return FText::GetEmpty();
				const float T = HandleType == EMGBlendHandleType::BlendIn
					? Data->BlendInSettings.Blend.BlendTime
					: Data->BlendOutSettings.Blend.BlendTime;
				return FText::FromString(FString::Printf(TEXT("%s: %.2fs"),
					HandleType == EMGBlendHandleType::BlendIn ? TEXT("Blend In") : TEXT("Blend Out"), T));
			})
		];
}

void FMGBlendHandleDragDrop::Construct()
{
	FDragDropOperation::Construct();
}

void FMGBlendHandleDragDrop::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (UMontageTrack_Sequences* Track = TrackPtr.Get())
	{
		Track->NotifyTrackPropertiesChanged();
	}

	// Closes the drag's transaction: the whole drag is one undo step.
	Transaction.Reset();

	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}

void FMGBlendHandleDragDrop::OnDragged(const FDragDropEvent& DragDropEvent)
{
	UMontageTrack_Sequences* Track = TrackPtr.Get();
	if (!Track || !ControllerPtr)
		return;

	const FVector2D MousePos  = DragDropEvent.GetScreenSpacePosition();
	const float     MouseTime = static_cast<float>(ControllerPtr->AbsoluteXCoordToTime(MousePos.X));

	const float Duration = Track->GetDuration();
	const float HalfDur  = Duration * 0.5f;

	// The montage blends in at the start of its first sequence and out at the end of its last —
	// measure from those section boundaries, not the dope sheet timeline origin, so the drag
	// stays accurate even when the view is offset from time zero.
	const double FirstStart = Track->Segments.Num() > 0 ? Track->Segments[0]->StartTime : 0.0;
	const double LastEnd    = Track->Segments.Num() > 0 ? Track->Segments.Last()->EndTime : static_cast<double>(Duration);

	if (HandleType == EMGBlendHandleType::BlendIn)
	{
		// Blend-in time = distance from first section start to cursor.
		Track->BlendInSettings.Blend.BlendTime =
			FMath::Clamp(static_cast<float>(MouseTime - FirstStart), 0.f, HalfDur);
	}
	else
	{
		// Blend-out time = distance from cursor to last section end.
		Track->BlendOutSettings.Blend.BlendTime =
			FMath::Clamp(static_cast<float>(LastEnd - MouseTime), 0.f, HalfDur);
	}

	CursorDecoratorWindow->MoveWindowTo(MousePos + FVector2D(14.f, -14.f));
}

TSharedRef<FMGBlendHandleDragDrop> FMGBlendHandleDragDrop::New(
	TWeakObjectPtr<UMontageTrack_Sequences> InTrackPtr,
	TSharedPtr<FDopeSheetController>               InController,
	EMGBlendHandleType                             InHandleType)
{
	TSharedRef<FMGBlendHandleDragDrop> Op = MakeShareable(new FMGBlendHandleDragDrop);
	Op->TrackPtr = InTrackPtr;
	Op->ControllerPtr  = InController;
	Op->HandleType     = InHandleType;

	if (UMontageTrack_Sequences* Data = InTrackPtr.Get())
	{
		// Held for the whole drag and closed on drop.  Modify() used to run with no transaction open
		// at all, which recorded nothing: a blend-time drag could not be undone.
		Op->Transaction = MakeUnique<FScopedTransaction>(LOCTEXT("DragBlendTimeTx", "Change Blend Time"));
		Data->Modify();
	}

	Op->Construct();
	return Op;
}

// ============================================================
// SMGSequenceBlendHandle
// ============================================================

void SMGSequenceBlendHandle::Construct(const FArguments& InArgs)
{
	TrackPtr = InArgs._TrackPtr;
	ControllerPtr  = InArgs._Controller;
	HandleType     = InArgs._HandleType;
	
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(1.f)
		.Content()
		[
			SNew(SImage)
			.Image_Lambda([this] {
				return HandleType == EMGBlendHandleType::BlendIn
						   ? FMontageGraphEditorStyle::Get().GetBrush("MontageGraph.SequenceTrack.BlendHandle.In")
						   : FMontageGraphEditorStyle::Get().GetBrush("MontageGraph.SequenceTrack.BlendHandle.Out");
			})
			.DesiredSizeOverride(FDopeSheetStyle::BlendHandleSize)
			.ColorAndOpacity_Lambda([this]() {
				const float Alpha = bIsHovered ? 1.f : .72f;
				return FLinearColor(0.3f, 0.85f, 0.5f, Alpha);
			})
			.OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent&) {
				return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
			})
		]];
}

void SMGSequenceBlendHandle::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SetCursor(EMouseCursor::ResizeLeftRight);
	bIsHovered = true;
}

void SMGSequenceBlendHandle::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SetCursor(EMouseCursor::Default);
	bIsHovered = false;
}

FReply SMGSequenceBlendHandle::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && TrackPtr.IsValid() && ControllerPtr)
	{
		return FReply::Handled()
			.BeginDragDrop(FMGBlendHandleDragDrop::New(TrackPtr, ControllerPtr, HandleType))
			.ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

// ============================================================

/** Constructs this widget with InArgs */
void SMGSequenceTrackSection::Construct(const FArguments& InArgs)
{
	BodyBrush         = FMontageGraphEditorStyle::Get().GetBrush("MontageGraph.SequenceTrack.Section.Body");
	BodyBrush_Hovered = FMontageGraphEditorStyle::Get().GetBrush("MontageGraph.SequenceTrack.Section.Body.Hovered");

	SectionPtr = InArgs._SectionData;
	TrackModelPtr  = InArgs._TrackViewModel;

	UMontageTrack_Sequences* TrackPtr = TrackModelPtr ? Cast<UMontageTrack_Sequences>(TrackModelPtr->ObjPtr) : nullptr;

	// A segment whose AnimSequence was cleared in the details panel still gets a row to re-point.
	const UAnimSequence* SectionSequence = SectionPtr.IsValid() ? SectionPtr->AnimSequence : nullptr;
	const FText          SectionLabel    = SectionSequence
		? FText::FromString(SectionSequence->GetName())
		: LOCTEXT("NoSequence", "(no sequence)");

	SetCursor(EMouseCursor::GrabHand);

	// The montage blends in at the start of its first sequence and out at the end of its last —
	// only those sections get the draggable blend handles, on the edge where the fade begins.
	TSharedPtr<SWidget> BlendInHandle;
	if (InArgs._bIsFirstSection && TrackPtr)
	{
		BlendInHandle = SNew(SMGSequenceBlendHandle)
			.TrackPtr(TrackPtr)
			.Controller(TrackModelPtr->Controller)
			.HandleType(EMGBlendHandleType::BlendIn);
	}

	TSharedPtr<SWidget> BlendOutHandle;
	if (InArgs._bIsLastSection && TrackPtr)
	{
		BlendOutHandle = SNew(SMGSequenceBlendHandle)
			.TrackPtr(TrackPtr)
			.Controller(TrackModelPtr->Controller)
			.HandleType(EMGBlendHandleType::BlendOut);
	}

	TSharedRef<SOverlay> RootOverlay = SNew(SOverlay)
	+ SOverlay::Slot()
	.HAlign(HAlign_Fill)
	.VAlign(VAlign_Fill)
	[
		SNew(SBorder)
		.BorderBackgroundColor(FLinearColor::Transparent)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SImage)
				.ColorAndOpacity(FDopeSheetStyle::AnimSequenceColor)
				.Image_Lambda([this]() {
					return bIsHovered ? BodyBrush_Hovered : BodyBrush;
				})
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Fill)
				.FillWidth(1.f)
				[

					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					.AutoWidth()
					.Padding(5)
					[
						SNew(SImage).Image(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence").GetIcon())
					]
					+ SHorizontalBox::Slot()
					.Padding(FMargin(2.f, 0.f, 0, 0))
					.AutoWidth()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(SectionLabel)
						.Justification(ETextJustify::Center)
					]
				]
			]
		]
	];

	if (BlendInHandle.IsValid())
	{
		RootOverlay->AddSlot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(FMargin(1.f, 0.f, 0.f, 0.f))
			[
				BlendInHandle.ToSharedRef()
			];
	}

	if (BlendOutHandle.IsValid())
	{
		RootOverlay->AddSlot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 1.f, 0.f))
			[
				BlendOutHandle.ToSharedRef()
			];
	}

	ChildSlot[RootOverlay];
}


int32 SMGSequenceTrackSection::OnPaint(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements,
	                                         InLayerId, InWidgetStyle, bParentEnabled);

	return LayerId + 2;
}


void SMGSequenceTrackSection::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	bIsHovered = true;
};

void SMGSequenceTrackSection::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	bIsHovered = false;
};

void SMGSequenceTrackSection::Select()
{
};

FReply SMGSequenceTrackSection::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && SectionPtr.IsValid() && SectionPtr->AnimSequence)
	{
		FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(
			TEXT("AssetTools"));
		TWeakPtr<IAssetTypeActions> AssetTypeActions = AssetToolsModule.Get().GetAssetTypeActionsForClass(
			UAnimSequence::StaticClass());
		if (AssetTypeActions.IsValid())
		{
			const TArray<UObject*> AssetsToOpen{SectionPtr->AnimSequence};
			AssetTypeActions.Pin()->OpenAssetEditor(AssetsToOpen);
		}
	}
	return FReply::Handled();
};


FVector2D SMGSequenceTrackSection::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return GetCachedGeometry().Size;
}

void SMGSequenceTrack::Construct(const FArguments&                           InArgs,
                                 const TSharedPtr<FDopeSheetTrackViewModel>& TrackModelPtr)
{
	// The base registers this row with the view model (so the controller can route the right-click
	// menu here) and binds OnTrackPropertiesChanged to the virtual RegenerateSegments.
	SDopeSheetTrackTimeline::Construct(SDopeSheetTrackTimeline::FArguments(), TrackModelPtr);
}

void SMGSequenceTrack::RegenerateSegments()
{
	RegenerateSequenceSections();
}


FReply SMGSequenceTrack::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton)
		&& SelectedSegmentIndex >= 0 && SelectedSegmentIndex < TrackSegmentWidgets.Num())
	{
		// Grab the actual section widget under the cursor so the drag decorator and offset are real —
		// this was previously left as SNullWidget, which is why the rearrange drag did nothing.
		SelectedSectionWidget = TrackSegmentWidgets[SelectedSegmentIndex];

		FVector2D ScreenCursorPos = MouseEvent.GetScreenSpacePosition();
		FVector2D SectionOffset   = FVector2D(SelectedSectionWidget->GetCachedGeometry().GetAbsolutePosition());

		bPreviewSectionRearrange = true;

		return FReply::Handled().BeginDragDrop(
			FDopeSheetSequenceSectionDragDrop::New(SharedThis(this), SelectedSectionWidget, ScreenCursorPos,
			                                       SectionOffset)).ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

void SMGSequenceTrack::PreviewRearrange(FVector2D ScreenCursorPos)
{
	RearrangeIndices.Reset();
	for (int32 ChildIndex = 0; ChildIndex < TrackSegmentWidgets.Num(); ++ChildIndex)
	{
		RearrangeIndices.Add(ChildIndex);
	}

	if (!RearrangeIndices.IsValidIndex(SelectedSegmentIndex))
	{
		return;
	}

	//Find Section Being Dragged Over
	for (int32 ChildIndex = 0; ChildIndex < TrackSegmentWidgets.Num(); ++ChildIndex)
	{
		const TSharedRef<SWidget> SectionWidget = TrackSegmentWidgets[ChildIndex];

		const EVisibility ChildVisibility = SectionWidget->GetVisibility();
		if (ChildVisibility != EVisibility::Visible) { continue; }

		FSlateRect SectionRect = SectionWidget->GetCachedGeometry().GetRenderBoundingRect();

		if (SectionRect.Left < ScreenCursorPos.X
			&& SectionRect.Right > ScreenCursorPos.X
			&& SelectedSegmentIndex != ChildIndex)
		{
			RearrangeIndices.Swap(ChildIndex, SelectedSegmentIndex);
			break;
		}
	}
}

FReply SMGSequenceTrack::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();

	if (Operation.IsValid() && Operation->IsOfType<FAssetDragDropOp>())
	{
		if ((TrackModel != nullptr) && (TrackModel->ObjPtr != nullptr))
		{
			TSharedPtr<FAssetDragDropOp> AssetOp = StaticCastSharedPtr<FAssetDragDropOp>(Operation);
			FText                        TooltipText;
			if (AssetOp->HasAssets())
			{
				const TArray<FAssetData>& HoveredAssetData = AssetOp->GetAssets();
				FText                     AssetReferenceFilterFailureReason;
				if (PassesAssetReferenceFilter(HoveredAssetData))
				{
					FString TooltipTextString;
					TooltipText       = FText::FromString(TooltipTextString);
					bIsValidAssetDrop = true;
				}
				else
				{
					TooltipText       = AssetReferenceFilterFailureReason;
					bIsValidAssetDrop = false;
				}
			}
			const FSlateBrush* TooltipIcon = bIsValidAssetDrop
				                                 ? FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.OK"))
				                                 : FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.Error"));
			AssetOp->SetToolTip(TooltipText, TooltipIcon);
		}
		return FReply::Handled();
	}
	else
	{
		return SDopeSheetTrackTimeline::OnDragOver(MyGeometry, DragDropEvent);
	}
}

bool SMGSequenceTrack::PassesAssetReferenceFilter(const TArray<FAssetData>& Array)
{
	bool bIsValid = true;
	for (auto Asset : Array)
	{
		if (!Asset.IsInstanceOf(UAnimSequence::StaticClass()))
		{
			bIsValid = false;
			break;
		}
	}

	return bIsValid;
}


void SMGSequenceTrack::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	// The base clears the controller's hovered track, which paste targets.
	SDopeSheetTrackTimeline::OnMouseLeave(MouseEvent);
	bIsValidAssetDrop = false;
}

void SMGSequenceTrack::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	bIsValidAssetDrop = false;
}

FReply SMGSequenceTrack::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if ((TrackModel != nullptr) && (TrackModel->ObjPtr != nullptr))
	{
		TArray<FAssetData> DroppedAssetData = AssetUtil::ExtractAssetDataFromDrag(DragDropEvent);

		if (DroppedAssetData.Num() > 0)
		{
			if (PassesAssetReferenceFilter(DroppedAssetData))
			{
				TrackModel->ObjPtr->DroppedAssetsOnTrack(DroppedAssetData);
			}
			return FReply::Handled();
		}
	}

	return FReply::Unhandled();
}

int32 SMGSequenceTrack::OnPaint(const FPaintArgs&   Args, const FGeometry&                  AllottedGeometry,
                                const FSlateRect&   MyCullingRect, FSlateWindowElementList& OutDrawElements,
                                int32               InLayerId,
                                const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (!TrackModel || !TrackModel->Controller)
	{
		return InLayerId;
	}

	const FSlateBrush* PreviewBorderBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.SequenceTrack.Section.Preview");
	const FSlateBrush* SectionBorderBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.SequenceTrack.Section.Border");


	if (bPreviewSectionRearrange && TrackModel->Controller->ViewTimeLength > 0.f)
	{
		const float AllottedWidth     = static_cast<float>(AllottedGeometry.GetLocalSize().X);
		const float AllottedHeight    = static_cast<float>(AllottedGeometry.GetLocalSize().Y);
		const float TimeOffsetPx      = static_cast<float>(TrackModel->DisplayTimeOffset / TrackModel->Controller->ViewTimeLength) * AllottedWidth;
		float       AccumulatedOffset = TrackModel->Controller->EditableRect.Left + TimeOffsetPx;
		for (int32 i = 0; i < RearrangeIndices.Num(); ++i)
		{
			int32 Index   = RearrangeIndices[i];
			if (!TrackModel->SectionModels.IsValidIndex(Index))
			{
				continue;
			}
			auto  Section = TrackModel->SectionModels[Index];

			const float ViewedTimeCoefficient = Section->GetTimeLength() / TrackModel->Controller->ViewTimeLength;
			const float SectionWidth          = AllottedWidth * ViewedTimeCoefficient;

			FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				InLayerId + 1,
				AllottedGeometry.ToPaintGeometry(FVector2D(AccumulatedOffset, 0),
				                                 FVector2D(SectionWidth, AllottedHeight)),
				Index == SelectedSegmentIndex ? PreviewBorderBrush : SectionBorderBrush,
				ESlateDrawEffect::None,
				Index == SelectedSegmentIndex ? FColor(168, 255, 153, 255) : FColor(110, 110, 110, 255)
			);


			AccumulatedOffset += SectionWidth;
		}


		return InLayerId;
	}


	int32 LayerId = SDopeSheetTrackTimeline::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, InLayerId,
	                                                 InWidgetStyle, bParentEnabled);


	if (bIsValidAssetDrop)
	{
		FSlateDrawElement::MakeBox
		(
			OutDrawElements,
			LayerId + 1,
			AllottedGeometry.ToPaintGeometry(),
			SectionBorderBrush,
			ESlateDrawEffect::None,
			FColor(80, 123, 72, 255)
		);
	}
	
	


	UMontageTrack_Sequences* TrackPtr = Cast<UMontageTrack_Sequences>(TrackModel.Get()->ObjPtr);
	if (!TrackPtr) return LayerId;


	const float Width    = AllottedGeometry.GetLocalSize().X;
	const float Height   = AllottedGeometry.GetLocalSize().Y;
	const float Duration = TrackPtr->GetDuration();
	if (Duration <= 0.f || Width <= 0.f || TrackModel->Controller->ViewTimeLength <= 0.f) return LayerId;

	// The montage's blend boundaries live on the first and last sequence sections, laid out with
	// the same math as OnArrangeChildren (EditableRect + display offset, scaled to the view time
	// range) — anchoring the curves to the widget edges instead left them disjointed from the
	// sections whenever the view wasn't framed exactly to the montage.
	const float PixelsPerSec = Width / TrackModel->Controller->ViewTimeLength;
	const float TimeOffsetPx = static_cast<float>(TrackModel->DisplayTimeOffset / TrackModel->Controller->ViewTimeLength) * Width;
	const float MontageStartX = TrackModel->Controller->EditableRect.Left + TimeOffsetPx;
	const float MontageEndX   = MontageStartX + Duration * PixelsPerSec;

	const FSlateBrush* WhiteBrush   = FAppStyle::GetBrush("WhiteBrush");

	auto DrawBlendCurve = [&](float StartX, float BW, const FAlphaBlendArgs& Blend,
	                          bool bBlendIn, FLinearColor Color)
	{
		const EAlphaBlendOption BlendOpt = Blend.BlendOption;
		UCurveFloat*            Custom   = Blend.CustomCurve.Get();


		// Fill strips — one per pixel so the staircase is sub-pixel and invisible, capped so a deep
		// zoom does not emit thousands of boxes per paint.
		const int32 NumStrips = FMath::Clamp(FMath::CeilToInt(BW), 1, FDopeSheetStyle::MaxBlendCurveStrips);
		const float StripW    = BW / static_cast<float>(NumStrips);
		for (int32 i = 0; i < NumStrips; ++i)
		{
			const float t      = (static_cast<float>(i) + 0.5f) / static_cast<float>(NumStrips);
			const float Alpha  = FAlphaBlend::AlphaToBlendOption(bBlendIn ? 1.f - t : t, BlendOpt, Custom);
			const float X      = StartX + static_cast<float>(i) * StripW;
			const float CurveY = Height * (1.f - Alpha);
			if (Height - CurveY > 0.5f)
			{
				FSlateDrawElement::MakeBox(
					OutDrawElements, LayerId + 1,
					AllottedGeometry.ToPaintGeometry(FVector2D(X, CurveY), FVector2D(StripW + 0.5f, Height - CurveY)),
					WhiteBrush, ESlateDrawEffect::None,
					Color.CopyWithNewOpacity(FMath::Pow(Alpha,1.25f)));
			}
		}

		////////////////////////////////////////////////////////////////////////
		// Bright line tracing the top of the blend curve
		////////////////////////////////////////////////////////////////////////
		const int32       NumPts = FMath::Max(2, NumStrips + 1);
		TArray<FVector2D> CurvePoints;
		CurvePoints.Reserve(NumPts);
		for (int32 i = 0; i < NumPts; ++i)
		{
			const float t     = static_cast<float>(i) / static_cast<float>(NumPts - 1);
			const float Alpha = FAlphaBlend::AlphaToBlendOption(bBlendIn ? 1.f - t : t, BlendOpt, Custom);
			CurvePoints.Add(FVector2D(StartX + t * BW, Height * (1.f - Alpha)));
		}
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			CurvePoints,
			ESlateDrawEffect::None,
			FLinearColor(0.3f, 0.85f, 0.5f, .95f),
			true, 3.f);
	};

	{
		const float BlendInTime = TrackPtr->BlendInSettings.Blend.BlendTime;
		const float MontageWidthPx = MontageEndX - MontageStartX;
		const float BW          = FMath::Min(BlendInTime * PixelsPerSec, MontageWidthPx * 0.5f);
		DrawBlendCurve(MontageStartX, BW, TrackPtr->BlendInSettings.Blend,
			/*bInvert=*/false, FDopeSheetStyle::AnimSequenceColor);
	}
	{
		const float BlendOutTime = TrackPtr->BlendOutSettings.Blend.BlendTime;
		const float MontageWidthPx = MontageEndX - MontageStartX;
		const float BW           = FMath::Min(BlendOutTime * PixelsPerSec, MontageWidthPx * 0.5f);
		DrawBlendCurve(MontageEndX - BW, BW, TrackPtr->BlendOutSettings.Blend,
			/*bInvert=*/true, FDopeSheetStyle::AnimSequenceColor);
	}

	return LayerId;
}

void SMGSequenceTrack::OnRearrangeDrop()
{
	bool bReordered = false;

	if (UMontageTrack_Sequences* SequencesTrack = Cast<UMontageTrack_Sequences>(TrackModel->ObjPtr))
	{
		// RearrangeIndices[i] is the source segment index that should end up at slot i (PreviewRearrange
		// builds it as identity then swaps the dragged slot with the one under the cursor). Only apply
		// when it's a full, valid permutation and actually differs from the current order.
		const int32 NumSegments = SequencesTrack->Segments.Num();
		if (RearrangeIndices.Num() == NumSegments && NumSegments > 1)
		{
			bool bChanged = false;
			for (int32 i = 0; i < NumSegments; ++i)
			{
				if (RearrangeIndices[i] != i) { bChanged = true; break; }
			}

			if (bChanged)
			{
				const FScopedTransaction Transaction(
					LOCTEXT("RearrangeSequenceSectionsTx", "Rearrange Sequence Sections"));
				SequencesTrack->Modify();

				TArray<UDopeSheetTrackSegment*> Reordered;
				Reordered.Reserve(NumSegments);
				for (int32 i = 0; i < NumSegments; ++i)
				{
					const int32 SrcIndex = RearrangeIndices[i];
					if (SequencesTrack->Segments.IsValidIndex(SrcIndex))
					{
						Reordered.Add(SequencesTrack->Segments[SrcIndex]);
					}
				}

				// Re-stamp StartTimes in the new order so RegenerateSequenceSections' StartTime sort
				// preserves it. Exact values are recomputed from play length there; we only need the
				// ordering to hold, so a monotonic sequence by preserved duration is enough.
				double AccumulatedTime = 0.0;
				for (UDopeSheetTrackSegment* Segment : Reordered)
				{
					if (!Segment) { continue; }
					const double Duration = Segment->EndTime - Segment->StartTime;
					Segment->StartTime = AccumulatedTime;
					Segment->EndTime   = AccumulatedTime + Duration;
					AccumulatedTime += FMath::Max(Duration, KINDA_SMALL_NUMBER);
				}

				SequencesTrack->Segments = MoveTemp(Reordered);
				bReordered = true;
			}
		}
	}

	RearrangeIndices.Reset();
	bPreviewSectionRearrange = false;

	// A real reorder changes the montage; a drop back where it started only has to clear the preview.
	if (bReordered)
	{
		TrackModel->ObjPtr->NotifyTrackPropertiesChanged();
	}
	else
	{
		TrackModel->ObjPtr->OnTrackPropertiesChanged.Broadcast();
	}
}



void SMGSequenceTrack::OnArrangeChildren(const FGeometry&   AllottedGeometry,
                                                FArrangedChildren& ArrangedChildren) const
{
	if (!TrackModel || !TrackModel->Controller || TrackModel->Controller->ViewTimeLength <= 0.f)
	{
		return;
	}

	const float AllottedWidth  = static_cast<float>(AllottedGeometry.GetLocalSize().X);
	const float TimeOffsetPx   = static_cast<float>(TrackModel->DisplayTimeOffset / TrackModel->Controller->ViewTimeLength) * AllottedWidth;

	float AccumulatedOffset = TrackModel->Controller->EditableRect.Left + TimeOffsetPx;
	for (int32 ChildIndex = 0; ChildIndex < TrackSegmentWidgets.Num(); ++ChildIndex)
	{
		const TSharedRef<SWidget> ChildWidget = TrackSegmentWidgets[ChildIndex];

		const EVisibility ChildVisibility = ChildWidget->GetVisibility();
		if (!ArrangedChildren.Accepts(ChildVisibility) || !TrackModel->SectionModels.IsValidIndex(ChildIndex))
		{
			continue;
		}

		const float AllottedHeight = static_cast<float>(AllottedGeometry.GetLocalSize().Y);
			
		auto Section = TrackModel->SectionModels[ChildIndex];
		
		const float ViewedTimeCoefficient = Section->GetTimeLength() / TrackModel->Controller->ViewTimeLength;
		const float SectionWidth = AllottedWidth * ViewedTimeCoefficient;
		

		ArrangedChildren.AddWidget( AllottedGeometry.MakeChild(
			                           ChildWidget,
			                           FVector2D(AccumulatedOffset, 0),
			                           FVector2D(SectionWidth, AllottedHeight)));
		
		
		AccumulatedOffset += SectionWidth;
	}
}

void SMGSequenceTrack::RegenerateSequenceSections()
{
	TrackSegmentWidgets.Reset();

	if ((TrackModel != nullptr) && (TrackModel->ObjPtr))
	{
		if (UMontageTrack_Sequences* SequencesTrack = Cast<UMontageTrack_Sequences>(TrackModel->ObjPtr))
		{
			SequencesTrack->Segments.Sort([](const UDopeSheetTrackSegment& A, const UDopeSheetTrackSegment& B) {
				return A.StartTime < B.StartTime;
			});
			
			const int NumOfSections = SequencesTrack->Segments.Num();
			TrackModel->SectionModels.Reset(NumOfSections);

			double AccumulatedTime = 0.f;
			for (int i = 0; i < NumOfSections; i++)
			{
				if (UMontageTrackAnimSegment* AnimSegment =
					Cast<UMontageTrackAnimSegment>(SequencesTrack->Segments[i]))
				{
					
					// Null is reachable: the node's details panel lets a segment's AnimSequence be
					// cleared, and that lands straight here.  Zero length rather than skipping the
					// segment, so the row still lists it and it can be pointed at a sequence again.
					const UAnimSequence* AnimSequence = AnimSegment->AnimSequence;

					const double StartTime = AccumulatedTime;
					AccumulatedTime += AnimSequence ? AnimSequence->GetPlayLength() : 0.0;

					AnimSegment->StartTime = StartTime;
					AnimSegment->EndTime   = AccumulatedTime;
					
					
					TrackModel->SectionModels.Add(MakeShared<FDopeSheetSectionViewModel>(AnimSegment, TrackModel.Get()));

					TrackSegmentWidgets.Add(
					SNew(SMGSequenceTrackSection)
					.SectionData(AnimSegment)
					.TrackViewModel(TrackModel)
					.bIsFirstSection(i == 0)
					.bIsLastSection(i == NumOfSections - 1));
				}
			}


			SequencesTrack->MontageDuration = AccumulatedTime;
		}

		Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
	}
}

void SMGSequenceTrack::MakeSegmentContextMenu(FMenuBuilder& ContextMenuBuilder)
{
	static constexpr float  ThumbnailIconSize       = 64.0f;
	static constexpr uint32 ThumbnailIconResolution = 64;
	
	if (!(TrackModel) || !(TrackModel->ObjPtr))
	{
		return;
	}

	if (UMontageTrack_Sequences* SequencesTrack = Cast<UMontageTrack_Sequences>(TrackModel->ObjPtr))
	{
		if (!SequencesTrack->Segments.IsValidIndex(SelectedSegmentIndex))
		{
			return;
		}
		UMontageTrackAnimSegment* MontageSection =
			Cast<UMontageTrackAnimSegment>(
				SequencesTrack->Segments[SelectedSegmentIndex]);
		if (!MontageSection)
		{
			return;
		}

		UAnimSequence* AnimSequence = MontageSection->AnimSequence;
		if (!AnimSequence) { return; }

		// The menu is a floating window that can outlive this row, so its actions hold what they edit weakly.
		const TWeakObjectPtr<UMontageTrack_Sequences>  WeakTrack   = SequencesTrack;
		const TWeakObjectPtr<UMontageTrackAnimSegment> WeakSegment = MontageSection;
		const TWeakPtr<FDopeSheetTrackViewModel>       WeakModel   = TrackModel;
		const int32                                    SegmentIndex = SelectedSegmentIndex;

		ContextMenuBuilder.BeginSection(TEXT("MontageSection"), LOCTEXT("MontageSection", "Montage Section"));
		{
			FAssetThumbnailConfig ThumbnailConfig;

			TSharedPtr<FAssetThumbnail> Thumb = MakeShared<FAssetThumbnail>(AnimSequence,
			                                                                ThumbnailIconResolution,
			                                                                ThumbnailIconResolution,
			                                                                UThumbnailManager::Get().
			                                                                GetSharedThumbnailPool());
			auto AnimSectionDetails = SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("NoBorder"))
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Left)
					.AutoWidth()
					[
						SNew(SBox)
						.MaxDesiredHeight(ThumbnailIconSize)
						.MaxDesiredWidth(ThumbnailIconSize)
						[
							Thumb->MakeThumbnailWidget(ThumbnailConfig)
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Top)
					.HAlign(HAlign_Center)
					.Padding(FMargin(5, 0))
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::FromString(AnimSequence->GetName()))
						]
						+ SVerticalBox::Slot()
						.Padding(FMargin(0, 5))
						.AutoHeight()
						.HAlign(HAlign_Fill)
						[
							SNew(SAnimMontageSlotPicker, AnimSequence, MontageSection->SlotName)
							.OnSlotChanged(FOnSlotChanged::CreateLambda([WeakTrack, WeakSegment](const FName NewSlotName)
							{
								UMontageTrack_Sequences*  Track   = WeakTrack.Get();
								UMontageTrackAnimSegment* Segment = WeakSegment.Get();
								if (Track && Segment && Segment->SlotName != NewSlotName)
								{
									const FScopedTransaction Transaction(LOCTEXT("ChangeSlotTx", "Change Montage Slot"));
									Segment->Modify();
									Segment->SlotName = NewSlotName;
									Track->NotifyTrackPropertiesChanged();
								}
							}))
						]
					]
				];


			ContextMenuBuilder.AddWidget(AnimSectionDetails, FText::GetEmpty(), true);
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
		ContextMenuBuilder.EndSection();
	}
}

#undef LOCTEXT_NAMESPACE
#endif
