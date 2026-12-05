// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "IDopeSheetTrack.h"
#include "DopeSheet/DopeSheetController.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "UObject/Object.h"
#include "DopeSheetTrackBase.generated.h"

class UMontageGraph;
class FMenuBuilder;
class UDopeSheetTrackBase;
class UMGEdNode_Montage;


#if WITH_EDITOR
UCLASS(Abstract)
class MONTAGEGRAPHEDITOR_API UDopeSheetTrackSegment : public UObject
{
	GENERATED_BODY()

public:
	/*Section StartTime, relative to Montage Beginning*/
	UPROPERTY()
	double StartTime;

	/*Section EndTime, relative to Montage Beginning*/
	UPROPERTY()
	double EndTime;

	/**
	 * The track this segment belongs to, found through the outer chain.
	 *
	 * Every segment is created outered to its track (MakeSegment, DroppedAssetsOnTrack), so this is
	 * always the track whose payload the segment contributes to.
	 */
	UDopeSheetTrackBase* GetOwningTrack() const;

	//~ UObject interface
	/** Segments are authored data, so they are transactional from birth -- see UDopeSheetTrackBase. */
	virtual void PostInitProperties() override;

	/**
	 * A segment's properties are authored from the node's DETAILS PANEL, not from the dope sheet.
	 *
	 * FMontageGraphDetails draws every segment inline under the selected node with
	 * AddExternalObjectProperty, so swapping a sequence segment's AnimSequence there lands here and
	 * nowhere else: the owning track was never told, nothing scheduled a re-bake, and the montage
	 * kept playing whatever sequence it was baked with -- with no sign anything was stale.  Route it
	 * into the owning track's notification so a details edit costs exactly what dragging the same
	 * segment in the dope sheet costs.
	 */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
	//~ End UObject interface
};


/**
 * 
 */
UCLASS(Abstract)
class MONTAGEGRAPHEDITOR_API UDopeSheetTrackBase : public UObject, public IDopeSheetTrack
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<UDopeSheetTrackBase*> SubTracks;

	UPROPERTY()
	TArray<UDopeSheetTrackSegment*> Segments;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	bool bIsExpanded = true;

	UPROPERTY()
	bool bShouldDrawCells = true;

	UPROPERTY()
	bool bAllowRename = true;

	UPROPERTY()
	bool bAllowDelete = true;

	UPROPERTY()
	bool bAllowAdd = true;

	UPROPERTY()
	float TrackHeight = 32.f;

	/** Collection this track belongs to. Tracks with the same name are grouped/hidden together. NAME_None = no collection. */
	UPROPERTY()
	FName CollectionName = NAME_None;

	/**
	 * Pixels of divider drawn above this row.
	 *
	 * -1 = automatic: 2px wherever this row starts a new group (a different collection, or a
	 * different node in a multi-node selection).  0 suppresses the divider outright; a positive
	 * value forces one of that thickness.
	 */
	UPROPERTY()
	float SeparatorAbove = -1.f;

	UPROPERTY()
	FLinearColor SeparatorColor = FLinearColor(0.f, 0.f, 0.f, 0.6f);
