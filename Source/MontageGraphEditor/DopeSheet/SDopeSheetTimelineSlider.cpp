// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "SDopeSheetTimelineSlider.h"

#include "DopeSheetController.h"
// DopeSheetController.h's inline SetHoveredTrack assigns a weak pointer, which needs the complete track type.
#include "Tracks/DopeSheetTrackBase.h"
#include "MontageGraphEditorStyle.h"
#include "SlateOptMacros.h"
#include "Fonts/FontMeasure.h"

#define LOCTEXT_NAMESPACE "FDopeSheetTimelineSlider"

TSharedPtr<SWidget> FDopeSheetTimelineSliderScrubOp::GetDefaultDecorator() const
{
	return WidgetBeingDragged.Pin();
}

void FDopeSheetTimelineSliderScrubOp::Construct()
{
	FDragDropOperation::Construct();

	CursorDecoratorWindow->SetOpacity(.25f);
}

void FDopeSheetTimelineSliderScrubOp::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}

void FDopeSheetTimelineSliderScrubOp::OnDragged(const class FDragDropEvent& DragDropEvent)
{
}

TSharedRef<FDopeSheetTimelineSliderScrubOp> FDopeSheetTimelineSliderScrubOp::New(
	TSharedPtr<FDopeSheetController> InController,
	TSharedRef<SWidget>              InDraggedWidget, const FVector2D& CursorPosition, const FVector2D& ScreenPositionOfNode)
{
	TSharedRef<FDopeSheetTimelineSliderScrubOp> Operation = MakeShareable(new FDopeSheetTimelineSliderScrubOp);

	Operation->Controller         = InController;
	Operation->WidgetBeingDragged = InDraggedWidget;
	Operation->Offset             = ScreenPositionOfNode - CursorPosition;
	Operation->StartingScreenPos  = ScreenPositionOfNode;

	Operation->Construct();

	return Operation;
}

namespace FDopeSheetTimelineRenderer
{
	static FSlateFontInfo FontInfo = FAppStyle::GetFontStyle("Graph.VectorEditableTextBox");


	struct FFrameDisplaySettings
	{
		int32 MinorTickInterval = 1;
		float MinTextSpacing    = 16.0f; // Minimum pixels between text labels
		float MinPixelsPerFrame = 4.0f;  // Minimum pixels per frame to show any labels

		FLinearColor StartTextColor   = FLinearColor(0.8f, 0.8f, 0.8f, 1.f);
		FLinearColor MajorTextColor   = FLinearColor(0.8f, 0.8f, 0.8f, 0.75f);
		FLinearColor DefaultTextColor = FLinearColor(0.5f, 0.5f, 0.5f, 0.2f);

		FLinearColor TickColor      = FLinearColor(0.5f, 0.5f, 0.5f, 0.1f);
		FLinearColor TickColorMajor = FLinearColor(0.5f, 0.5f, 0.5f, 0.25f);

		const FVector2D TextSize = FVector2D(32.f);
	};


	FFrameDisplaySettings Settings;

	static int32 ComputeFrameAtTime(float InTime, const TArray<FDopeSheetViewSection>& Sections)
	{
		int32 AccumulatedFrames = 0;
		for (const FDopeSheetViewSection& Section : Sections)
		{
			const float SectionDuration = Section.EndTime - Section.StartTime;
			if (InTime <= Section.EndTime || &Section == &Sections.Last())
			{
				if (SectionDuration > KINDA_SMALL_NUMBER)
				{
					const float T = FMath::Clamp((InTime - Section.StartTime) / SectionDuration, 0.f, 1.f);
					return AccumulatedFrames + FMath::Clamp(FMath::FloorToInt(T * Section.NumOfFrames), 0, Section.NumOfFrames - 1);
				}
				return AccumulatedFrames;
			}
			AccumulatedFrames += Section.NumOfFrames;
		}
		return AccumulatedFrames;
	}

