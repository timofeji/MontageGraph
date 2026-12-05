// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "DopeSheetController.h"

#include "MontageGraphEditorStyle.h"
#include "ToolContextInterfaces.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Tracks/IDopeSheetTrackContainer.h"
#include "Tracks/SDopeSheetTrackTimeline.h"

#if WITH_EDITOR

void FDopeSheetController::ForceUpdate()
{
	EDopeSheetFlags PreUpdateFlags = DirtyFlags;

	if (EnumHasAnyFlags(DirtyFlags, EDopeSheetFlags::VLayoutChanged | EDopeSheetFlags::RebuildTracks))
	{
		RebuildRows();
	}

	OnUpdate.Broadcast(DirtyFlags);

	// Flags are consumed synchronously by the OnUpdate handlers above, so clear them immediately.
	// (Previously deferred via SetTimerForNextTick with a raw `this` capture, which could fire
	// after the controller was destroyed.)
	DirtyFlags = EDopeSheetFlags::None;
}

// -----------------------------------------------------------------------------------------------
//  Row layout
//
//  One prefix-summed list of rows, read by the outliner, the timeline, the cell painter and every
//  hit test.  Heights are summed rather than assumed, which is what lets a row be any height and
//  lets a divider sit between two of them.
// -----------------------------------------------------------------------------------------------

void FDopeSheetController::RebuildRows()
{
	Rows.Reset(VisibleTracks.Num());
	TotalRowHeight = 0.f;

	// A sub-track takes its ROOT's group, so expanding a track never puts a divider between it and
	// its own child -- only a real collection or node boundary does.
	TMap<const UDopeSheetTrackBase*, const UDopeSheetTrackBase*> TrackToRoot;
	for (const FDopeSheetTrackViewModelRef& RootModel : RootTracks)
	{
		const UDopeSheetTrackBase* Root = RootModel->ObjPtr;
		if (!Root) { continue; }

		TrackToRoot.Add(Root, Root);
		for (const FDopeSheetTrackViewModelRef& ChildModel : RootModel->Children)
		{
			if (ChildModel->ObjPtr)
			{
				TrackToRoot.Add(ChildModel->ObjPtr, Root);
			}
		}
	}

	for (UDopeSheetTrackBase* Track : VisibleTracks)
	{
		if (!Track) { continue; }

		FDopeSheetRow& Row = Rows.AddDefaulted_GetRef();
		Row.Track  = Track;
		Row.Height = Track->GetTrackHeight();

		const UDopeSheetTrackBase* const* FoundRoot = TrackToRoot.Find(Track);
		const UDopeSheetTrackBase*        GroupRoot = FoundRoot ? *FoundRoot : Track;
		Row.GroupOuter = GroupRoot->GetOuter();
		Row.GroupName  = GroupRoot->CollectionName;

		// The first row has nothing above it to be separated from.
		if (Rows.Num() > 1)
		{
			const FDopeSheetRow& Previous = Rows[Rows.Num() - 2];
			if (Track->SeparatorAbove < 0.f)
			{
				const bool bNewGroup = Previous.GroupOuter != Row.GroupOuter
					|| Previous.GroupName != Row.GroupName;
				Row.Separator = bNewGroup ? 4.f : 0.f;
			}
			else
			{
				Row.Separator = Track->SeparatorAbove;
			}

			Row.OffsetY = Previous.OffsetY + Previous.TotalHeight();
		}

		TotalRowHeight = Row.OffsetY + Row.TotalHeight();
	}
}

int32 FDopeSheetController::RowAtLocalY(const float LocalY) const
{
	// A Y inside a separator falls through to the row beneath it, so a click on a divider still
	// targets a row.  Matches the behaviour of the accumulate-until-past loops this replaced.
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		if (LocalY < Rows[i].Bottom())
		{
			return i;
		}
	}
	return INDEX_NONE;
}

const FDopeSheetRow* FDopeSheetController::FindRow(const UDopeSheetTrackBase* Track) const
{
	return Rows.FindByPredicate([Track](const FDopeSheetRow& Row) { return Row.Track == Track; });
}

