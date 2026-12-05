// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SDopeSheetTrackSection.h"

#include "MontageGraphEditorStyle.h"
#include "ScopedTransaction.h"
#include "SlateOptMacros.h"
#include "DopeSheet/DopeSheetController.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"

#define LOCTEXT_NAMESPACE "DopeSheetTrackSection"

//
TSharedPtr<SWidget> FDopeSheetSectionDragDrop_Resize::GetDefaultDecorator() const
{

	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(STextBlock)
			.Text_Lambda([this] {
				return FText::FromString(DecoratorString);
			})
		];
}

void FDopeSheetSectionDragDrop_Resize::Construct()
{
	FDragDropOperation::Construct();
}

void FDopeSheetSectionDragDrop_Resize::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (TSharedPtr<SDopeSheetTrackSection_SizeHandle> Handle = HandleWidget.Pin())
	{
		Handle->bIsDragged = false;
	}

	if (SectionModel.IsValid())
	{
		// Wrap the commit in a transaction so the resize can be undone with Ctrl-Z.
		// CommitTimeRange() calls Section->Modify() before writing the new times, so
		// the pre-drag state is captured within this scope.
		const FScopedTransaction Transaction(
			LOCTEXT("ResizeDopeSheetSection_Transaction", "Resize Timeline Section"));
		SectionModel.Pin()->CommitTimeRange();
	}


	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}


void FDopeSheetSectionDragDrop_Resize::OnDragged(const class FDragDropEvent& DragDropEvent)
{
	TSharedPtr<FDopeSheetSectionViewModel> SectionModelPtr = SectionModel.Pin();
	if (!SectionModelPtr || !SectionModelPtr->TrackModelPtr || !SectionModelPtr->TrackModelPtr->Controller)
	{
		return;
	}

	FDopeSheetController* Controller = SectionModelPtr->TrackModelPtr->Controller.Get();

	const FVector2D MousePos  = DragDropEvent.GetScreenSpacePosition();
	const double    DeltaTime = Controller->AbsoluteXCoordToTime(MousePos.X) - Controller->AbsoluteXCoordToTime(StartingScreenPos.X);

	double NewTime = InitialTime + DeltaTime;

	// Snap to the nearest frame by default; hold Shift for free (unsnapped) dragging.
	if (!DragDropEvent.IsShiftDown())
	{
		NewTime = Controller->SnapTimeToNearestFrame(NewTime);
	}

	// A handle cannot cross the opposite edge, or the section commits with a negative length.
	if (HandleType == EDopeSheetTrackSectionHandleType::Start)
	{
		NewTime = FMath::Min(NewTime, SectionModelPtr->EndTime);
		SectionModelPtr->StartTime = NewTime;
	}
	else
	{
		NewTime = FMath::Max(NewTime, SectionModelPtr->StartTime);
		SectionModelPtr->EndTime = NewTime;
	}

	DecoratorString = FString::Printf(TEXT("%.2f"), NewTime);

	if (HandleWidget.IsValid())
	{
		CursorDecoratorWindow->MoveWindowTo(HandleWidget.Pin()->GetCachedGeometry().AbsolutePosition - CursorDecoratorWindow->GetCachedGeometry().GetAbsoluteSize());
	}
}

TSharedRef<FDopeSheetSectionDragDrop_Resize> FDopeSheetSectionDragDrop_Resize::New(
	TSharedPtr<SDopeSheetTrackSection_SizeHandle> InHandleWidget,
	TSharedPtr<FDopeSheetSectionViewModel>&       InSectionModel,
	const FVector2D&                              CursorPosition,
	const EDopeSheetTrackSectionHandleType        InHandleType)
{
	TSharedRef<FDopeSheetSectionDragDrop_Resize> Operation = MakeShareable(new FDopeSheetSectionDragDrop_Resize);

	Operation->HandleWidget      = InHandleWidget;
	Operation->SectionModel      = InSectionModel;
	Operation->StartingScreenPos = CursorPosition;
	Operation->HandleType = InHandleType;

	Operation->InitialTime = (InHandleType == EDopeSheetTrackSectionHandleType::Start) ? InSectionModel->StartTime : InSectionModel->EndTime;

	Operation->Construct();
	
	InHandleWidget->bIsDragged = true;


	return Operation;
}


