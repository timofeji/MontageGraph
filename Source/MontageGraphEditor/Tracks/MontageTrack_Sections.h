// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "DopeSheet/Tracks/SDopeSheetTrackTimeline.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "MontageTrack_Sections.generated.h"

struct FCompositeSection;

/** The composite sections a sections track writes into its node's montage. */
namespace MontageGraphSections
{
	/** One section marker as authored. */
	struct FMarker
	{
		FName Name;
		float Time = 0.f;
		/** The section that plays after this one: NAME_None falls through to the next one in time. */
		FName Next;
	};

	/**
	 * The montage's sections for Markers, in time order (markers at the same time keep their order): "Default" at 0
	 * first when no marker has that name, each None link resolved to the next section in time, and the last section
	 * left at None, where the montage ends.  A link a marker was given (its own name for a loop, or any other) is
	 * kept.  An unresolved None would end the montage at that section's end: the montage blends out there while
	 * whatever times the node by its full length (an attack's phases, its root motion) runs on.
	 */
	MONTAGEGRAPHEDITOR_API void BuildSections(TConstArrayView<FMarker> Markers, TArray<FCompositeSection>& Out);
}

#if WITH_EDITOR
UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrack_Sections : public UDopeSheetTrackBase
{
	GENERATED_BODY()
	
	UMontageTrack_Sections (const FObjectInitializer& ObjectInitializer);

	void ApplyToMontage(UAnimMontage* Montage) const;
	
	
	virtual void BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
	                        UMontageGraph* OwnerGraph, const FString& DisplayName) override;

	/*Begin IDopeSheetTrack Interface*/
	virtual const FText         GetTrackName() const override;
	virtual const FLinearColor  GetTrackColor() const override;
	virtual const FLinearColor  GetSectionColor() const override;
	virtual FSlateIcon          GetTrackIcon() const override;
	
	/*End IDopeSheetTrack Interface*/

	virtual TSharedRef<SWidget> MakeTrackTimelineWidget(
		TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const override;

	
	 virtual UDopeSheetTrackSegment* MakeSegment() override;
	

};

UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageSectionsTrack_Marker : public UDopeSheetTrackSegment
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName SectionName = FName("Default");

	/**
	 * Which section plays after this one completes.
	 * NAME_None means "fall through" (play next in timeline order).
	 * Setting this to the marker's own SectionName creates a loop.
	 */
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName NextSectionName = NAME_None;
};


class SMontageSectionsTrackTimeline : public SDopeSheetTrackTimeline
{
public:

	SLATE_BEGIN_ARGS(SMontageSectionsTrackTimeline) {}
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, const TSharedPtr<FDopeSheetTrackViewModel>& TrackModelPtr);

	/** Markers are painted, not child widgets; only the section view models are rebuilt. */
	virtual void RegenerateSegments() override;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	                      const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	                      int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

	virtual void MakeTrackContextMenu(FMenuBuilder& MenuBuilder) override;
	virtual void MakeSegmentContextMenu(FMenuBuilder& MenuBuilder) override;
	virtual void OpenContextMenuAt(const FVector2D& ScreenPos) override;

private:
	/** Returns the index of the section marker under LocalPos, or -1. */
	int32 HitTestMarker(const FGeometry& Geometry, const FVector2f& LocalPos) const;

	/** Selects Segments[SegmentIndex] through the controller, as a click on a section would. */
	void SelectMarker(int32 SegmentIndex);

	// ---- Right-click state ----
	double LastRightClickTime    = 0.0;
	int32  ContextSegmentIndex   = -1;

	// ---- Drag-scrub state ----
	/** Index of the marker currently being dragged, or -1 when idle. */
	int32  DragMarkerIndex       = -1;
	/** Time value of the marker at the moment the drag started (for undo snapshotting). */
	double DragStartTime         = 0.0;
	/** Whether we have already opened a ScopedTransaction for this drag. */
	bool   bDragTransactionOpen  = false;
	/** Cached FScopedTransaction kept alive for the duration of the drag. */
	TUniquePtr<FScopedTransaction> ActiveDragTransaction;
};

#endif