	/**
	 * Calculates the optimal tick interval for displaying frame labels based on zoom level
	 * 
	 * @param PixelsPerCell The width of a single frame cell in pixels
	 * @param MinPixelsForText Minimum pixels needed to display a text label
	 * @return The interval at which to display frame number labels (e.g., 5 = show every 5th frame)
	 */
	static int32 CalculateAdaptiveTickInterval(float PixelsPerCell)
	{
		// If zoomed out too far, don't show any text labels
		if (PixelsPerCell < Settings.MinPixelsPerFrame)
		{
			return INT_MAX; // Don't show any labels
		}

		// Calculate how many pixels are needed for a typical frame number plus spacing
		// Assuming 2-3 digits for frame numbers at typical zoom levels
		const float EstimatedTextWidth = 32.0f; // Approximate width of "000" at normal font size
		const float RequiredPixels = EstimatedTextWidth + Settings.MinTextSpacing;

		// Calculate how many frames worth of pixels we need for one label
		int32 FrameInterval = FMath::CeilToInt(RequiredPixels / PixelsPerCell);

		// Round up to nice intervals: 1, 2, 5, 10, 20, 50, 100, etc.
		if (FrameInterval <= 1) return 1;
		if (FrameInterval <= 2) return 2;
		if (FrameInterval <= 5) return 5;
	
		// For larger intervals, round to nearest power of 10 or 5x power of 10
		int32 Magnitude = 1;
		while (Magnitude * 10 <= FrameInterval)
		{
			Magnitude *= 10;
		}

		if (FrameInterval <= Magnitude * 2) return Magnitude * 2;
		if (FrameInterval <= Magnitude * 5) return Magnitude * 5;
		return Magnitude * 10;
	}

	/**
	 * Determines the major tick interval for visual emphasis based on frame spacing
	 * Major ticks get thicker lines and are always shown regardless of text
	 */
	static int32 CalculateMajorTickInterval(int32 CurrentLabelInterval)
	{
		// Major ticks should be shown less frequently than text labels
		// If showing every 20 frames, show major ticks every 100 frames, etc.
		// INT_MAX means "no labels"; multiplying it would overflow.
		if (CurrentLabelInterval >= INT_MAX / 5) return INT_MAX;
		if (CurrentLabelInterval <= 1) return 5;
		if (CurrentLabelInterval <= 2) return 10;
		if (CurrentLabelInterval <= 5) return 25;
		if (CurrentLabelInterval <= 10) return 50;
		return CurrentLabelInterval * 5;
	}

