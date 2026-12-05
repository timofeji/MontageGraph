// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "DopeSheetController.h"

#include "MontageGraphEditorStyle.h"
#include "ToolContextInterfaces.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Tracks/IDopeSheetTrackContainer.h"
#include "Tracks/SDopeSheetTrackTimeline.h"

#if WITH_EDITOR

TSharedPtr<FDopeSheetTrackViewModel> FDopeSheetController::FindTrackModel(const UDopeSheetTrackBase* Track) const
{
	if (!Track)
	{
		return nullptr;
	}

	for (const FDopeSheetTrackViewModelRef& Root : RootTracks)
	{
		if (Root->ObjPtr == Track)
		{
			return Root;
		}

		for (const FDopeSheetTrackViewModelRef& Child : Root->Children)
		{
			if (Child->ObjPtr == Track)
			{
				return Child;
			}
		}
	}
	return nullptr;
}

void FDopeSheetController::AddTrackToSelected(UClass* Class)
{
	if (TracksOwner && TracksOwner->Implements<UDopeSheetTrackContainer>() && Tracks)
	{

		IDopeSheetTrackContainer* TrackContainer = Cast<IDopeSheetTrackContainer>(TracksOwner);
		// The container opens the transaction and queues the bake; this only mirrors the new track into
		// the rows.
		UDopeSheetTrackBase*      NewTrack       = TrackContainer->CreateNewTrack(Class);
		if (!NewTrack)
		{
			return;
		}

		Tracks->Add(NewTrack);

		TSharedPtr<FDopeSheetController> ThisController = SharedThis(this);
		FDopeSheetTrackViewModelRef      NewTrackModel  = MakeShared<FDopeSheetTrackViewModel>(NewTrack, ThisController);
		RootTracks.Add(NewTrackModel);
		VisibleTracks.Add(NewTrack);

		for (auto SubTrack : NewTrack->SubTracks)
		{
			FDopeSheetTrackViewModelRef NewSubTrackModel = MakeShared<FDopeSheetTrackViewModel>(
				SubTrack, ThisController);
			NewSubTrackModel->ParentPtr = NewTrack;
			NewTrackModel->Children.Add(NewSubTrackModel);
		}
	}

	AddDirtyFlags(EDopeSheetFlags::RebuildTracks);
	ForceUpdate();
}

void FDopeSheetController::RemoveTrack(FDopeSheetTrackViewModelRef TrackModelRef)
{
	UDopeSheetTrackBase* TrackToRemove = TrackModelRef->ObjPtr;
	if (!TrackToRemove || !Tracks)
	{
		return;
	}

	const FScopedTransaction Transaction(
		NSLOCTEXT("DopeSheet", "RemoveDopeSheetTrack_Transaction", "Remove Timeline Track"), !GIsTransacting);

	// The track is either a root track in the source array or a subtrack of a root track. Remove it
	// from wherever it actually lives — the previous implementation only handled the root case (and
	// even then never rebuilt the view models), so subtrack deletion silently did nothing.
	if (Tracks->Contains(TrackToRemove))
	{
		// `Tracks` points at a transient copy the widget rebuilds from the owning node's persistent
		// MontageTracks on every reselect. Removing only from the copy makes the row come back — so
		// also remove it from the container that actually owns the track (its Outer node).
		if (UObject* Outer = TrackToRemove->GetOuter())
		{
			if (IDopeSheetTrackContainer* Container = Cast<IDopeSheetTrackContainer>(Outer))
			{
				Outer->SetFlags(RF_Transactional);
				Container->RemoveExistingTrack(TrackToRemove);
			}
		}
		Tracks->Remove(TrackToRemove);
	}
	else
	{
		for (UDopeSheetTrackBase* Root : *Tracks)
		{
			if (Root && Root->SubTracks.Contains(TrackToRemove))
			{
				Root->Modify();
				Root->SubTracks.Remove(TrackToRemove);
				Root->NotifyTrackListChanged();
				break;
			}
		}
	}

	// Rebuild the root/child view models from the mutated source so the outliner tree and the
	// timeline both drop the removed row. SetTracksSource also re-applies the RebuildTracks flag.
	SetTracksSource(*Tracks, TracksOwner);
}

