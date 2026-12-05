// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SAnimDopeSheet.h"

#include "DopeSheetController.h"
#include "Styling/AppStyle.h"
#include "EditorWidgetsModule.h"
#include "ITransportControl.h"
#include "MontageGraphEditorStyle.h"
#include "SDopeSheetOutliner.h"
#include "SlateOptMacros.h"
#include "SDopeSheetTimelineSlider.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Fonts/FontMeasure.h"

#define LOCTEXT_NAMESPACE "AnimationDopeSheet"

void FDopeSheetCommands::RegisterCommands()
{
	///////////////////////////////////////////////////////////////
	///Edit Commands
	UI_COMMAND(KeySelection, "Key Selection", "Key Selection", EUserInterfaceActionType::None,
	           FInputChord( EKeys::S));
	
	UI_COMMAND(DeleteSelection, "Delete Selection", "Delete Selection", EUserInterfaceActionType::None,
		FInputChord( EKeys::Delete));

	UI_COMMAND(CopySelection, "Copy", "Copy the selected sections", EUserInterfaceActionType::None,
		FInputChord(EModifierKey::Control, EKeys::C));

	UI_COMMAND(PasteSelection, "Paste", "Paste sections onto the current node", EUserInterfaceActionType::None,
		FInputChord(EModifierKey::Control, EKeys::V));

	///////////////////////////////////////////////////////////////
	///Timeline Commands
	UI_COMMAND(TogglePlayback, "Play Timeline", "Play Timeline", EUserInterfaceActionType::Button,
	           FInputChord(EKeys::SpaceBar));

	///////////////////////////////////////////////////////////////
	///View Commands
	UI_COMMAND(ResetView, "Reset View", "Reset View", EUserInterfaceActionType::None, FInputChord(EKeys::F));

	///////////////////////////////////////////////////////////////
	///Navigation Commands
	UI_COMMAND(GoToStart, "Go To Start", "Move the playhead to the start of the timeline",
		EUserInterfaceActionType::None, FInputChord(EKeys::Home));

	UI_COMMAND(GoToEnd, "Go To End", "Move the playhead to the end of the timeline",
		EUserInterfaceActionType::None, FInputChord(EKeys::End));

	UI_COMMAND(StepFrameForward, "Next Frame", "Step the playhead forward one frame",
		EUserInterfaceActionType::None, FInputChord(EKeys::Period));

	UI_COMMAND(StepFrameBackward, "Previous Frame", "Step the playhead back one frame",
		EUserInterfaceActionType::None, FInputChord(EKeys::Comma));

}


FDopeSheetFrameCellRenderer::FDopeSheetFrameCellRenderer()
{
	CellBrush       = FMontageGraphEditorStyle::Get().GetBrush("MontageGraph.DopeSheet.Cell");
	CellBrush_Active = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.DopeSheet.Cell.Hover");


	LineColor = FLinearColor::White;
}

inline void FDopeSheetFrameCellRenderer::Update(const TSharedPtr<FDopeSheetController>& Controller, const FGeometry& AllottedGeometry)
{

	FrameGeometries.Reset();
}