float FDopeSheetController::RowTop(const int32 Row) const
{
	return Rows.IsValidIndex(Row) ? Rows[Row].ContentTop() : 0.f;
}

float FDopeSheetController::RowBottom(const int32 Row) const
{
	return Rows.IsValidIndex(Row) ? Rows[Row].Bottom() : 0.f;
}

double FDopeSheetController::PixelsToItemOffset(const double Pixels) const
{
	if (Rows.IsEmpty())
	{
		return 0.0;
	}

	const double Y = FMath::Clamp(Pixels, 0.0, static_cast<double>(TotalRowHeight));
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		const double Height = Rows[i].TotalHeight();
		if (Height <= 0.0)
		{
			continue;
		}

		const double Top = Rows[i].OffsetY;
		if (Y < Top + Height)
		{
			return static_cast<double>(i) + (Y - Top) / Height;
		}
	}
	return static_cast<double>(Rows.Num());
}

double FDopeSheetController::ItemOffsetToPixels(const double ItemOffset) const
{
	if (Rows.IsEmpty())
	{
		return 0.0;
	}

	const int32  Index = FMath::Clamp(static_cast<int32>(FMath::FloorToDouble(ItemOffset)), 0, Rows.Num() - 1);
	const double Frac  = FMath::Clamp(ItemOffset - static_cast<double>(Index), 0.0, 1.0);

	return Rows[Index].OffsetY + Frac * Rows[Index].TotalHeight();
}

void FDopeSheetController::AddDirtyFlags(EDopeSheetFlags NewFlags)
{
	DirtyFlags |= (NewFlags | EDopeSheetFlags::Stale);
}

void FDopeSheetController::FlushStale()
{
	// Tick-time entry point for cache rebuilds — never call this from the paint path.
	if (DirtyFlags != EDopeSheetFlags::None)
	{
		ForceUpdate();
	}
}

void FDopeSheetController::SetTracksSource(TArray<UDopeSheetTrackBase*>& TrackSrc, UObject* TracksOuter)
{
	RootTracks.Reset(TrackSrc.Num());
	VisibleTracks.Reset(TrackSrc.Num());

	ClearSelection();

	TracksOwner = TracksOuter;
	Tracks      = &TrackSrc;

	// Register any new collection names as visible by default
	for (UDopeSheetTrackBase* Track : TrackSrc)
	{
		if (Track && Track->CollectionName != NAME_None && !CollectionVisibility.Contains(Track->CollectionName))
		{
			CollectionVisibility.Add(Track->CollectionName, true);
		}
	}

	TSharedPtr<FDopeSheetController> ThisController = SharedThis(this);

	for (UDopeSheetTrackBase* Track : TrackSrc)
	{
		if (!Track) { continue; }
		if (!IsCollectionVisible(Track->CollectionName)) { continue; }

		FDopeSheetTrackViewModelRef NewTrackModel = MakeShared<FDopeSheetTrackViewModel>(Track, ThisController);
		RootTracks.Add(NewTrackModel);
		VisibleTracks.Add(Track);

		for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
		{
			FDopeSheetTrackViewModelRef NewSubTrackModel = MakeShared<FDopeSheetTrackViewModel>(
				SubTrack, ThisController);
			NewTrackModel->Children.Add(NewSubTrackModel);
			NewSubTrackModel->ParentPtr = Track;
		}
	}

	AddDirtyFlags(EDopeSheetFlags::RebuildTracks);
	ForceUpdate();
}

TSet<FName> FDopeSheetController::GetAllCollectionNames() const
{
	TSet<FName> Names;
	if (Tracks)
	{
		for (UDopeSheetTrackBase* Track : *Tracks)
		{
			if (Track && Track->CollectionName != NAME_None)
			{
				Names.Add(Track->CollectionName);
			}
		}
	}
	return Names;
}

bool FDopeSheetController::IsCollectionVisible(FName InCollectionName) const
{
	if (InCollectionName == NAME_None) { return true; }
	const bool* bVisible = CollectionVisibility.Find(InCollectionName);
	return bVisible == nullptr || *bVisible;
}

