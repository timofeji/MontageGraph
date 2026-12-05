// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "ITransportControl.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "Tracks/DopeSheetTrackViewModel.h"

#if WITH_EDITOR
struct FDopeSheetViewSection
{
	int   NumOfFrames = 60;
	float StartTime   = 0.f;
	float EndTime     = 1.f;

	FDopeSheetViewSection(int InFrameRate, float InStart, float InEnd) :
		NumOfFrames(InFrameRate),
		StartTime(InStart),
		EndTime(InEnd)
	{
	}
};

enum class EDopeSheetSelectionFlags : uint8
{
	None = 0,

	/** We're currently selecting(Draw selection Box)*/
	Selecting = (1 << 0),

	/** We've commited our selection (Draw box around selected frames)*/
	RangeSelected = (1 << 1),

	/** If true, we don't snap our selection to the nearest cell*/
	BoxSelect = (1 << 2),
};

ENUM_CLASS_FLAGS(EDopeSheetSelectionFlags);


enum class EDopeSheetFlags : uint32
{
	None = 0,

	/** Can't draw/ Our Cache is Invalidated */
	Stale = (1 << 0),

	//////////////////////////////////////////////////
	// Horizontal viewport flags

	/** Width has changed. */
	HViewChanged = (1 << 1),

	VLayoutChanged = (1 << 2),

	/** We received a new tracks source*/
	RebuildTracks = (1 << 8),


	//////////////////////////////////////////////////
	AllHorizontal = HViewChanged,
	AllVertical   = RebuildTracks | VLayoutChanged,
	All           = AllHorizontal | AllVertical
};

ENUM_CLASS_FLAGS(EDopeSheetFlags);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnDopeSheetControllerUpdated, EDopeSheetFlags);

DECLARE_MULTICAST_DELEGATE_OneParam(FOnDopeSheetTimeChanged, float)
DECLARE_MULTICAST_DELEGATE_OneParam(FOnDopeSheetSectionSelected, TArray<UObject*>)

class UDopeSheetTrackSegment;
class UDopeSheetTrackBase;


/**
 * One laid-out row of the dope sheet.
 *
 * The outliner is an STreeView (scroll offset measured in ITEMS) and the timeline is an SScrollBox
 * (offset measured in PIXELS) -- two independent widget hierarchies that have to stay glued
 * together.  They used to be bridged by a hardcoded 32, i.e. "one item is 32 pixels", which is why
 * every track had to be exactly 32px tall and why a divider between two rows was impossible: the
 * moment one row differed, the two panes drifted apart as you scrolled.
 *
 * This struct is the single layout both panes, the cell painter and every hit test read.  Heights
 * are summed, never multiplied, so a row may be any height and may carry a separator above it.
 */
struct FDopeSheetRow
{
	UDopeSheetTrackBase* Track = nullptr;

	/** Pixels of divider drawn ABOVE this row.  Part of the row's total height. */
	float Separator = 0.f;

	/** The track's own content height. */
	float Height = 32.f;

	/** Prefix sum of every preceding row's total height.  This row owns
	 *  [OffsetY, OffsetY + Separator + Height). */
	float OffsetY = 0.f;

	/**
	 * The group this row belongs to.  A change between adjacent rows is what inserts the automatic
	 * divider.  A sub-track inherits its ROOT track's group, so a track never gets a divider
	 * separating it from its own child -- only the Sequences/gameplay boundary and, in a multi-node
	 * selection, the boundary between nodes.
	 */
	const UObject* GroupOuter = nullptr;
	FName          GroupName  = NAME_None;

	float TotalHeight() const { return Separator + Height; }

	/** Top of the track content, i.e. below the separator. */
	float ContentTop() const { return OffsetY + Separator; }

	float Bottom() const { return OffsetY + Separator + Height; }
};


/**
 * A section copied to the dope sheet clipboard. Stores a transient duplicate of the section plus
 * the class of the track it came from, so paste can target the matching track on another node.
 */
struct FDopeSheetCopiedSection
{
	/** Transient duplicate of the copied section, kept alive until the clipboard is overwritten. */
	TStrongObjectPtr<UDopeSheetTrackSegment> Template;

	/** Class of the source track; paste targets a track of this class on the current node. */
	UClass* SourceTrackClass = nullptr;
};