inline void FDopeSheetFrameCellRenderer::Draw(FSlateWindowElementList&                OutDrawElements,
                                              int32                                   LayerId,
                                              const FGeometry&                        AllottedGeometry,
                                              const TSharedPtr<FDopeSheetController>& Controller) const
{

	
	FSlateRect ViewRect = Controller->EditableRect;
	float AccumulatedXOffset = ViewRect.Left;
	
	for (int i = 0; i < Controller->ViewSections.Num(); i++)
	{
		FDopeSheetViewSection ViewSection = Controller->ViewSections[i];
		const float           CellWidth   = Controller->CachedSectionCellWidths[i];
		const int             NumOfFrames = ViewSection.NumOfFrames;

		// Determine which frame column the playhead sits in for this section
		int32 ActiveFrameInSection = -1;
		{
			const float PlayHeadTime    = Controller->GetPlayHeadTime();
			const float SectionDuration = ViewSection.EndTime - ViewSection.StartTime;
			if (SectionDuration > KINDA_SMALL_NUMBER
				&& PlayHeadTime >= ViewSection.StartTime
				&& PlayHeadTime <= ViewSection.EndTime)
			{
				const float T    = (PlayHeadTime - ViewSection.StartTime) / SectionDuration;
				ActiveFrameInSection = FMath::Clamp(FMath::FloorToInt(T * NumOfFrames), 0, NumOfFrames - 1);
			}
		}

		for (const FDopeSheetRow& Row : Controller->Rows)
		{
			// Honoured rather than ignored: the Sequences track sets bShouldDrawCells false because
			// it lays its anim segments out end to end and the frame checkerboard behind them is
			// just noise.  The check used to be commented out, so the flag did nothing.
			if (Row.Track && !Row.Track->bShouldDrawCells)
			{
				continue;
			}

			// Cells start below the separator, so the divider stays a clean unpainted band rather
			// than being tiled over by the first frame column of the row beneath it.
			const float AccumulatedYOffset = Row.ContentTop();
			const float FrameHeight        = Row.Height;

			for (int FrameIndex = 0; FrameIndex < NumOfFrames; FrameIndex++)
			{
				const bool         bIsActive = (FrameIndex == ActiveFrameInSection);
				const FSlateBrush* Brush     = CellBrush;
				const FLinearColor CellColor =
					((FrameIndex % 2 == 0) ? FLinearColor::White : FLinearColor(0.85f, 0.85f, 0.85f, 0.9f));

				if (bIsActive)
				{
					FSlateDrawElement::MakeBox
						(
							OutDrawElements,
							LayerId + 1,
							AllottedGeometry.ToPaintGeometry(
								FVector2f(CellWidth, FrameHeight),
								FSlateLayoutTransform(FVector2f(AccumulatedXOffset + (CellWidth * FrameIndex), AccumulatedYOffset))),
							CellBrush_Active,
							ESlateDrawEffect::None,
							CellColor
							);
				}
				//////////////////////////////////////////////////////////////////////////
				// Draw frame cells
				FSlateDrawElement::MakeBox
				(
					OutDrawElements,
					LayerId + 1,
					AllottedGeometry.ToPaintGeometry(
						FVector2f(CellWidth, FrameHeight),
						FSlateLayoutTransform(FVector2f(AccumulatedXOffset + (CellWidth * FrameIndex), AccumulatedYOffset))),
					Brush,
					ESlateDrawEffect::None,
					CellColor
				);
			}
		}
		AccumulatedXOffset += CellWidth * NumOfFrames;
	}
}


static const FLinearColor VoidBrushColor = FLinearColor(.1f, .1f, .1f, .25f);