void FDopeSheetController::MoveTracksToCollection(const TArray<UDopeSheetTrackBase*>& InTracks, FName NewCollection)
{
	// Register the collection as visible before modifying tracks so SetTracksSource
	// won't overwrite it with a default later.
	if (NewCollection != NAME_None && !CollectionVisibility.Contains(NewCollection))
	{
		CollectionVisibility.Add(NewCollection, true);
	}

	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "MoveToCollection_Transaction", "Move Tracks to Collection"), !GIsTransacting);
	for (UDopeSheetTrackBase* Track : InTracks)
	{
		if (Track)
		{
			// Modify BEFORE the write, or the undo snapshot records the new collection as the old one.
			Track->Modify();
			Track->CollectionName = NewCollection;
		}
	}

	if (Tracks)
	{
		SetTracksSource(*Tracks, TracksOwner);
	}
}

void FDopeSheetController::SetCollectionVisibility(FName InCollectionName, bool bVisible)
{
	CollectionVisibility.FindOrAdd(InCollectionName) = bVisible;

	if (!Tracks) { return; }

	// Rebuild root/visible tracks respecting new visibility
	RootTracks.Reset();
	VisibleTracks.Reset();
	ClearSelection();

	TSharedPtr<FDopeSheetController> ThisController = SharedThis(this);
	for (UDopeSheetTrackBase* Track : *Tracks)
	{
		if (!Track) { continue; }
		if (!IsCollectionVisible(Track->CollectionName)) { continue; }

		FDopeSheetTrackViewModelRef NewTrackModel = MakeShared<FDopeSheetTrackViewModel>(Track, ThisController);
		RootTracks.Add(NewTrackModel);
		VisibleTracks.Add(Track);

		for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
		{
			FDopeSheetTrackViewModelRef NewSubTrackModel = MakeShared<FDopeSheetTrackViewModel>(SubTrack, ThisController);
			NewTrackModel->Children.Add(NewSubTrackModel);
			NewSubTrackModel->ParentPtr = Track;
		}
	}

	AddDirtyFlags(EDopeSheetFlags::RebuildTracks);
	ForceUpdate();
}

void FDopeSheetController::OnTrackExpanded(TSharedRef<FDopeSheetTrackViewModel> ExpandedTrackModel, bool bExpanded)
{
	if (ExpandedTrackModel->ObjPtr)
	{
		ExpandedTrackModel->ObjPtr->bIsExpanded = bExpanded;

		int ParentIndex = VisibleTracks.IndexOfByKey(ExpandedTrackModel->ObjPtr);
		for (auto Child : ExpandedTrackModel->Children)
		{
			if (bExpanded)
			{
				VisibleTracks.Insert(Child->ObjPtr, ++ParentIndex);
			}
			else if (VisibleTracks.Contains(Child->ObjPtr))
			{
				VisibleTracks.Remove(Child->ObjPtr);
			}
		}
	}

	AddDirtyFlags(EDopeSheetFlags::VLayoutChanged);
	ForceUpdate();
}

void FDopeSheetController::AddViewSection(FDopeSheetViewSection NewSection)
{
	TotalNumberOfFrames += NewSection.NumOfFrames;
	ViewSections.Add(NewSection);
	bViewCacheDirty = true;
}

void FDopeSheetController::Reset(bool bMarkDirty)
{
	ViewSections.Reset(1);
	TotalNumberOfFrames = 0;
	bViewCacheDirty     = true;

	if (bMarkDirty)
	{
		AddDirtyFlags(EDopeSheetFlags::All);
	}
}

void FDopeSheetController::ZoomInView(float Delta, float Center)
{
	const float DeltaStartTime = (ViewStartTime - Center) * Delta;
	const float DeltaEndTime   = (ViewEndTime - Center) * Delta;

	SetViewRange(ViewStartTime + DeltaStartTime, ViewEndTime + DeltaEndTime);
}

void FDopeSheetController::ScrollView(float MoveDelta)
{
	SetViewRange(ViewStartTime + MoveDelta, ViewEndTime + MoveDelta);
}