/**
 * One segment captured at the start of a marquee (group) move, with the times it had before the
 * drag began. The objects are held weakly because rebuilding a track's rows during the drag
 * recreates its section view models — the segments themselves survive, so they are what we key on.
 */
struct FDopeSheetGroupMoveEntry
{
	TWeakObjectPtr<UDopeSheetTrackBase>    Track;
	TWeakObjectPtr<UDopeSheetTrackSegment> Segment;

	double OriginalStartTime = 0.0;
	double OriginalEndTime   = 0.0;
};


class FDopeSheetController : public TSharedFromThis<FDopeSheetController>
{
public:

	float ViewStartTime  = 0.f;
	float ViewEndTime    = 1.f;
	float ViewTimeLength = 1.f;

	/** Height of the track-area viewport in pixels, pushed by the host widget each tick. Lets the
	 *  track area fill the viewport so empty space below the last row still receives input. */
	float ViewportHeight = 0.f;

	void UpdateViewForGeometry(const FGeometry& Geometry);

	bool CanDraw();
	bool CanUpdate();

	/** Flushes pending dirty flags (rebuilds caches and broadcasts OnUpdate). Call from a widget
	 *  Tick — never from the paint path. */
	void FlushStale();
	void AddTrackToSelected(UClass* Class);
	void RemoveTrack(FDopeSheetTrackViewModelRef TrackModelRef);
	void AddSubTrackToSelected(UClass* Class, FDopeSheetTrackViewModelRef TrackModel);

	/**
	 * Whether Dragged can move next to Target -- after it when bAfterTarget, before it otherwise.
	 *
	 * Only within one list, a node's root tracks or one track's sub-tracks, and never so that a structural
	 * track moves: the sequences track has to stay ahead of everything that decorates the montage it bakes.
	 * A drop that would leave the order as it is does not count as a move.
	 */
	bool CanMoveTracks(const TArray<UDopeSheetTrackBase*>& Dragged, const UDopeSheetTrackBase* Target, bool bAfterTarget) const;

	/** Moves Dragged next to Target as one undoable step and rebuilds the rows.  False when nothing moved. */
	bool MoveTracks(const TArray<UDopeSheetTrackBase*>& Dragged, UDopeSheetTrackBase* Target, bool bAfterTarget);

	/** The movable tracks among Candidates that share Anchor's list, in list order.  Empty when Anchor cannot move. */
	TArray<UDopeSheetTrackBase*> GetMovableSiblings(const UDopeSheetTrackBase* Anchor, const TArray<UDopeSheetTrackBase*>& Candidates) const;

	/** A track's index within its own list; INDEX_NONE when it is not in a list this controller shows. */
	int32 GetTrackListIndex(const UDopeSheetTrackBase* Track) const;
	
	void SelectSection(TSharedPtr<FDopeSheetSectionViewModel>& Section, bool bIsAdditive = false);

	/**
	 * Select a segment by its object, as a click on it would — for selection that starts outside the dope
	 * sheet (a collision volume clicked in the viewport).  False when no row of this node shows it.
	 */
	bool SelectSegment(const UDopeSheetTrackSegment* Segment);

	void DeleteSelection();

	//////////////////////////////////////////////////////
	/// Copy / Paste
	//////////////////////////////////////////////////////

	/** Copies the currently selected sections to the dope sheet clipboard. */
	void CopySelectedSections();

	/** Pastes clipboard sections onto the matching-class tracks of the currently displayed node(s). */
	void PasteSections();

	bool CanCopySections() const { return SelectedSections.Num() > 0; }
	bool CanPasteSections() const { return CopiedSections.Num() > 0; }

	//////////////////////////////////////////////////////
	/// Track hover tracking (used to target paste)
	//////////////////////////////////////////////////////

	/** Records the track whose timeline row the cursor is currently over. */
	void SetHoveredTrack(UDopeSheetTrackBase* Track) { HoveredTrack = Track; }

	/** Clears the hovered track, but only if it is still the one leaving (guards against reorder races). */
	void ClearHoveredTrack(UDopeSheetTrackBase* Track)
	{
		if (HoveredTrack.Get() == Track)
		{
			HoveredTrack = nullptr;
		}
	}

	//*Rectangle representing all the CellViews on the X-axis, and Tracks on the Y-axis*//
	FSlateRect EditableRect;

	TArray<const float> CachedSectionCellWidths;


	// This should be a plain float, not an attribute.
	TAttribute<float> TimeSliderHeight = 32.f;