void SDopeSheet::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController)
{

	VoidBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.TimelineSlider.Void");


	Controller = InController;
	Controller->OnUpdate.AddSPLambda(this, [this](EDopeSheetFlags UpdatedFlags)
	{
		CellRenderer.Update(Controller, GetCachedGeometry());
		
		if (EnumHasAnyFlags(UpdatedFlags, EDopeSheetFlags::AllHorizontal))
		{
			Controller->UpdateViewForGeometry(GetCachedGeometry());
		}

		// VLayoutChanged (an expand/collapse, or a track resize) reorders Rows, so the timeline has
		// to be rebuilt for it as well -- the outliner already refreshed on both flags, and only the
		// timeline was relying on a per-row visibility lambda to fake it.
		if (EnumHasAnyFlags(UpdatedFlags, EDopeSheetFlags::RebuildTracks | EDopeSheetFlags::VLayoutChanged))
		{
			RebuildTracks();
		}
	});

	ChildSlot
	[
		SNew(SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Clipping(EWidgetClipping::Inherit)
		[
			SAssignNew(TrackVerticalBox, SVerticalBox)
		]
	];

}

int32 SDopeSheet::OnPaint(const FPaintArgs&        Args, const FGeometry& AllottedGeometry,
                          const FSlateRect&        MyCullingRect,
                          FSlateWindowElementList& OutDrawElements, int32 LayerId,
                          const FWidgetStyle&      InWidgetStyle,
                          bool                     bParentEnabled) const
{
	
	LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
	                                   InWidgetStyle,
	                                   bParentEnabled);
	
	if (!Controller || !Controller->CanDraw())
	{
		return LayerId;
	}

	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.GetLayoutBoundingRect()));

	//////////////////////////////////////////////////////////////////////////
	// Draw PlayHead & PlayLine
	//////////////////////////////////////////////////////////////////////////
	float PlayHeadTime = Controller->GetPlayHeadTime();
	if (PlayHeadTime >= Controller->ViewStartTime
		&& PlayHeadTime <= Controller->ViewEndTime)
	{
		TArray<FVector2f> LinePoints;
		LinePoints.AddUninitialized(2);

		const float LineXPos = Controller->TimeToXOffset(PlayHeadTime, AllottedGeometry);
		LinePoints[0]        = FVector2f(LineXPos, Controller->TimeSliderHeight.Get());
		LinePoints[1]        = FVector2f(LineXPos, AllottedGeometry.Size.Y);

		constexpr float Thickness    = 1.f;
		constexpr float DashLengthPx = 3.f;
		FSlateDrawElement::MakeDashedLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			MoveTemp(LinePoints),
			ESlateDrawEffect::None,
			FLinearColor(1.f, 1.f, 1.f, 125.f / 255.f),
			Thickness,
			DashLengthPx
		);
	}

	const FSlateRect ViewRect = Controller->EditableRect;
	constexpr float Thickness    = 1.f;
	constexpr float DashLengthPx = 3.f;

	TArray<FVector2f> LinePoints;
	{
		LinePoints.AddUninitialized(2);

		const float StartLineXPos = ViewRect.Left;
		LinePoints[0]             = FVector2f(StartLineXPos, 0);
		LinePoints[1]             = FVector2f(StartLineXPos, AllottedGeometry.Size.Y);

		FSlateDrawElement::MakeDashedLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			MoveTemp(LinePoints),
			ESlateDrawEffect::None,
			FLinearColor(0.f, 1.f, 0.f, 125.f / 255.f),
			Thickness,
			DashLengthPx
		);
	}
	{
		LinePoints.AddUninitialized(2);
		
		const float EndLineXPos = ViewRect.Right;
		LinePoints[0]           = FVector2f(EndLineXPos, 0);
		LinePoints[1]           = FVector2f(EndLineXPos, AllottedGeometry.Size.Y);

		FSlateDrawElement::MakeDashedLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			MoveTemp(LinePoints),
			ESlateDrawEffect::None,
			FLinearColor(1.f, 0.f, 0.f, 125.f / 255.f),
			Thickness,
			DashLengthPx
		);
	}
	
	//////////////////////////////////////////////////////////////////////////
	// Draw Void Geometry
	//////////////////////////////////////////////////////////////////////////
	{
		FPaintGeometry VoidGeometry =
			AllottedGeometry.ToPaintGeometry(
				FVector2f(ViewRect.Left, AllottedGeometry.Size.Y),
				FSlateLayoutTransform(FVector2f(0.f, Controller->TimeSliderHeight.Get())));

		
		FSlateDrawElement::MakeBox
		(
			OutDrawElements,
			LayerId,
			VoidGeometry,
			VoidBrush,
			ESlateDrawEffect::None,
			VoidBrushColor
		);
	}
	{
		FPaintGeometry VoidGeometry =
			AllottedGeometry.ToPaintGeometry(
				FVector2f(AllottedGeometry.Size.X - ViewRect.Right, AllottedGeometry.Size.Y),
				FSlateLayoutTransform(FVector2f(ViewRect.Right, Controller->TimeSliderHeight.Get())));

		FSlateDrawElement::MakeBox
		(
			OutDrawElements,
			LayerId,
			VoidGeometry,
			VoidBrush,
			ESlateDrawEffect::None,
			VoidBrushColor
		);
	}


	//////////////////////////////////////////////////////////////////////////
	// Draw Track Cells
	//////////////////////////////////////////////////////////////////////////
	CellRenderer.Draw(OutDrawElements, LayerId, AllottedGeometry, Controller);

	//////////////////////////////////////////////////////////////////////////
	// Draw Selection Box
	//////////////////////////////////////////////////////////////////////////
	Controller->DrawSelection(OutDrawElements, LayerId + 2, AllottedGeometry);

	//////////////////////////////////////////////////////////////////////////
	// Draw Stats Overlay — floats at the bottom of the playhead line
	//////////////////////////////////////////////////////////////////////////
	if (PlayHeadTime >= Controller->ViewStartTime
		&& PlayHeadTime <= Controller->ViewEndTime
		&& !Controller->ViewSections.IsEmpty())
	{
		// Reuse the same floor-based frame calculation as the cell renderer
		int32 CurrentFrame = 0;
		{
			int32 Accumulated = 0;
			for (const FDopeSheetViewSection& Section : Controller->ViewSections)
			{
				const float Dur = Section.EndTime - Section.StartTime;
				if (Dur > KINDA_SMALL_NUMBER
					&& (PlayHeadTime <= Section.EndTime || &Section == &Controller->ViewSections.Last()))
				{
					const float T = FMath::Clamp((PlayHeadTime - Section.StartTime) / Dur, 0.f, 1.f);
					CurrentFrame  = Accumulated + FMath::Clamp(FMath::FloorToInt(T * Section.NumOfFrames), 0, Section.NumOfFrames - 1);
					break;
				}
				Accumulated += Section.NumOfFrames;
			}
		}

		const int32   TotalFrames   = Controller->TotalNumberOfFrames;
		const float   TotalDuration = Controller->ViewSections.Last().EndTime;
		const FString StatsText     = FString::Printf(
			TEXT("%d/%d  (%.2fs/%.2fs)"),
			CurrentFrame, TotalFrames, PlayHeadTime , TotalDuration);

		static const FSlateFontInfo StatsFont  = FCoreStyle::GetDefaultFontStyle("Regular", 9);
		static const FLinearColor   StatsColor = FLinearColor(1.f, 1.f, 1.f, 0.6f);

		TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2D TextMeasure = FontMeasure->Measure(StatsText, StatsFont);

		// Center on the playhead line, then clamp so the label never clips
		// outside the editable rect on either side.
		const float LineXPos = Controller->TimeToXOffset(PlayHeadTime, AllottedGeometry);
		const float TextX    = FMath::Clamp(
			LineXPos - TextMeasure.X * 0.5f,
			ViewRect.Left,
			ViewRect.Right - TextMeasure.X);
		const float TextY    = AllottedGeometry.Size.Y - TextMeasure.Y - 6.f;

		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(
				FVector2f(TextMeasure),
				FSlateLayoutTransform(FVector2f(TextX, TextY))),
			StatsText,
			StatsFont,
			ESlateDrawEffect::None,
			StatsColor
		);
	}

	OutDrawElements.PopClip();
	return LayerId;
}

