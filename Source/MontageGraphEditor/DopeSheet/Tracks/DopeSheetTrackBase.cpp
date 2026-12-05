// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "DopeSheetTrackBase.h"

#include "DopeSheet/Tracks/SDopeSheetTrackTimeline.h"
#include "Tracks/MontageTrack_CollisionCache.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"

#define LOCTEXT_NAMESPACE "UDopeSheetTrackBase"

TSharedRef<SWidget> UDopeSheetTrackBase::MakeTrackTimelineWidget(TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const
{
	return SNew(SDopeSheetTrackTimeline, TrackModelPtr);
}

const FText UDopeSheetTrackBase::GetTrackName() const
{
	return FText::FromString("New DopeSheet Track");
}

const FLinearColor UDopeSheetTrackBase::GetTrackColor() const
{
	return FColor(169, 159, 129, 155);
}

const FLinearColor UDopeSheetTrackBase::GetSectionColor() const
{
	return GetTrackColor();
}

FSlateIcon UDopeSheetTrackBase::GetTrackIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Sequencer.Tracks.Sub");
}

bool UDopeSheetTrackBase::CanCreateSubTracks()
{
	return false;
}

UDopeSheetTrackBase* UDopeSheetTrackSegment::GetOwningTrack() const
{
	// Typed outer rather than GetOuter(): a segment is outered directly to its track today, but a
	// track that ever wraps its segments in something would otherwise silently stop invalidating.
	return GetTypedOuter<UDopeSheetTrackBase>();
}

void UDopeSheetTrackSegment::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		SetFlags(RF_Transactional);
	}
}

void UDopeSheetTrackSegment::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (UDopeSheetTrackBase* Track = GetOwningTrack())
	{
		Track->NotifyTrackPropertiesChanged();
	}
}

void UDopeSheetTrackSegment::PostEditUndo()
{
	Super::PostEditUndo();

	if (UDopeSheetTrackBase* Track = GetOwningTrack())
	{
		Track->NotifyTrackPropertiesChanged();
	}
}

UMGEdNode_Montage* UDopeSheetTrackBase::GetOwningMontageNode() const
{
	// Walks through any number of parent tracks: sub-tracks are outered to the track above them
	// (UMontageTrack_Sequences' sections track, AddSubTrackToSelected), and only the root is outered
	// to the ed-node.
	return GetTypedOuter<UMGEdNode_Montage>();
}

void UDopeSheetTrackBase::NotifyTrackPropertiesChanged()
{
	if (UMGEdNode_Montage* Node = GetOwningMontageNode())
	{
		// Typed outer rather than Node->GetGraph(), which ensures when a node is not currently
		// parented to a graph -- the state a node sits in between the undo and the redo of its own
		// deletion, which is exactly when a restored track fires PostEditUndo.
		if (UMontageEdGraph* Graph = GetTypedOuter<UMontageEdGraph>())
		{
			Graph->ScheduleRebuild(EMGRebuildScope::TrackPayload, Node, this);
		}

		// The authored data lives on the ed-node's package, and a bake nobody saves is a bake that
		// only exists until the editor closes.
		Node->MarkPackageDirty();
	}

	OnTrackPropertiesChanged.Broadcast();
}

void UDopeSheetTrackBase::NotifyTrackListChanged()
{
	if (UMGEdNode_Montage* Node = GetOwningMontageNode())
	{
		// Through the node rather than straight to the graph: it also tells the dope sheet to re-read
		// the node's track lists, which no single track's broadcast can.
		Node->NotifyTracksChanged();
	}

	OnTrackPropertiesChanged.Broadcast();
}

void UDopeSheetTrackBase::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		SetFlags(RF_Transactional);
	}
}

void UDopeSheetTrackBase::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	// Super was missing, which skipped the transaction snapshot and the OnObjectPropertyChanged
	// broadcast the rest of the editor listens on.
	Super::PostEditChangeProperty(PropertyChangedEvent);

	NotifyTrackPropertiesChanged();
}

void UDopeSheetTrackBase::PreEditUndo()
{
	Super::PreEditUndo();

	SubTracksBeforeUndo.Reset(SubTracks.Num());
	for (const UDopeSheetTrackBase* SubTrack : SubTracks)
	{
		SubTracksBeforeUndo.Add(SubTrack);
	}
}

void UDopeSheetTrackBase::PostEditUndo()
{
	Super::PostEditUndo();

	// Undo/redo restores this track's authored state, but the payload on the node still holds what
	// the undone edit produced -- so the bake has to be re-queued, sized to what came back.  Either
	// call also rebuilds the timeline widgets and view models from the restored data.
	bool bListChanged = SubTracksBeforeUndo.Num() != SubTracks.Num();
	for (int32 Index = 0; !bListChanged && Index < SubTracks.Num(); ++Index)
	{
		bListChanged = SubTracksBeforeUndo[Index] != SubTracks[Index];
	}
	SubTracksBeforeUndo.Reset();

	if (bListChanged)
	{
		NotifyTrackListChanged();
	}
	else
	{
		NotifyTrackPropertiesChanged();
	}
}

UDopeSheetTrackSegment* UDopeSheetTrackBase::MakeSegment()
{
	return nullptr;
}

void UDopeSheetTrackBase::KeyTimeRange(float SelectionStartFrame, float SelectionEndFrame)
{
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("AddNewSection", "Add Timeline section {0} Node"), GetClass()->GetDisplayNameText()));

	auto NewSegment = MakeSegment();
	if (NewSegment)
	{

		Modify(true);
		NewSegment->StartTime = SelectionStartFrame;
		NewSegment->EndTime   = SelectionEndFrame;
		Segments.Add(NewSegment);

		Segments.Sort([](const UDopeSheetTrackSegment& A, const UDopeSheetTrackSegment& B) {
			return A.StartTime < B.StartTime;
		});

		// Not a bare broadcast: that repainted the row and queued no bake, so a window keyed onto a
		// freshly added track never reached the tracer bank at all.
		NotifyTrackPropertiesChanged();
	}

}
#undef LOCTEXT_NAMESPACE