	TArray<FDopeSheetViewSection> ViewSections;

	void AddViewSection(FDopeSheetViewSection NewSection);
	void Reset(bool bMarkDirty = false);


	/////////////////////////////////////////////////////////////////////////
	/// NAVIGATION
	/////////////////////////////////////////////////////////////////////////
	///
	///
	void OnKeyUp(const FGeometry& Geometry, const FKeyEvent& KeyEvent);
	void OnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);
	FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);
	FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, TSharedRef<SWidget> InWidget);
	FReply OnMouseButtonDown(const FGeometry&    MyGeometry, const FPointerEvent& MouseEvent,
	                         TSharedRef<SWidget> InWidget);

	/** Opens the context menu for the track row under the cursor (segment menu when a segment is
	 *  hit, track menu otherwise). Called on right-button release when no pan occurred. */
	void OpenContextMenuAt(const FVector2D& ScreenPos);

	bool bIsPanning     = false;
	bool bIsLMB_Pressed = false;
	bool bIsRMB_Pressed = false;
	bool bIsMMB_Pressed = false;

	/** Accumulated horizontal drag distance while a pan button is held; the pan engages (and the
	 *  context menu is suppressed) only once this crosses a small pixel threshold. */
	float PanDragDistance = 0.f;


	void ZoomInView(float Delta, float Center);
	void ScrollView(float MoveDelta);

	void SetViewRange(double NewStartTime, double NewEndTime);
	void FrameViewRange();

	double AbsoluteXCoordToTime(double XCoord) const;

	/** Snaps a time value to the nearest frame boundary of the containing view section. */
	double SnapTimeToNearestFrame(double InTime) const;

	double TimeToXOffset(const double InTime, const FGeometry& AllottedGeometry) const;
	double ConvertXCoordToTime(double XCoord, const FGeometry& AllottedGeometry) const;

	/////////////////////////////////////////////////////////////////////////
	/// PLAYBACK
	///
	/// The controller is the one owner of playback.  The transport, the ruler scrub and the keyboard all
	/// go through these, and the host poses its preview from GetPlayHeadTime() every tick -- nothing reads
	/// a time back out of the preview.
	/////////////////////////////////////////////////////////////////////////

	EPlaybackMode::Type GetPlaybackMode() const { return PlaybackMode; }
	bool                IsPlaying() const { return PlaybackMode != EPlaybackMode::Stopped; }

	/** Pause when playing; otherwise play forward. */
	void TogglePlayback();

	/** Transport forward button: pause when already playing forward, otherwise play forward.  Starting from
	 *  rest at the end of the range starts over from the top. */
	void PlayForward();

	/** Transport reverse button: the mirror of PlayForward. */
	void PlayReverse();

	void Pause();

	bool IsLooping() const { return bLoopingPlayback; }
	void ToggleLooping() { bLoopingPlayback = !bLoopingPlayback; }

	/** Advances the playhead while playing.  The host calls this once per tick. */
	void TickPlayback(float DeltaSeconds);

	/** The range playback runs over: the start of the first view section to the end of the last. */
	double GetPlaybackStartTime() const;
	double GetPlaybackEndTime() const;

	/** Pauses playback while the user scrubs the ruler, remembering which way it was running. */
	void BeginScrub();
	/** Resumes whatever the scrub interrupted. */
	void EndScrub();

	/** Pauses, then moves the playhead FrameDelta frame boundaries, crossing view sections. */
	void StepFrame(int32 FrameDelta);

	/** Pause and park the playhead at either end of the playback range. */
	void GoToStart();
	void GoToEnd();

	FOnDopeSheetTimeChanged       OnTimeChanged;
	FOnDopeSheetControllerUpdated OnUpdate;

	FOnDopeSheetSectionSelected OnSectionSelected;

	//////////////////////////////////////////////////////
	/// Keying
	//////////////////////////////////////////////////////
	void KeySelection();

	//////////////////////////////////////////////////////
	/// SELECTION
	//////////////////////////////////////////////////////
	void SetSelectionFlags(EDopeSheetSelectionFlags Selecting);
	bool HasSelectionFlags(EDopeSheetSelectionFlags Selecting) const;

	void BeginSelection(const FGeometry& Geometry, const FPointerEvent& PointerEvent);
	void DragSelection(const FGeometry& Geometry, const FPointerEvent& PointerEvent);
	void EndSelection();

	void ClearSelection();

	TArray<TSharedPtr<FDopeSheetSectionViewModel>> SelectedSections;

	/** Tracks selected in the outliner, mirrored by SDopeSheetOutliner.  Read by the viewport overlays. */
	TArray<TWeakObjectPtr<UDopeSheetTrackBase>> SelectedTracks;

	/** Sections currently held on the dope sheet clipboard (persists across node selection changes). */
	TArray<FDopeSheetCopiedSection> CopiedSections;

	/** Finds a track on the current node whose class matches (or derives from) TrackClass. */
	UDopeSheetTrackBase* FindTrackForClass(UClass* TrackClass) const;

	/**
	 * Resolves the track a copied section should paste onto: prefers the track under the cursor when
	 * it can accept the section's class, otherwise falls back to the first matching-class track.
	 */
	UDopeSheetTrackBase* ResolvePasteTargetTrack(UClass* SourceTrackClass) const;

	void           ProcessBoxSelection();
	FPaintGeometry GetAdjustedSelectionGeometry(const FGeometry& InGeometry) const;

	//////////////////////////////////////////////////////
	/// Marquee selection & group move
	//////////////////////////////////////////////////////

	/**
	 * Local-space rect of the committed marquee box. X comes from the selected time range and Y
	 * from the rows it spans, so the box stays glued to its segments through pan, zoom and a move.
	 */
	FSlateRect GetCommittedSelectionLocalRect() const;

	/** True when a committed marquee selection exists and ScreenPos falls inside its box. */
	bool IsPointInsideCommittedSelection(const FVector2D& ScreenPos) const;

	/** True while the user is dragging a committed marquee selection along the timeline. */
	bool IsMovingSelection() const { return bIsMovingSelection; }

	/** Snapshots the selected segments and opens the move transaction. No-op if none are movable. */
	void BeginSelectionMove(const FVector2D& ScreenPos);

	/** Shifts every snapshotted segment to (original time + cursor delta) and rebuilds the rows. */
	void UpdateSelectionMove(const FVector2D& ScreenPos, bool bSnapToFrame);

	/** Closes the move transaction and re-broadcasts the (unchanged) selection. */
	void EndSelectionMove();

	/** Re-points SelectedSections at the live view models for the same segments, after a track
	 *  rebuild replaced them. */
	void ReconcileSelectedSections();

	/** Finds the view model (root or child) driving the given track, or null. */
	TSharedPtr<FDopeSheetTrackViewModel> FindTrackModel(const UDopeSheetTrackBase* Track) const;

	void DrawSelection(FSlateWindowElementList& OutDrawElements, uint32 LayerID, const FGeometry& Geometry) const;

	void  SetHoverTime(float NewTime) { HoverTime = NewTime; }
	float GetHoverTime() { return HoverTime; }

	void  SetPlayHeadTime(float NewTime, bool bBroadcastChange);
	/** Pulls the playhead back inside the playback range, for when the view sections change under it. */
	void  ClampPlayHeadToPlaybackRange();
	float GetPlayHeadTime() const { return PlayHeadTime; }

	int TotalNumberOfFrames = 0;