	static void RenderTimeline(FSlateWindowElementList& OutDrawElements,
		int32                                           LayerId,
		const FGeometry&                                AllottedGeometry,
		const TSharedPtr<FDopeSheetController>&         Controller)
	{
		const FSlateRect ViewRect           = Controller->EditableRect;
		float            AccumulatedXOffset = ViewRect.Left;
		for (int i = 0; i < Controller->ViewSections.Num(); i++)
		{
			FDopeSheetViewSection ViewSection   = Controller->ViewSections[i];
			const float           PixelsPerCell = Controller->CachedSectionCellWidths[i];
			const int             NumOfFrames   = ViewSection.NumOfFrames;

			// Calculate adaptive intervals based on current zoom level
			const int32 LabelInterval = CalculateAdaptiveTickInterval(PixelsPerCell);
			const int32 MajorInterval = CalculateMajorTickInterval(LabelInterval);
			const bool  bShowLabels   = LabelInterval != INT_MAX;

			// Only draw if there's enough space
			if (PixelsPerCell >= 0.5f)
			{
				TArray<FVector2f> LinePoints;
				LinePoints.AddUninitialized(2);

				// Only the frames on screen.  One label interval of slack on the left keeps a
				// centred label whose frame is just off screen.
				const float ViewWidth  = AllottedGeometry.GetLocalSize().X;
				const int32 Slack      = bShowLabels ? LabelInterval : 0;
				const int32 FirstFrame = FMath::Max(0,
					FMath::FloorToInt((0.f - AccumulatedXOffset) / PixelsPerCell) - Slack);
				const int32 EndFrame   = FMath::Min(NumOfFrames,
					FMath::CeilToInt((ViewWidth - AccumulatedXOffset) / PixelsPerCell) + 1);

				for (int FrameIndex = FirstFrame; FrameIndex < EndFrame; FrameIndex++)
				{
					const float OffsetX = AccumulatedXOffset + (PixelsPerCell * FrameIndex);

					// Determine tick properties
					bool        bIsMajorTick = (FrameIndex % MajorInterval == 0);
					float       TickHeight   = bIsMajorTick ? AllottedGeometry.Size.Y : AllottedGeometry.Size.Y * 0.7f;
					FLinearColor TickColor   = bIsMajorTick ? Settings.TickColorMajor : Settings.TickColor;
					float        TickYOffset = 0.0f;

					// Draw tick mark
					{
						FVector2f Offset(OffsetX, TickYOffset);
						FVector2f TickSize(1.0f, TickHeight);

						LinePoints[0] = FVector2f(0.0f, 0.0f);
						LinePoints[1] = FVector2f(0.0f, TickHeight);

						const bool bAntiAliasLines = false;
						FSlateDrawElement::MakeLines(
							OutDrawElements,
							LayerId + 2,
							AllottedGeometry.ToPaintGeometry(TickSize, FSlateLayoutTransform(Offset)),
							LinePoints,
							ESlateDrawEffect::None,
							TickColor,
							bAntiAliasLines
						);
					}

					// Draw frame number text (if appropriate zoom level and interval matches)
					if (bShowLabels && (FrameIndex % LabelInterval == 0))
					{
						const FString FrameString = FString::FromInt(FrameIndex);
						FLinearColor  TextColor   = bIsMajorTick ? Settings.MajorTextColor : Settings.DefaultTextColor;

						float TextXOffset = OffsetX;

						if (FrameIndex == 0)
						{
							// Left align for first frame
							TextXOffset += 2.0f;
						}
						else if (FrameIndex == NumOfFrames - 1)
						{
							// Right align for last frame
							TextXOffset += PixelsPerCell - FrameString.Len() * Settings.TextSize.X - 2.0f;
						}
						else
						{
							// Center align for middle frames
							TextXOffset += (PixelsPerCell * LabelInterval - FrameString.Len() * Settings.TextSize.X) * 0.5f;
						}

						FPaintGeometry TextGeometry = AllottedGeometry.ToPaintGeometry(
							FVector2f(Settings.TextSize),
							FSlateLayoutTransform(FVector2f(TextXOffset, 2.f))
						);
						
						FSlateDrawElement::MakeText(
							OutDrawElements,
							LayerId + 1,
							TextGeometry,
							FrameString,
							FontInfo,
							ESlateDrawEffect::None,
							TextColor
						);
					}
				}
			}

			AccumulatedXOffset += PixelsPerCell * NumOfFrames;
		}
		LayerId += 2; // Account for background and text layers
	}
};

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SDopeSheetTimelineSlider::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController)
{
	Controller = InController;

	BackgroundBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.TimelineSlider.Background");
	BackgroundBrush_Active = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.TimelineSlider.Cell.Major");
	BackgroundBrush_Inactive = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.TimelineSlider.Background.Inactive");
	EndCellBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.TimelineSlider.Cell.End");
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

int32 SDopeSheetTimelineSlider::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect&                                     MyCullingRect,
	FSlateWindowElementList&                              OutDrawElements, int32 LayerId,
	const FWidgetStyle&                                   InWidgetStyle,
	bool                                                  bParentEnabled) const
{
	LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);

	if (!Controller || !Controller->CanDraw())
	{
		return LayerId;
	}

	const FSlateRect ViewRect = Controller->EditableRect;
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.GetLayoutBoundingRect()));

	const float SliderHeight = Controller->TimeSliderHeight.Get();

	//////////////////////////////////////////////////////////////////////////
	// *Draw Timeline Background*//
	//////////////////////////////////////////////////////////////////////////

	// Empty state: no view sections yet (no node selected) — draw a plain full-width background
	// rather than collapsing the active range to zero width.
	if (Controller->ViewSections.IsEmpty())
	{
		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				AllottedGeometry.ToPaintGeometry(
					FVector2f(AllottedGeometry.Size.X, SliderHeight),
					FSlateLayoutTransform(FVector2f::ZeroVector)),
				BackgroundBrush,
				ESlateDrawEffect::None
				);

		OutDrawElements.PopClip();
		return LayerId;
	}

	{
		// Left
		FPaintGeometry BackgroundGeometry =
			AllottedGeometry.ToPaintGeometry(
				FVector2f(ViewRect.Left, SliderHeight),
				FSlateLayoutTransform(FVector2f(0.f, 0.f)));
		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				BackgroundGeometry,
				BackgroundBrush_Inactive,
				ESlateDrawEffect::None
				);
	}

	{
		// Middle
		FPaintGeometry BackgroundGeometry =
			AllottedGeometry.ToPaintGeometry(
				FVector2f(ViewRect.GetSize().X, SliderHeight),
				FSlateLayoutTransform(FVector2f(ViewRect.Left, 0)));

		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				BackgroundGeometry,
				BackgroundBrush,
				ESlateDrawEffect::None
				);
	}

	{
		// Right — width in local space (GetAbsoluteSize would overdraw at DPI scale != 1)
		FPaintGeometry BackgroundGeometry =
			AllottedGeometry.ToPaintGeometry(
				FVector2f(FMath::Max(AllottedGeometry.Size.X - FMath::Max(ViewRect.Right, 0.f), 0.f), SliderHeight),
				FSlateLayoutTransform(FVector2f(FMath::Max(ViewRect.Right, 0), 0)));
		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				BackgroundGeometry,
				BackgroundBrush_Inactive,
				ESlateDrawEffect::None
				);
	}

	//////////////////////////////////////////////////////////////////////////
	// *Draw Timeline Frame Text/Ticks*//
	//////////////////////////////////////////////////////////////////////////
	FDopeSheetTimelineRenderer::RenderTimeline(
		OutDrawElements,
		LayerId++,
		AllottedGeometry,
		Controller
		);

	static const float PlayHeadHalfSize = 8.f;

	//////////////////////////////////////////////////////////////////////////
	// Draw hover preview line

	const float TimelineHoverTime = Controller->GetHoverTime();
	if (TimelineHoverTime > 0.f)
	{
		const float LineXPos = FMath::Clamp(AllottedGeometry.Size.X * TimelineHoverTime,
			ViewRect.Left,
			ViewRect.Right);
		const float PlayHeadYOffet = AllottedGeometry.Size.Y - 2.f * PlayHeadHalfSize;

		static const FSlateBrush* PlayHeadPreviewBrush = FMontageGraphEditorStyle::Get().GetBrush(
			"MontageGraph.Timeline.PlayHead.Preview");

		FLinearColor PreviewColor = FLinearColor(1.f, 1.f, 1.f, .5f);

		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				AllottedGeometry.ToPaintGeometry(
					FVector2f(2.f * PlayHeadHalfSize, 2.f * PlayHeadHalfSize),
					FSlateLayoutTransform(FVector2f(LineXPos - PlayHeadHalfSize, PlayHeadYOffet))),
				PlayHeadPreviewBrush,
				ESlateDrawEffect::None,
				PreviewColor

				);

		TArray<FVector2f> LinePoints;
		LinePoints.AddUninitialized(2);
		LinePoints[0]                = FVector2f(LineXPos, 0.0f);
		LinePoints[1]                = FVector2f(LineXPos, AllottedGeometry.Size.Y - PlayHeadYOffet);
		constexpr float Thickness    = 1.f;
		constexpr float DashLengthPx = 3.f;
		FSlateDrawElement::MakeDashedLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			MoveTemp(LinePoints),
			ESlateDrawEffect::None,
			PreviewColor,
			Thickness,
			DashLengthPx
			);
	}

	//////////////////////////////////////////////////////////////////////////
	// Draw PlayHead
	{
		static const FSlateBrush* PlayHeadBrush = FMontageGraphEditorStyle::Get().GetBrush(
			"MontageGraph.Timeline.PlayHead");
		const float LineXPos = Controller->TimeToXOffset(Controller->GetPlayHeadTime(), AllottedGeometry);
		FSlateDrawElement::MakeBox
			(
				OutDrawElements,
				LayerId++,
				AllottedGeometry.ToPaintGeometry(
					FVector2f(2.f * PlayHeadHalfSize, 2.f * PlayHeadHalfSize),
					FSlateLayoutTransform(FVector2f(LineXPos - PlayHeadHalfSize, AllottedGeometry.Size.Y - 2.f * PlayHeadHalfSize))),
				PlayHeadBrush,
				ESlateDrawEffect::None,
				FLinearColor::White
				);
	}

	OutDrawElements.PopClip();

	return LayerId;
};