void FDopeSheetController::AddSubTrackToSelected(UClass* Class, FDopeSheetTrackViewModelRef TrackModelRef)
{
	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "AddeDopeSheetTrack_Transaction", "Add DopeSheet Track"), !GIsTransacting);
	if (UDopeSheetTrackBase* Parent = TrackModelRef->ObjPtr)
	{
		// Modify BEFORE the write: it snapshots what the undo restores, and snapshotting afterwards
		// recorded the new sub-track as already there, so the add could not be undone.
		Parent->Modify();
		UDopeSheetTrackBase* NewTrack = NewObject<UDopeSheetTrackBase>(Parent, Class);
		Parent->SubTracks.Add(NewTrack);

		TSharedPtr<FDopeSheetController> ThisController = SharedThis(this);
		FDopeSheetTrackViewModelRef      NewTrackModel  = MakeShared<FDopeSheetTrackViewModel>(NewTrack, ThisController);
		NewTrackModel->ParentPtr = Parent;
		TrackModelRef->Children.Add(NewTrackModel);

		for (UDopeSheetTrackBase* SubTrack : NewTrack->SubTracks)
		{
			FDopeSheetTrackViewModelRef NewSubTrackModel = MakeShared<FDopeSheetTrackViewModel>(
				SubTrack, ThisController);
			NewSubTrackModel->ParentPtr = NewTrack;
			NewTrackModel->Children.Add(NewSubTrackModel);
		}

		Parent->NotifyTrackListChanged();
	}

	AddDirtyFlags(EDopeSheetFlags::RebuildTracks);
	ForceUpdate();
}

/////////////////////////////////////////////////////////////////////////////////////////
/// Track reordering
/////////////////////////////////////////////////////////////////////////////////////////
namespace
{
	/** Siblings with Dragged pulled out and put back next to Target, keeping their relative order. */
	TArray<UDopeSheetTrackBase*> ReorderSiblings(const TArray<UDopeSheetTrackBase*>& Siblings,
												 const TArray<UDopeSheetTrackBase*>& Dragged,
												 const UDopeSheetTrackBase* Target, const bool bAfterTarget)
	{
		TArray<UDopeSheetTrackBase*> Moving;
		TArray<UDopeSheetTrackBase*> Remaining;
		for (UDopeSheetTrackBase* Sibling : Siblings)
		{
			(Dragged.Contains(Sibling) ? Moving : Remaining).Add(Sibling);
		}

		const int32 TargetIndex = Remaining.IndexOfByKey(Target);
		if (Moving.IsEmpty() || TargetIndex == INDEX_NONE)
		{
			return {};
		}

		Remaining.Insert(Moving, bAfterTarget ? TargetIndex + 1 : TargetIndex);
		return Remaining;
	}
}

TArray<UDopeSheetTrackBase*>* FDopeSheetController::FindSiblingList(const UDopeSheetTrackBase* Track, UObject*& OutListOwner) const
{
	OutListOwner = nullptr;
	if (!Track || !Tracks)
	{
		return nullptr;
	}

	if (Tracks->Contains(Track))
	{
		// A root track persists in the container that is its outer, the same assumption RemoveTrack makes.
		// Tracks itself is only the host's flattened copy of the selected containers' lists.
		UObject* const                      Outer           = Track->GetOuter();
		IDopeSheetTrackContainer* const     Container       = Cast<IDopeSheetTrackContainer>(Outer);
		TArray<UDopeSheetTrackBase*>* const ContainerTracks = Container ? Container->GetMutableTracks() : nullptr;
		if (ContainerTracks && ContainerTracks->Contains(Track))
		{
			OutListOwner = Outer;
			return ContainerTracks;
		}
		return nullptr;
	}

	for (UDopeSheetTrackBase* Root : *Tracks)
	{
		if (Root && Root->SubTracks.Contains(Track))
		{
			OutListOwner = Root;
			return &Root->SubTracks;
		}
	}
	return nullptr;
}