protected:
	float HoverTime    = 0.0f;
	float PlayHeadTime = 0.0f;

	EPlaybackMode::Type PlaybackMode = EPlaybackMode::Stopped;

	/** Which way playback was running when a ruler scrub paused it. */
	EPlaybackMode::Type PlaybackModeBeforeScrub = EPlaybackMode::Stopped;

	bool bLoopingPlayback = true;


	FVector2f Selection_Start = FVector2f::ZeroVector;
	FVector2f Selection_End   = FVector2f::ZeroVector;

	int SelectionStartRow   = -1;
	int SelectionEndRow     = -1;
	int SelectionStartFrame = -1;
	int SelectionEndFrame   = -1;

	double SelectionStartTime = -1;
	double SelectionEndTime   = -1;

	float SelectionWidth = 0;

	EDopeSheetSelectionFlags SelectionFlags = EDopeSheetSelectionFlags::None;

	//////////////////////////////////////////////////////
	/// Group move state (meaningful only while bIsMovingSelection)
	//////////////////////////////////////////////////////

	bool bIsMovingSelection = false;

	/** Timeline time under the cursor when the box was grabbed; every delta is measured from it. */
	double SelectionMoveGrabTime = 0.0;

	/** Delta currently applied to the snapshotted segments. */
	double SelectionMoveDelta = 0.0;

	/** Committed box range before the move, so the box can be re-derived from the running delta. */
	double SelectionMoveOriginStart = 0.0;
	double SelectionMoveOriginEnd   = 0.0;

	TArray<FDopeSheetGroupMoveEntry> SelectionMoveEntries;

	/** Held open for the whole drag so the entire move collapses into one undo step. */
	TUniquePtr<FScopedTransaction> SelectionMoveTransaction;