FVector2D SDopeSheet::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	FVector2D NewDesiredSize = SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);

	// Fill the track-area viewport vertically so empty space below the last row still receives input.
	if (Controller.IsValid() && Controller->ViewportHeight > 0.f)
	{
		NewDesiredSize.Y = FMath::Max(NewDesiredSize.Y, static_cast<double>(Controller->ViewportHeight));
	}

	return NewDesiredSize;
}

FReply SDopeSheet::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Controller->OnMouseButtonDown(InGeometry, InMouseEvent, SharedThis(this));
}

FReply SDopeSheet::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Controller->OnMouseButtonUp(InGeometry, InMouseEvent, SharedThis(this));
}

FReply SDopeSheet::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Controller->OnMouseMove(InGeometry, InMouseEvent);
}

FReply SDopeSheet::OnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& MouseEvent)
{
	////////////////////////////////////////////////////////////////////////////////////////////////
	/// Scroll View Horizontally(Move Left/Right)
	 if (MouseEvent.IsShiftDown())
	{
		float Delta = MouseEvent.GetWheelDelta() * .1f;
		Controller->ScrollView(Delta);
	}
	////////////////////////////////////////////////////////////////////////////////////////////////
	/// ZoomIn View (Narrows down the view range)
	else if (MouseEvent.IsControlDown())
	{
		FVector2f   MouseLocationAbsolute = MouseEvent.GetScreenSpacePosition();
		FVector2f   MouseLocation         = InGeometry.AbsoluteToLocal(MouseLocationAbsolute);
		const float Center                = Controller->ConvertXCoordToTime(MouseLocation.X, InGeometry);
		const float Delta                 = MouseEvent.GetWheelDelta() * -.1f;
		Controller->ZoomInView(Delta, Center);
	}

	return SCompoundWidget::OnMouseWheel(InGeometry, MouseEvent);
}