bool FDopeSheetController::CanMoveTracks(const TArray<UDopeSheetTrackBase*>& Dragged, const UDopeSheetTrackBase* Target,
										 const bool bAfterTarget) const
{
	if (!Target || Dragged.IsEmpty() || Dragged.Contains(Target))
	{
		return false;
	}

	UObject*                                  ListOwner = nullptr;
	const TArray<UDopeSheetTrackBase*>* const Siblings  = FindSiblingList(Target, ListOwner);
	if (!Siblings)
	{
		return false;
	}

	for (const UDopeSheetTrackBase* Track : Dragged)
	{
		if (!Track || Track->IsStructuralBake() || !Siblings->Contains(Track))
		{
			return false;
		}
	}

	const TArray<UDopeSheetTrackBase*> NewOrder = ReorderSiblings(*Siblings, Dragged, Target, bAfterTarget);
	if (NewOrder.Num() != Siblings->Num() || NewOrder == *Siblings)
	{
		return false;
	}

	// A structural track keeps its slot, so nothing can be dropped ahead of the sequences track.
	for (int32 Index = 0; Index < Siblings->Num(); ++Index)
	{
		const UDopeSheetTrackBase* const Track = (*Siblings)[Index];
		if (Track && Track->IsStructuralBake() && NewOrder[Index] != Track)
		{
			return false;
		}
	}
	return true;
}

bool FDopeSheetController::MoveTracks(const TArray<UDopeSheetTrackBase*>& Dragged, UDopeSheetTrackBase* Target,
									  const bool bAfterTarget)
{
	if (!CanMoveTracks(Dragged, Target, bAfterTarget))
	{
		return false;
	}

	UObject*                            ListOwner = nullptr;
	TArray<UDopeSheetTrackBase*>* const Siblings  = FindSiblingList(Target, ListOwner);
	if (!Siblings || !ListOwner)
	{
		return false;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "MoveDopeSheetTracks_Transaction", "Reorder Timeline Tracks"));

	// The moved tracks are modified as well -- not for their own state, but so their PostEditUndo fires on undo
	// and redo, which is how the host learns its rows are out of order.
	ListOwner->Modify();
	for (UDopeSheetTrackBase* Track : Dragged)
	{
		Track->Modify();
	}

	*Siblings = ReorderSiblings(*Siblings, Dragged, Target, bAfterTarget);

	// A root list is shown through the host's flattened copy of every selected node's tracks, so the move has to
	// reach that copy too.  This node's tracks are only permuted among the slots they already hold.
	if (Tracks->Contains(Target))
	{
		TArray<int32> Slots;
		for (int32 Index = 0; Index < Tracks->Num(); ++Index)
		{
			if (Siblings->Contains((*Tracks)[Index]))
			{
				Slots.Add(Index);
			}
		}

		const TArray<UDopeSheetTrackBase*> Shown = Siblings->FilterByPredicate(
			[this](const UDopeSheetTrackBase* Track) { return Track && Tracks->Contains(Track); });

		if (ensure(Shown.Num() == Slots.Num()))
		{
			for (int32 Index = 0; Index < Slots.Num(); ++Index)
			{
				(*Tracks)[Slots[Index]] = Shown[Index];
			}
		}
	}

	SetTracksSource(*Tracks, TracksOwner);

	// Tracks of one class bake into a shared payload in list order, so a move can change the bake.  Reporting it
	// as a track change lets the host re-bake the narrowest scope that covers it.
	for (UDopeSheetTrackBase* Track : Dragged)
	{
		Track->NotifyTrackPropertiesChanged();
	}
	return true;
}

TArray<UDopeSheetTrackBase*> FDopeSheetController::GetMovableSiblings(const UDopeSheetTrackBase* Anchor,
																	  const TArray<UDopeSheetTrackBase*>& Candidates) const
{
	UObject*                                  ListOwner = nullptr;
	const TArray<UDopeSheetTrackBase*>* const Siblings  = FindSiblingList(Anchor, ListOwner);
	if (!Siblings || Anchor->IsStructuralBake())
	{
		return {};
	}

	return Siblings->FilterByPredicate([Anchor, &Candidates](const UDopeSheetTrackBase* Track)
	{
		return Track && !Track->IsStructuralBake() && (Track == Anchor || Candidates.Contains(Track));
	});
}

int32 FDopeSheetController::GetTrackListIndex(const UDopeSheetTrackBase* Track) const
{
	UObject*                                  ListOwner = nullptr;
	const TArray<UDopeSheetTrackBase*>* const Siblings  = FindSiblingList(Track, ListOwner);
	return Siblings ? Siblings->IndexOfByKey(Track) : INDEX_NONE;
}
#endif