void SDopeSheetTimelineSlider::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	// Only clear hover when we're not actively scrubbing (mouse captured)
	if (!HasMouseCapture())
	{
		Controller->SetHoverTime(-1.f);
	}
}

FReply SDopeSheetTimelineSlider::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FVector2f MouseLocationAbsolute = InMouseEvent.GetScreenSpacePosition();
	FVector2f MouseLocation         = InGeometry.AbsoluteToLocal(MouseLocationAbsolute);

	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		// Clamp to the editable rect so scrubbing stops at the clip boundaries
		// even when the cursor has moved outside the widget.
		const FSlateRect ViewRect  = Controller->EditableRect;
		const float      ClampedX  = FMath::Clamp(MouseLocation.X, ViewRect.Left, ViewRect.Right);
		Controller->SetPlayHeadTime(Controller->ConvertXCoordToTime(ClampedX, InGeometry), true);
	}
	else
	{
		const float NormalizedX = MouseLocation.X / InGeometry.GetLocalSize().X;
		Controller->SetHoverTime(NormalizedX);
	}

	return FReply::Handled();
}

FReply SDopeSheetTimelineSlider::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		FVector2f MouseLocationAbsolute = InMouseEvent.GetScreenSpacePosition();
		FVector2f MouseLocation         = InGeometry.AbsoluteToLocal(MouseLocationAbsolute);

		// Pause for the duration of the scrub before the first move, so the click itself is not played through.
		// EndScrub resumes whatever was running.
		Controller->BeginScrub();

		const FSlateRect ViewRect   = Controller->EditableRect;
		const float      SetAtCoord = FMath::Clamp(MouseLocation.X, ViewRect.Left, ViewRect.Right);
		Controller->SetPlayHeadTime(Controller->ConvertXCoordToTime(SetAtCoord, InGeometry), true);

		return FReply::Handled()
			.CaptureMouse(SharedThis(this))
			.SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	 }
	return FReply::Unhandled();
}

FReply SDopeSheetTimelineSlider::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Controller->EndScrub();
		Controller->SetHoverTime(-1.f);
		return FReply::Handled().ReleaseMouseCapture();
	}

	return FReply::Unhandled();
}

FCursorReply SDopeSheetTimelineSlider::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	return FCursorReply::Cursor(EMouseCursor::ResizeLeftRight);
}

#undef LOCTEXT_NAMESPACE