void FDopeSheetController::SetViewRange(double NewStartTime, double NewEndTime)
{
	// A zero or inverted range would divide by zero in every time-to-pixel conversion.
	constexpr double MinViewLength = 1.e-3;
	if (NewEndTime - NewStartTime < MinViewLength)
	{
		NewEndTime = NewStartTime + MinViewLength;
	}

	ViewStartTime = NewStartTime;
	ViewEndTime   = NewEndTime;

	ViewTimeLength  = NewEndTime - NewStartTime;
	bViewCacheDirty = true;

	AddDirtyFlags(EDopeSheetFlags::HViewChanged);
	ForceUpdate();
}

void FDopeSheetController::FrameViewRange()
{
	const float EndTime = ViewSections.IsEmpty() ? 1 : ViewSections.Last().EndTime;
	SetViewRange(0.f, EndTime);
}

double FDopeSheetController::AbsoluteXCoordToTime(double X) const
{
	// X comes in as a screen-space (absolute) coordinate, so we must divide by the
	// absolute (DPI-scaled) size to stay in the same space. Using the local size here
	// would make dragging drift by the application's DPI scale factor.
	if (CachedGeometry.GetAbsoluteSize().X <= 0.f)
	{
		return ViewStartTime;
	}
	return (((X - CachedGeometry.GetAbsolutePosition().X) / CachedGeometry.GetAbsoluteSize().X) * ViewTimeLength) + ViewStartTime;
}

double FDopeSheetController::SnapTimeToNearestFrame(double InTime) const
{
	for (const FDopeSheetViewSection& Section : ViewSections)
	{
		const double SectionDuration = Section.EndTime - Section.StartTime;
		const bool   bIsLastSection  = (&Section == &ViewSections.Last());

		if (InTime <= Section.EndTime || bIsLastSection)
		{
			if (Section.NumOfFrames > 0 && SectionDuration > KINDA_SMALL_NUMBER)
			{
				const double FrameDuration = SectionDuration / Section.NumOfFrames;
				const double FrameIndex    = FMath::RoundToDouble((InTime - Section.StartTime) / FrameDuration);
				return Section.StartTime + FrameIndex * FrameDuration;
			}
			return InTime;
		}
	}
	return InTime;
}

double FDopeSheetController::TimeToXOffset(const double InTime, const FGeometry& AllottedGeometry) const
{
	if (ViewTimeLength <= 0.f)
	{
		return 0.0;
	}
	return AllottedGeometry.GetLocalSize().X * ((InTime - ViewStartTime) / ViewTimeLength);
}

double FDopeSheetController::ConvertXCoordToTime(const double XCoord, const FGeometry& AllottedGeometry) const
{
	if (AllottedGeometry.GetLocalSize().X <= 0.f)
	{
		return ViewStartTime;
	}
	return ((XCoord / AllottedGeometry.GetLocalSize().X) * ViewTimeLength) + ViewStartTime;
}

void FDopeSheetController::UpdateViewForGeometry(const FGeometry& AllottedGeometry)
{
	//Prevent Render thread from using stale cache

	if (ViewSections.IsEmpty() || ViewTimeLength <= 0.f)
	{
		return;
	}

	// Runs every tick; only rebuild when the geometry, the view range or the sections moved.
	const float SliderHeight = TimeSliderHeight.Get();
	if (!bViewCacheDirty
		&& AllottedGeometry == CachedGeometry
		&& SliderHeight == CachedTimeSliderHeight
		&& CachedSectionCellWidths.Num() == ViewSections.Num())
	{
		return;
	}

	CachedGeometry         = AllottedGeometry;
	CachedTimeSliderHeight = SliderHeight;
	bViewCacheDirty        = false;

	//Cachce Frame Widths for each ViewSection
	CachedSectionCellWidths.Reset(ViewSections.Num());
	for (const FDopeSheetViewSection& ViewSection : ViewSections)
	{
		const float SectionDuration = ViewSection.EndTime - ViewSection.StartTime;
		const float SectionFraction = SectionDuration / ViewTimeLength;
		const float AllotedWidth    = (CachedGeometry.Size.X * SectionFraction);
		const float FrameWidth      = AllotedWidth / FMath::Max(1, ViewSection.NumOfFrames);

		CachedSectionCellWidths.Add(FrameWidth);
	}

	//
	FDopeSheetViewSection FirstCellSection = ViewSections[0];
	FDopeSheetViewSection LastCellSection  = ViewSections.Last();

	const double ViewLeftBound  = TimeToXOffset(FirstCellSection.StartTime, CachedGeometry);
	const double ViewRightBound = TimeToXOffset(LastCellSection.EndTime, CachedGeometry);

	EditableRect = FSlateRect(ViewLeftBound, SliderHeight, ViewRightBound,
		CachedGeometry.Size.Y - SliderHeight);
}