FCursorReply SDopeSheet::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	// Advertise the committed marquee as grabbable — without this the box gives no hint that it can
	// be dragged, and the rows underneath it report no cursor of their own.
	if (Controller.IsValid())
	{
		if (Controller->IsMovingSelection())
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHandClosed);
		}
		if (Controller->IsPointInsideCommittedSelection(CursorEvent.GetScreenSpacePosition()))
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHand);
		}
	}

	return SCompoundWidget::OnCursorQuery(MyGeometry, CursorEvent);
}

FReply SDopeSheet::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	Controller->OnKeyDown(MyGeometry, InKeyEvent);
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SDopeSheet::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	Controller->OnKeyUp(MyGeometry, InKeyEvent);
	return SCompoundWidget::OnKeyUp(MyGeometry, InKeyEvent);
}

void SDopeSheet::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	Controller->UpdateViewForGeometry(AllottedGeometry);
}

void SDopeSheet::RebuildTracks()
{
	if (!TrackVerticalBox.IsValid())
	{
		return;
	}

	// Cleared unconditionally.  The old early-return happened BEFORE the clear, so deleting the
	// last track left its row painted in the timeline with nothing behind it.
	TrackVerticalBox->ClearChildren();

	// Built from the controller's row layout rather than from RootTracks + every child, so the
	// timeline and the outliner cannot disagree about which rows exist or in what order.  Rows is
	// already the expansion-aware flattening, so no visibility filtering is needed here.
	for (const FDopeSheetRow& Row : Controller->Rows)
	{
		TSharedPtr<FDopeSheetTrackViewModel> TrackModel = Controller->FindTrackModel(Row.Track);
		if (!TrackModel.IsValid())
		{
			continue;
		}

		TrackVerticalBox->AddSlot()
		                .VAlign(VAlign_Top)
		                .AutoHeight()
		[
			TrackModel->MakeTrackTimelineWidget()
		];
	}
}

