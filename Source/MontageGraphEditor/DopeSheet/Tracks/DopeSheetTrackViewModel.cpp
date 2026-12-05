// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "DopeSheetTrackViewModel.h"

#include "DopeSheetTrackBase.h"
#include "IDopeSheetTrack.h"
#include "DopeSheet/DopeSheetController.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"

FDopeSheetSectionViewModel::FDopeSheetSectionViewModel(UDopeSheetTrackSegment* InSection, FDopeSheetTrackViewModel*  InTrackModel)
{
	Section = InSection;
	TrackModelPtr = InTrackModel;
	StartTime = InSection->StartTime;
	EndTime = InSection->EndTime;
}

bool FDopeSheetSectionViewModel::IsSelected()
{
	for (auto SharedSection : TrackModelPtr->Controller->SelectedSections)
	{
		if (SharedSection.Get() == this)
		{
			return true;
		}
	}
	return false;
}

void FDopeSheetSectionViewModel::CommitTimeRange()
{
	// Modifying the owning track as well as the segment makes the track's PostEditUndo fire on undo,
	// which rebuilds the dope sheet from the restored times and re-queues the bake.
	UDopeSheetTrackBase* Track = TrackModelPtr ? TrackModelPtr->ObjPtr : nullptr;
	if (Track)
	{
		Track->Modify();
	}

	Section->Modify();
	Section->StartTime = StartTime;
	Section->EndTime = EndTime;

	// A resize used to notify nobody at all: the window moved on screen and the bake never heard.
	if (Track)
	{
		Track->NotifyTrackPropertiesChanged();
	}
}

FDopeSheetTrackViewModel::FDopeSheetTrackViewModel(UDopeSheetTrackBase* InObjPtr,
	TSharedPtr<FDopeSheetController>                                    InController)
	: ObjPtr(InObjPtr), Controller(InController)
{

	if (IsValid(InObjPtr))
	{

		//Create View Models
		for (int SegmentIndex = 0; SegmentIndex < InObjPtr->Segments.Num(); SegmentIndex++)
		{
			auto Section = InObjPtr->Segments[SegmentIndex];
			if (Section == nullptr)
			{
				continue;
			}

			SectionModels.Add(MakeShared<FDopeSheetSectionViewModel>(Section, this));
		}
	}

}


FDopeSheetTrackViewModel::~FDopeSheetTrackViewModel()
{
}

TSharedRef<SWidget> FDopeSheetTrackViewModel::MakeTrackTimelineWidget()
{
	if (!IsValid(ObjPtr))
	{
		return SNullWidget::NullWidget;
	}

	// Visibility lives on the OUTER box, not on the border.  With it on the border, a collapsed
	// sub-track's border went away but the box's MinDesiredHeight still reserved a full row of
	// blank space -- so the timeline pane grew a phantom row the outliner and the cell grid did
	// not have, and the two panes drifted by exactly one row height per collapsed track.
	//
	// Heights are bound rather than captured because the controller relays out rows (a track
	// resize, an expand/collapse, a new separator) without rebuilding these widgets.
	return SNew(SBox)
		.MinDesiredHeight_Lambda([this] { return FOptionalSize(GetRowHeight()); })
		.MaxDesiredHeight_Lambda([this] { return FOptionalSize(GetRowHeight()); })
		.Visibility_Lambda([this] { return IsVisible() ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SVerticalBox)

			// Group divider. Zero-height when this row does not start a group, which costs one
			// empty slot and keeps both panes on the same arithmetic.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride_Lambda([this] { return FOptionalSize(GetSeparatorAbove()); })
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("WhiteBrush"))
					.ColorAndOpacity_Lambda([this] { return FSlateColor(GetSeparatorColor()); })
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SBorder)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(ObjPtr->GetTrackColor().Desaturate(.75f))
				.Padding(0)
				[
					ObjPtr->MakeTrackTimelineWidget(SharedThis(this))
				]
			]
		];
}

void FDopeSheetTrackViewModel::DeleteSection(int32 SegmentIndex)
{
	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "RemoveDopeSheetSection_Transaction",
	                                               "Remove Timeline section"));

	if (ObjPtr->Segments.IsValidIndex(SegmentIndex))
	{
		if (ObjPtr->Segments[SegmentIndex])
		{
			// No MarkAsGarbage: the undo puts this segment back, and a garbage-flagged object in
			// Segments is a crash waiting for the next GC.  The transaction buffer keeps it alive.
			ObjPtr->Modify();
			ObjPtr->Segments.RemoveAt(SegmentIndex);
			ObjPtr->NotifyTrackPropertiesChanged();
		}
	}
}

void FDopeSheetTrackViewModel::ShiftSection(int32 SegmentIndex, double MoveTimeDelta)
{
	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "MoveDopeSheetSection_Transaction",
	                                               "Move Timeline section"));

	if (!ObjPtr->Segments.IsValidIndex(SegmentIndex))
	{
		return;
	}

	// Modifying the track as well as the segment makes its PostEditUndo fire on undo, which rebuilds
	// the dope sheet and re-queues the bake.
	ObjPtr->Modify();

	if (auto Section = ObjPtr->Segments[SegmentIndex])
	{
		Section->Modify();
		Section->StartTime += MoveTimeDelta;
		Section->EndTime += MoveTimeDelta;
	}

	ObjPtr->NotifyTrackPropertiesChanged();
}

float FDopeSheetTrackViewModel::GetTrackHeight()
{
	return ObjPtr ? ObjPtr->GetTrackHeight() : 32.f;
}

float FDopeSheetTrackViewModel::GetSeparatorAbove() const
{
	if (Controller.IsValid())
	{
		if (const FDopeSheetRow* Row = Controller->FindRow(ObjPtr))
		{
			return Row->Separator;
		}
	}
	return 0.f;
}

float FDopeSheetTrackViewModel::GetRowHeight() const
{
	if (Controller.IsValid())
	{
		if (const FDopeSheetRow* Row = Controller->FindRow(ObjPtr))
		{
			return Row->TotalHeight();
		}
	}
	return ObjPtr ? ObjPtr->GetTrackHeight() : 32.f;
}

FLinearColor FDopeSheetTrackViewModel::GetSeparatorColor() const
{
	return ObjPtr ? ObjPtr->SeparatorColor : FLinearColor(0.1f, 0.1f, 0.1f, 1.0f);
}

bool FDopeSheetTrackViewModel::IsVisible()
{
	return Controller->VisibleTracks.Contains(ObjPtr);
}

FLinearColor FDopeSheetTrackViewModel::GetTrackColor()
{
	if (ObjPtr)
	{
		return ObjPtr->GetTrackColor();
	}
	return FLinearColor::White;
}

void FDopeSheetTrackViewModel::DroppedAssetsOnTrack(TArray<FAssetData> Array)
{
}