#endif

	template <class DataAssetType>
	DataAssetType* CreateNewDataObject(UObject* Outer, FName Name)
	{
		// Cast, not reinterpret_cast: GenerateNewDataAsset returns null on invalid input and a
		// subclass is free to return something else entirely, either of which the old
		// reinterpret_cast turned into a garbage pointer the caller then dereferenced.
		return Cast<DataAssetType>(GenerateNewDataAsset(Outer, Name));
	}

	virtual UObject* GenerateNewDataAsset(UObject* Outer, FName Name) { return nullptr; }

	/**
	 * Bake this track's data into BakedData for the given runtime node.
	 *
	 * Called once per track during graph compilation.  Override in each concrete track class to
	 * write your payload — use BakedData.Montage / CollisionTracer for the core slots, or
	 * BakedData.ExtendedPayloads[FName("MyKey")] for arbitrary future data.
	 * Default implementation is a no-op so tracks that produce no baked data need not override.
	 */
	virtual void BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
		UMontageGraph*                       OwnerGraph, const FString&     DisplayName)
	{
	}

	/**
	 * True when this track PRODUCES BakedData.Montage rather than decorating one.
	 *
	 * Only the sequences track does.  An edit to a structural track replaces the montage every other
	 * track wrote into, so it cannot be re-baked on its own — UMGEdNode_Montage::BakeTracks widens
	 * to the whole node when it sees one.  A decorator can be re-applied alone.
	 */
	virtual bool IsStructuralBake() const { return false; }

	/**
	 * Undo this track's previous contribution so BakeToNode can be re-run without wiping the node.
	 *
	 * Only needed where BakeToNode is not already self-clearing.  Most tracks reset what they own at
	 * the top of their own bake (the gameplay-event track drops its notifies, the effect bank resets
	 * its segments), which makes them idempotent and leaves this a no-op.  The exception is a
	 * payload SEVERAL tracks accumulate into — there the reset has to live in the first track's
	 * claim, so a partial re-bake has to undo it from out here instead.
	 *
	 * Note the payload is shared: BakeTracks re-bakes every track of the same class together, so an
	 * override may clear a whole shared payload and rely on all of its contributors re-running.
	 */
	virtual void UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData)
	{
	}

	//~ UObject interface
	/**
	 * Tracks are authored data, so they are transactional from birth -- every track loaded from an
	 * asset saved before this, every sub-track a constructor makes, every track any path creates.
	 * The flag used to be each creation site's job and most forgot it, so Modify() recorded nothing:
	 * the edit applied, Ctrl+Z silently did nothing, and the undo never reached the bake either.
	 */
	virtual void PostInitProperties() override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PreEditUndo() override;

	/**
	 * Re-queue the bake an undo or redo invalidated, at the scope it actually needs: a restored
	 * SubTracks list is a track-list change (NotifyTrackListChanged), anything else a payload change.
	 */
	virtual void PostEditUndo() override;
	//~ End UObject interface

	/**
	 * Announce that this track's authored data changed, and queue the re-bake it now needs.
	 *
	 * The broadcast on its own only reaches SMontageGraphDopeSheet, which binds the tracks of the
	 * nodes it currently has SELECTED -- so an edit made anywhere else (the details panel, an editor
	 * script, an undo with the dope sheet closed) repainted nothing and baked nothing.  Scheduling
	 * here puts the invalidation on the model, where it does not depend on a widget being alive.
	 *
	 * Scoped to this track: a structural track widens to the whole node inside BakeTracks, so naming
	 * the track is always safe.  The graph coalesces, so a burst of edits still costs one bake.
	 *
	 * Call this -- never OnTrackPropertiesChanged.Broadcast() -- after ANY change to a track's or a
	 * segment's authored data, inside the transaction that made it.  A bare broadcast repaints the
	 * rows and bakes nothing, which is how a freshly added collision track came to sweep nothing.
	 */
	void NotifyTrackPropertiesChanged();

	/**
	 * Announce that this track's SubTracks list changed shape -- a sub-track added, removed or
	 * reordered.
	 *
	 * Wider than NotifyTrackPropertiesChanged on purpose: a removed sub-track's contribution is still
	 * baked into the node, and only a whole-node bake takes it back out.
	 */
	void NotifyTrackListChanged();

	/** The montage ed-node owning this track (or the parent track it hangs off), through the outers. */
	UMGEdNode_Montage* GetOwningMontageNode() const;

	virtual bool CanCreateSubTracks();

#if WITH_EDITORONLY_DATA

	virtual void                  KeyTimeRange(float SelectionStartFrame, float SelectionEndFrame);

	virtual UDopeSheetTrackSegment* MakeSegment();
	
	/*Begin IDopeSheetTrack Interface*/
	virtual TSharedRef<SWidget> MakeTrackTimelineWidget(TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const override;
	virtual const FText         GetTrackName() const override;
	virtual const FLinearColor  GetTrackColor() const override;
	virtual const FLinearColor  GetSectionColor() const override;
	virtual FSlateIcon          GetTrackIcon() const override;
	/*End IDopeSheetTrack Interface*/

	virtual float GetTrackHeight() const { return TrackHeight; }

	/**
	 * Whether this track's segments can be repositioned along the timeline by editing their times.
	 * False for tracks that lay their segments out end to end (a sequence chain), where the times
	 * are derived from that layout — those are skipped by the marquee group move.
	 */
	virtual bool CanMoveSegmentsFreely() const { return true; }

	virtual void GetSubTrackClasses(TArray<UClass*>& TrackClasses)
	{
	};

	/** Override to add track-specific entries to the outliner right-click context menu. */
	virtual void BuildContextMenuActions(FMenuBuilder& MenuBuilder)
	{
	}

#endif

private:
	/**
	 * SubTracks as they stood before the undo in flight, so PostEditUndo can tell what it restored.
	 * Compared by address only, never dereferenced.
	 */
	TArray<const UDopeSheetTrackBase*> SubTracksBeforeUndo;
};

#endif