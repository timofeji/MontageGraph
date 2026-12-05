// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class UDopeSheetTrackSegment;
class FDopeSheetController;
class UDopeSheetTrackBase;


typedef TSharedRef<class FDopeSheetTrackViewModel> FDopeSheetTrackViewModelRef;
class MONTAGEGRAPHEDITOR_API FDopeSheetSectionViewModel  : public TSharedFromThis<FDopeSheetSectionViewModel>
{
public:
	double StartTime;
	double EndTime;

	UDopeSheetTrackSegment* Section;
	FDopeSheetTrackViewModel* TrackModelPtr;


	FDopeSheetSectionViewModel()
	{
	}

	FDopeSheetSectionViewModel(float InStartTime, float InEndTime)
		: StartTime(InStartTime), EndTime(InEndTime)
	{
	}

	FDopeSheetSectionViewModel(UDopeSheetTrackSegment* InSection, FDopeSheetTrackViewModel* TrackModel);
	
	double GetTimeLength() const { return EndTime - StartTime; }
	
	bool IsSelected();
	void CommitTimeRange();
};


class MONTAGEGRAPHEDITOR_API FDopeSheetTrackViewModel : public TSharedFromThis<FDopeSheetTrackViewModel>
{
public:
	UDopeSheetTrackBase*             ObjPtr;
	UDopeSheetTrackBase*             ParentPtr = nullptr;
	TSharedPtr<FDopeSheetController> Controller;

	TArray<TSharedPtr<FDopeSheetSectionViewModel>> SectionModels;

	FDopeSheetTrackViewModel(UDopeSheetTrackBase* InObjPtr, TSharedPtr<FDopeSheetController> InController);

	virtual ~FDopeSheetTrackViewModel();

	TSharedRef<SWidget> MakeTrackTimelineWidget();
	
	
	void DeleteSection(int32 SegmentIndex);
	void ShiftSection(int32 SegmentIndex, double MoveTimeDelta);

	float GetTrackHeight();

	/** Divider thickness laid out above this row by the controller (0 when there is none). */
	float GetSeparatorAbove() const;

	/** Separator + content height: what the row actually occupies in either pane. */
	float GetRowHeight() const;

	FLinearColor GetSeparatorColor() const;

	bool IsVisible();
	
	FLinearColor GetTrackColor();

	TArray<FDopeSheetTrackViewModelRef> Children;

	/** Time offset (in seconds) applied when laying out this track in horizontal comparison mode. */
	double DisplayTimeOffset = 0.0;

	/** The timeline row widget currently displaying this track (registered by the row's Construct).
	 *  Used to dispatch context menus with virtual overrides intact. */
	TWeakPtr<class SDopeSheetTrackTimeline> TimelineWidgetPtr;

	virtual void DroppedAssetsOnTrack(TArray<FAssetData> Array);
};