public:
	void OnTrackExpanded(TSharedRef<FDopeSheetTrackViewModel> ExpandedTrackModel, bool bExpanded);
	TArray<UDopeSheetTrackBase*> VisibleTracks;

	//////////////////////////////////////////////////////
	/// Row layout
	//////////////////////////////////////////////////////

	/** Laid-out rows, index-parallel to VisibleTracks.  Rebuilt by RebuildRows from ForceUpdate. */
	TArray<FDopeSheetRow> Rows;

	/** Sum of every row's TotalHeight(). */
	float TotalRowHeight = 0.f;

	/** Recomputes Rows (heights, separators, prefix sums) from VisibleTracks. */
	void RebuildRows();

	/**
	 * Row containing LocalY, or INDEX_NONE past the end.  A Y inside a separator resolves to the
	 * row below it, so clicking a divider still targets a row rather than nothing.
	 */
	int32 RowAtLocalY(float LocalY) const;

	/** The laid-out row for a track, or null when the track is not currently visible. */
	const FDopeSheetRow* FindRow(const UDopeSheetTrackBase* Track) const;

	/** Top of a row's content (below its separator); 0 for an invalid index. */
	float RowTop(int32 Row) const;

	/** Bottom edge of a row; 0 for an invalid index. */
	float RowBottom(int32 Row) const;

	/**
	 * Pixel offset -> STreeView fractional item offset, and back.
	 *
	 * STableViewBase measures its scroll offset in items while SScrollBox measures pixels; these
	 * two are the conversion that keeps the outliner and the timeline aligned.  Exact for any
	 * distribution of row heights, which the old hardcoded /32 and *32 were not.
	 */
	double PixelsToItemOffset(double Pixels) const;
	double ItemOffsetToPixels(double ItemOffset) const;

	void                                SetTracksSource(TArray<class UDopeSheetTrackBase*>& TrackSrc, UObject* TracksOuter = nullptr);
	TArray<FDopeSheetTrackViewModelRef> RootTracks;

	/** Returns all unique collection names present in the current tracks source. */
	TSet<FName> GetAllCollectionNames() const;

	/** Returns whether a collection is currently visible (default true for unknown names). */
	bool IsCollectionVisible(FName InCollectionName) const;

	/** Toggles a collection's visibility and rebuilds the visible track lists. */
	void SetCollectionVisibility(FName InCollectionName, bool bVisible);

	/** Assigns the given tracks to a collection, registering it if new, and rebuilds the view. */
	void MoveTracksToCollection(const TArray<UDopeSheetTrackBase*>& Tracks, FName NewCollection);

	/** Visibility state per collection name. */
	TMap<FName, bool> CollectionVisibility;

	void ForceUpdate();
	void AddDirtyFlags(EDopeSheetFlags NewFlags);

private:
	EDopeSheetFlags DirtyFlags = EDopeSheetFlags::Stale;
	
	FGeometry   CachedGeometry;
	
	UObject*   TracksOwner = nullptr;
	
	TArray<UDopeSheetTrackBase*>* Tracks = nullptr;

	/** Set when the view range or sections change; UpdateViewForGeometry skips its rebuild otherwise. */
	bool  bViewCacheDirty        = true;
	float CachedTimeSliderHeight = -1.f;

	/** Track whose timeline row the cursor is currently over; drives where pasted sections land. */
	TWeakObjectPtr<UDopeSheetTrackBase> HoveredTrack;

	/**
	 * The persistent list a track lives in -- its container's root list or its parent's SubTracks -- and the
	 * object owning that list, which is what a reorder has to Modify().  Null when the track is not in a list
	 * this controller shows.
	 */
	TArray<UDopeSheetTrackBase*>* FindSiblingList(const UDopeSheetTrackBase* Track, UObject*& OutListOwner) const;


	bool   bShiftKeyDown = false;
};



#endif