/** Constructs this widget with InArgs */
void SAnimDopeSheet::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController)
{
	Controller = InController;

	CreateDopeSheetCommands();

	TSharedRef<SScrollBar> ScrollBar =
		SNew(SScrollBar)
		.Thickness(FVector2D(6.0f, 6.0f));
		
		
	FEditorWidgetsModule& EditorWidgetsModule = FModuleManager::Get().LoadModuleChecked<FEditorWidgetsModule>("EditorWidgets");
	// Transport control args
	{
		// The transport Persona puts under its timeline, driving the same controller as the ruler and the
		// keyboard, so every way of moving the playhead agrees on whether it is playing.
		FTransportControlArgs TransportControlArgs;
		TransportControlArgs.OnBackwardEnd.BindSP(this, &SAnimDopeSheet::OnTransportBackwardEnd);
		TransportControlArgs.OnBackwardStep.BindSP(this, &SAnimDopeSheet::OnTransportBackwardStep);
		TransportControlArgs.OnBackwardPlay.BindSP(this, &SAnimDopeSheet::OnTransportBackwardPlay);
		TransportControlArgs.OnForwardPlay.BindSP(this, &SAnimDopeSheet::OnTransportForwardPlay);
		TransportControlArgs.OnForwardStep.BindSP(this, &SAnimDopeSheet::OnTransportForwardStep);
		TransportControlArgs.OnForwardEnd.BindSP(this, &SAnimDopeSheet::OnTransportForwardEnd);
		TransportControlArgs.OnToggleLooping.BindSP(this, &SAnimDopeSheet::OnTransportToggleLooping);
		TransportControlArgs.OnGetLooping.BindSP(this, &SAnimDopeSheet::IsTransportLooping);
		TransportControlArgs.OnGetPlaybackMode.BindSP(this, &SAnimDopeSheet::GetTransportPlaybackMode);

		// No record button and no stop: the dope sheet only scrubs and plays.
		for (const ETransportControlWidgetType Button : {
			     ETransportControlWidgetType::BackwardEnd, ETransportControlWidgetType::BackwardStep,
			     ETransportControlWidgetType::BackwardPlay, ETransportControlWidgetType::ForwardPlay,
			     ETransportControlWidgetType::ForwardStep, ETransportControlWidgetType::ForwardEnd,
			     ETransportControlWidgetType::Loop})
		{
			TransportControlArgs.WidgetsToCreate.Emplace(Button);
		}

		TransportControlArgs.bAreButtonsFocusable = false;

		TransportControls = EditorWidgetsModule.CreateTransportControl(TransportControlArgs);
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.FillHeight(1.f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			.Style(FAppStyle::Get(), "DetailsView.Splitter")
			+ SSplitter::Slot()
			.MinSize(15.f)
			.Value(0.175f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.AutoHeight()
				.MaxHeight(Controller->TimeSliderHeight)
				.MinHeight(Controller->TimeSliderHeight)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.Padding(6)
					.FillWidth(1.f)
					[
						SAssignNew(OutlinerFilterBox, SSearchBox)
						.OnTextChanged(this, &SAnimDopeSheet::OnOutlinerFilterTextChanged)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SAssignNew(CollectionsButton, SComboButton)
						.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
						.HasDownArrow(true)
						.OnGetMenuContent(this, &SAnimDopeSheet::MakeCollectionsMenuContent)
						.ButtonContent()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("CollectionsButton", "Collections"))
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						]
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				.Padding(0)
				[
					SAssignNew(OutlinerWidget, SDopeSheetOutliner, Controller)
					.ExternalScrollbar(ScrollBar.ToSharedPtr())
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.f, 2.f)
				[
					TransportControls.ToSharedRef()
				]
			]
			+ SSplitter::Slot()
			.Value(0.825f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[

					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					.Padding(0)
					.MaxHeight(Controller->TimeSliderHeight)
					.MinHeight(Controller->TimeSliderHeight)
					.AutoHeight()
					[
						SNew(SDopeSheetTimelineSlider, InController)
					]
					+ SVerticalBox::Slot()
					.VAlign(VAlign_Fill)
					.HAlign(HAlign_Fill)
					.FillHeight(1.f)
					.Padding(0)
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SAssignNew(TimelineScrollBox, SScrollBox)
							.Orientation(Orient_Vertical)
							.ScrollBarVisibility(EVisibility::Collapsed)
							// The outliner is an STreeView, whose scroll offset is measured in
							// ITEMS; this box measures PIXELS.  The controller's row layout converts
							// exactly, where this used to divide by a hardcoded 32 and so drifted the
							// moment any row was not that tall.
							.OnUserScrolled_Lambda([this](float PixelOffset)
							{
								if (OutlinerWidget.IsValid())
								{
									OutlinerWidget->SetScrollOffset(
										Controller->PixelsToItemOffset(static_cast<double>(PixelOffset)));
								}
							})
							+ SScrollBox::Slot()
							[
								SAssignNew(DopeSheet, SDopeSheet, Controller)
							]
						]

						// The outliner's ExternalScrollbar. It was created and handed over but never
						// placed in a slot, so neither pane had a visible scrollbar at all.  It lives
						// on the timeline edge because that is where the rows are.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							ScrollBar
						]
					]
				]
			]

		]
	];
}