void SDopeSheetTrackSection_SizeHandle::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) 
{
	SetCursor(EMouseCursor::ResizeLeftRight);
	bIsHovered = true;
}

void SDopeSheetTrackSection_SizeHandle::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SetCursor(EMouseCursor::Default);
	bIsHovered = false;
}

FReply SDopeSheetTrackSection_SizeHandle::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		FVector2D ScreenCursorPos = MouseEvent.GetScreenSpacePosition();

		return FReply::Handled().BeginDragDrop(
			FDopeSheetSectionDragDrop_Resize::New(
				SharedThis(this),
				SectionModel,
				ScreenCursorPos,
				HandleType)).ReleaseMouseCapture();
	}
	//
	return FReply::Unhandled();
};

void SDopeSheetTrackSection_SizeHandle::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetSectionViewModel> InSectionModel, EDopeSheetTrackSectionHandleType InType)
{
	ResizeHandleBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.SequenceTrack.Section.ResizeHandle");
	ResizeHandleBrush_Hovered = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.SequenceTrack.Section.ResizeHandle.Hovered");

	HandleType   = InType;
	SectionModel = InSectionModel;

	ChildSlot
	[
		SNew(SImage)
		.RenderTransformPivot(FVector2D(0.5f, 0.5f))
		.RenderTransform_Lambda([this]() {
			const float BaseSize = (bIsHovered||bIsDragged) ? 2.f : 1.5f;
			return FSlateRenderTransform(FScale2D(HandleType == EDopeSheetTrackSectionHandleType::Start ? -BaseSize : BaseSize, 1.0f));
		})
		.DesiredSizeOverride(FVector2D(16.f))
		.OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent&) {
			return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
		})
		.Image_Lambda([this]() {
			return (bIsHovered||bIsDragged) ? ResizeHandleBrush_Hovered : ResizeHandleBrush;
		})
	];
};

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SDopeSheetTrackSection::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetTrackViewModel> InTrackModel, int SegmentIndex)
{
	SectionBodyBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.Section.Body");
	SectionBodyBrush_Hovered = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.Section.Body.Hovered");
	SectionBorderBrush = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.Section.Border");
	SectionBorderBrush_Selected = FMontageGraphEditorStyle::Get().GetBrush(
		"MontageGraph.Section.Border.Selected");


	SectionModel = InTrackModel->SectionModels[SegmentIndex];
	SequenceSectionColor = InTrackModel->ObjPtr ? InTrackModel->ObjPtr->GetSectionColor() : FLinearColor::White;

	SetCursor(EMouseCursor::GrabHand);
	ChildSlot
	[
		SNew(SBorder)
		.Padding(0)
		.BorderImage_Lambda([this] {
			const bool bIsSelected = SectionModel->IsSelected();
			return (bIsSelected) ? SectionBorderBrush_Selected : SectionBorderBrush;
		})
		.BorderBackgroundColor_Lambda([this] {
			const bool bIsSelected = SectionModel->IsSelected();
			return (bIsSelected) ? FColor::White : SequenceSectionColor;
		})
		[
			SNew(SOverlay)
			
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SImage)
				.ColorAndOpacity_Lambda([this]() {
					if (SectionModel && SectionModel->TrackModelPtr && SectionModel->TrackModelPtr->Controller)
					{
						const float PlayHead = SectionModel->TrackModelPtr->Controller->GetPlayHeadTime();
						if (PlayHead >= SectionModel->StartTime && PlayHead <= SectionModel->EndTime)
						{
							return FMath::Lerp(SequenceSectionColor, FLinearColor::White, 0.25f);
						}
					}
					return SequenceSectionColor;
				})
				.Image_Lambda([this]() {
					return bIsHovered
							   ? SectionBodyBrush_Hovered
							   : SectionBodyBrush;
				})
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Fill)
				[
					SNew(SDopeSheetTrackSection_SizeHandle, SectionModel, EDopeSheetTrackSectionHandleType::Start)
				]
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Fill)
				[
					SNew(SDopeSheetTrackSection_SizeHandle,SectionModel, EDopeSheetTrackSectionHandleType::End)
				]
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SDopeSheetTrackSection ::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	bIsHovered = true;
};

void SDopeSheetTrackSection ::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	bIsHovered = false;
};


FVector2D SDopeSheetTrackSection::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return GetCachedGeometry().Size;
}

#undef LOCTEXT_NAMESPACE