bool FDopeSheetController::CanDraw()
{
	if (ViewSections.Num() != CachedSectionCellWidths.Num()) { return false; }

	if (EnumHasAnyFlags(DirtyFlags, EDopeSheetFlags::Stale))
	{
		// Stale flags are flushed from the host widget's Tick via FlushStale — the paint path
		// just skips drawing until then.
		return false;
	}
	return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
/// Timeline/PlayHead Time
/////////////////////////////////////////////////////////////////////////////////////////
void FDopeSheetController::SetPlayHeadTime(float NewTime, bool bBroadcastChange)
{
	PlayHeadTime = NewTime;
	if (bBroadcastChange)
	{
		OnTimeChanged.Broadcast(PlayHeadTime);
	}
}

void FDopeSheetController::ClampPlayHeadToPlaybackRange()
{
	const float Clamped = static_cast<float>(FMath::Clamp<double>(PlayHeadTime, GetPlaybackStartTime(), GetPlaybackEndTime()));
	if (Clamped != PlayHeadTime)
	{
		SetPlayHeadTime(Clamped, true);
	}
}

double FDopeSheetController::GetPlaybackStartTime() const
{
	return ViewSections.IsEmpty() ? 0.0 : ViewSections[0].StartTime;
}

double FDopeSheetController::GetPlaybackEndTime() const
{
	return ViewSections.IsEmpty() ? 0.0 : ViewSections.Last().EndTime;
}

/////////////////////////////////////////////////////////////////////////////////////////
/// Playback
/////////////////////////////////////////////////////////////////////////////////////////
void FDopeSheetController::Pause()
{
	PlaybackMode = EPlaybackMode::Stopped;
}

void FDopeSheetController::TogglePlayback()
{
	if (IsPlaying())
	{
		Pause();
	}
	else
	{
		PlayForward();
	}
}

void FDopeSheetController::PlayForward()
{
	if (PlaybackMode == EPlaybackMode::PlayingForward)
	{
		Pause();
		return;
	}

	if (GetPlaybackEndTime() - GetPlaybackStartTime() <= UE_KINDA_SMALL_NUMBER)
	{
		return;
	}

	// From rest at the end, start over rather than stopping again on the next tick.  Turning a reverse play
	// around keeps its place.
	if (PlaybackMode == EPlaybackMode::Stopped && PlayHeadTime >= GetPlaybackEndTime() - UE_KINDA_SMALL_NUMBER)
	{
		SetPlayHeadTime(static_cast<float>(GetPlaybackStartTime()), true);
	}

	PlaybackMode = EPlaybackMode::PlayingForward;
}

void FDopeSheetController::PlayReverse()
{
	if (PlaybackMode == EPlaybackMode::PlayingReverse)
	{
		Pause();
		return;
	}

	if (GetPlaybackEndTime() - GetPlaybackStartTime() <= UE_KINDA_SMALL_NUMBER)
	{
		return;
	}

	if (PlaybackMode == EPlaybackMode::Stopped && PlayHeadTime <= GetPlaybackStartTime() + UE_KINDA_SMALL_NUMBER)
	{
		SetPlayHeadTime(static_cast<float>(GetPlaybackEndTime()), true);
	}

	PlaybackMode = EPlaybackMode::PlayingReverse;
}

void FDopeSheetController::TickPlayback(float DeltaSeconds)
{
	if (!IsPlaying())
	{
		return;
	}

	const double Start  = GetPlaybackStartTime();
	const double End    = GetPlaybackEndTime();
	const double Length = End - Start;
	if (Length <= UE_KINDA_SMALL_NUMBER)
	{
		Pause();
		return;
	}

	const bool bReverse = PlaybackMode == EPlaybackMode::PlayingReverse;
	double     NewTime  = PlayHeadTime + (bReverse ? -DeltaSeconds : DeltaSeconds);
	bool       bRanOut  = false;

	if (NewTime > End || NewTime < Start)
	{
		if (bLoopingPlayback)
		{
			// Wrap the overshoot instead of snapping to the boundary, so a loop keeps its pace.
			NewTime = Start + FMath::Fmod(NewTime - Start, Length);
			if (NewTime < Start)
			{
				NewTime += Length;
			}
		}
		else
		{
			NewTime = bReverse ? Start : End;
			bRanOut = true;
		}
	}

	SetPlayHeadTime(static_cast<float>(NewTime), true);

	// After the final move, so listeners still see this frame as played.
	if (bRanOut)
	{
		Pause();
	}
}

void FDopeSheetController::BeginScrub()
{
	PlaybackModeBeforeScrub = PlaybackMode;
	Pause();
}

void FDopeSheetController::EndScrub()
{
	if (PlaybackModeBeforeScrub != EPlaybackMode::Stopped)
	{
		PlaybackMode = PlaybackModeBeforeScrub;
	}
	PlaybackModeBeforeScrub = EPlaybackMode::Stopped;
}

namespace
{
	/** Frame boundaries closer than this are one boundary. */
	constexpr double FrameBoundaryTolerance = 1e-4;
}

void FDopeSheetController::StepFrame(int32 FrameDelta)
{
	Pause();

	if (FrameDelta == 0)
	{
		return;
	}

	// Every frame boundary the view sections cover, in time order.  Stepping walks this rather than the
	// section under the playhead, which could never leave that section: its last step landed on the boundary
	// it shares with the next one, and that boundary resolved to the same section again.
	TArray<double> FrameTimes;
	for (const FDopeSheetViewSection& Section : ViewSections)
	{
		const double Duration = Section.EndTime - Section.StartTime;
		if (Section.NumOfFrames <= 0 || Duration <= UE_KINDA_SMALL_NUMBER)
		{
			continue;
		}

		const double FrameDuration = Duration / Section.NumOfFrames;
		for (int32 Frame = 0; Frame <= Section.NumOfFrames; ++Frame)
		{
			FrameTimes.Add(Section.StartTime + Frame * FrameDuration);
		}
	}

	if (FrameTimes.IsEmpty())
	{
		return;
	}

	// Adjacent sections share a boundary and side-by-side nodes overlap; either way, one step is one frame.
	FrameTimes.Sort();
	TArray<double> Boundaries;
	Boundaries.Reserve(FrameTimes.Num());
	for (const double Time : FrameTimes)
	{
		if (Boundaries.IsEmpty() || Time - Boundaries.Last() > FrameBoundaryTolerance)
		{
			Boundaries.Add(Time);
		}
	}

	int32 Index;
	if (FrameDelta > 0)
	{
		// The first boundary strictly ahead is the first step.
		const int32 Next = Boundaries.IndexOfByPredicate([this](const double Time)
		{
			return Time > PlayHeadTime + FrameBoundaryTolerance;
		});
		Index = Next == INDEX_NONE ? Boundaries.Num() - 1 : Next + FrameDelta - 1;
	}
	else
	{
		int32 Previous = INDEX_NONE;
		for (int32 Candidate = Boundaries.Num() - 1; Candidate >= 0; --Candidate)
		{
			if (Boundaries[Candidate] < PlayHeadTime - FrameBoundaryTolerance)
			{
				Previous = Candidate;
				break;
			}
		}
		Index = Previous == INDEX_NONE ? 0 : Previous + FrameDelta + 1;
	}

	SetPlayHeadTime(static_cast<float>(Boundaries[FMath::Clamp(Index, 0, Boundaries.Num() - 1)]), true);
}

void FDopeSheetController::GoToStart()
{
	Pause();
	SetPlayHeadTime(static_cast<float>(GetPlaybackStartTime()), true);
}

void FDopeSheetController::GoToEnd()
{
	Pause();
	SetPlayHeadTime(static_cast<float>(GetPlaybackEndTime()), true);
}
#endif