void SAnimDopeSheet::OnOutlinerFilterTextChanged(const FText& Text)
{
	OutlinerWidget->SetFilterText(Text);
};

void SAnimDopeSheet::RequestRefresh()
{
}

void SAnimDopeSheet::SetTracksSource(TArray<UDopeSheetTrackBase*>& Array)
{
	Controller->SetTracksSource(Array);

	if (OutlinerWidget.IsValid())
	{
		OutlinerWidget->RequestTreeRefresh();
	}

	RequestRefresh();
}


void SAnimDopeSheet::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);
}

void SAnimDopeSheet::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);
}

void SAnimDopeSheet::CreateDopeSheetCommands()
{
	check(!DopeSheetActions.IsValid());
	DopeSheetActions = MakeShareable(new FUICommandList);

	const FDopeSheetCommands& Commands   = FDopeSheetCommands::Get();
	FUICommandList&           ActionList = *DopeSheetActions;


	ActionList.MapAction(Commands.KeySelection,
	                     FExecuteAction::CreateSP(this, &SAnimDopeSheet::KeySelection),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);
	
	ActionList.MapAction(Commands.DeleteSelection,
		FExecuteAction::CreateSP(this, &SAnimDopeSheet::DeleteSelection),
		FCanExecuteAction::CreateLambda([] { return true; })
		);

	ActionList.MapAction(Commands.CopySelection,
		FExecuteAction::CreateSP(this, &SAnimDopeSheet::CopySelection),
		FCanExecuteAction::CreateSP(this, &SAnimDopeSheet::CanCopySelection)
		);

	ActionList.MapAction(Commands.PasteSelection,
		FExecuteAction::CreateSP(this, &SAnimDopeSheet::PasteSelection),
		FCanExecuteAction::CreateSP(this, &SAnimDopeSheet::CanPasteSelection)
		);

	ActionList.MapAction(Commands.TogglePlayback,
	                     FExecuteAction::CreateSP(this, &SAnimDopeSheet::TogglePlayback),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);


	ActionList.MapAction(Commands.ResetView,
	                     FExecuteAction::CreateSP(this, &SAnimDopeSheet::ResetView),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);




	ActionList.MapAction(Commands.GoToStart,
	                     FExecuteAction::CreateSP(this, &SAnimDopeSheet::GoToStart),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);


	ActionList.MapAction(Commands.GoToEnd,
	                     FExecuteAction::CreateSP(this, &SAnimDopeSheet::GoToEnd),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);


	ActionList.MapAction(Commands.StepFrameForward,
	                     FExecuteAction::CreateSPLambda(this, [this] { StepFrame(1); }),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);


	ActionList.MapAction(Commands.StepFrameBackward,
	                     FExecuteAction::CreateSPLambda(this, [this] { StepFrame(-1); }),
	                     FCanExecuteAction::CreateLambda([] { return true; })
	);
}


FReply SAnimDopeSheet::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (DopeSheetActions.IsValid() && DopeSheetActions->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SAnimDopeSheet::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	return SCompoundWidget::OnKeyUp(MyGeometry, InKeyEvent);
}


void SAnimDopeSheet::TogglePlayback()
{
	Controller->TogglePlayback();
};


void SAnimDopeSheet::ResetView() const
{
	Controller->FrameViewRange();
}

void SAnimDopeSheet::GoToStart()
{
	Controller->GoToStart();
}

void SAnimDopeSheet::GoToEnd()
{
	Controller->GoToEnd();
}

void SAnimDopeSheet::StepFrame(int32 FrameDelta)
{
	Controller->StepFrame(FrameDelta);
}

FReply SAnimDopeSheet::OnTransportForwardPlay()
{
	Controller->PlayForward();
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportBackwardPlay()
{
	Controller->PlayReverse();
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportForwardStep()
{
	Controller->StepFrame(1);
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportBackwardStep()
{
	Controller->StepFrame(-1);
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportForwardEnd()
{
	Controller->GoToEnd();
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportBackwardEnd()
{
	Controller->GoToStart();
	return FReply::Handled();
}

FReply SAnimDopeSheet::OnTransportToggleLooping()
{
	Controller->ToggleLooping();
	return FReply::Handled();
}

bool SAnimDopeSheet::IsTransportLooping() const
{
	return Controller.IsValid() && Controller->IsLooping();
}

EPlaybackMode::Type SAnimDopeSheet::GetTransportPlaybackMode() const
{
	return Controller.IsValid() ? Controller->GetPlaybackMode() : EPlaybackMode::Stopped;
}

void SAnimDopeSheet::DeleteSelection()
{
	Controller->DeleteSelection();
}

void SAnimDopeSheet::CopySelection()
{
	Controller->CopySelectedSections();
}

bool SAnimDopeSheet::CanCopySelection() const
{
	return Controller->CanCopySections();
}

void SAnimDopeSheet::PasteSelection()
{
	Controller->PasteSections();
}

bool SAnimDopeSheet::CanPasteSelection() const
{
	return Controller->CanPasteSections();
}

void SAnimDopeSheet::KeySelection()
{
	Controller->KeySelection();
}

TSharedRef<SWidget> SAnimDopeSheet::MakeCollectionsMenuContent()
{
	const bool bShouldCloseAfterSelection = false;
	FMenuBuilder MenuBuilder(bShouldCloseAfterSelection, nullptr);

	TSet<FName> CollectionNames = Controller->GetAllCollectionNames();

	if (CollectionNames.IsEmpty())
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("NoCollections", "(no collections)"),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction()
		);
	}
	else
	{
		MenuBuilder.BeginSection("Collections", LOCTEXT("CollectionsSectionHeader", "Collections"));
		for (const FName& Name : CollectionNames)
		{
			MenuBuilder.AddMenuEntry(
				FText::FromName(Name),
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSPLambda(this, [this, Name]()
					{
						const bool bCurrentlyVisible = Controller->IsCollectionVisible(Name);
						Controller->SetCollectionVisibility(Name, !bCurrentlyVisible);
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateSPLambda(this, [this, Name]()
					{
						return Controller->IsCollectionVisible(Name);
					})
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

void SAnimDopeSheet::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (Controller.IsValid())
	{
		Controller->FlushStale();

		// Push the track-area viewport height so SDopeSheet can fill it (empty space below the
		// last row still receives input).
		if (TimelineScrollBox.IsValid())
		{
			Controller->ViewportHeight = TimelineScrollBox->GetCachedGeometry().GetLocalSize().Y;
		}
	}

	if (OutlinerWidget.IsValid() && TimelineScrollBox.IsValid())
	{
		const float TargetPixels = static_cast<float>(
			Controller->ItemOffsetToPixels(OutlinerWidget->GetScrollOffset()));
		if (FMath::Abs(TargetPixels - TimelineScrollBox->GetScrollOffset()) > 0.5f)
		{
			TimelineScrollBox->SetScrollOffset(TargetPixels);
		}
	}
}

#undef LOCTEXT_NAMESPACE
