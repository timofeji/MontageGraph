// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "DopeSheetController.h"

#include "MontageGraphEditorStyle.h"
#include "ToolContextInterfaces.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Tracks/IDopeSheetTrackContainer.h"
#include "Tracks/SDopeSheetTrackTimeline.h"

#if WITH_EDITOR

UDopeSheetTrackBase* FDopeSheetController::FindTrackForClass(UClass* TrackClass) const
{
	if (!TrackClass)
	{
		return nullptr;
	}

	// Prefer an exact class match on the current node; fall back to the first compatible subclass.
	UDopeSheetTrackBase* Fallback = nullptr;

	auto Consider = [&](UDopeSheetTrackBase* Track) -> UDopeSheetTrackBase*
	{
		if (!Track)
		{
			return nullptr;
		}
		if (Track->GetClass() == TrackClass)
		{
			return Track;
		}
		if (!Fallback && Track->GetClass()->IsChildOf(TrackClass))
		{
			Fallback = Track;
		}
		return nullptr;
	};

	for (const FDopeSheetTrackViewModelRef& Root : RootTracks)
	{
		if (UDopeSheetTrackBase* Exact = Consider(Root->ObjPtr))
		{
			return Exact;
		}

		for (const FDopeSheetTrackViewModelRef& Child : Root->Children)
		{
			if (UDopeSheetTrackBase* Exact = Consider(Child->ObjPtr))
			{
				return Exact;
			}
		}
	}

	return Fallback;
}

UDopeSheetTrackBase* FDopeSheetController::ResolvePasteTargetTrack(UClass* SourceTrackClass) const
{
	if (!SourceTrackClass)
	{
		return nullptr;
	}

	// Prefer the track the cursor is hovering, provided it can hold this section's kind. This lets the
	// user paste onto a specific track when several tracks share the same class (e.g. collision tracks).
	if (UDopeSheetTrackBase* Hovered = HoveredTrack.Get())
	{
		UClass* HoveredClass = Hovered->GetClass();
		if (HoveredClass == SourceTrackClass
			|| HoveredClass->IsChildOf(SourceTrackClass)
			|| SourceTrackClass->IsChildOf(HoveredClass))
		{
			return Hovered;
		}
	}

	// No compatible track under the cursor; fall back to the first matching-class track on the node.
	return FindTrackForClass(SourceTrackClass);
}

namespace
{
	/**
	 * Returns a start time at or after DesiredStart such that [start, start + Duration] does not overlap
	 * any existing segment on Track. Overlapping segments are stepped past, keeping the section's length.
	 */
	double ResolveNonOverlappingStart(const UDopeSheetTrackBase* Track, double DesiredStart, double Duration)
	{
		if (!Track || Duration <= KINDA_SMALL_NUMBER)
		{
			return DesiredStart;
		}

		// Gather existing occupied ranges, sorted by start time.
		TArray<TPair<double, double>> Ranges;
		Ranges.Reserve(Track->Segments.Num());
		for (const UDopeSheetTrackSegment* Segment : Track->Segments)
		{
			if (Segment)
			{
				Ranges.Emplace(Segment->StartTime, Segment->EndTime);
			}
		}
		Ranges.Sort([](const TPair<double, double>& A, const TPair<double, double>& B)
		{
			return A.Key < B.Key;
		});

		double Candidate = DesiredStart;

		// Sweep forward: any range that overlaps [Candidate, Candidate + Duration] pushes us past its end.
		// Re-scan from the start after each push so we also clear ranges we may have jumped over.
		bool bMoved = true;
		while (bMoved)
		{
			bMoved = false;
			const double CandidateEnd = Candidate + Duration;
			for (const TPair<double, double>& Range : Ranges)
			{
				const bool bOverlaps = (Candidate < Range.Value - KINDA_SMALL_NUMBER)
					&& (CandidateEnd > Range.Key + KINDA_SMALL_NUMBER);
				if (bOverlaps && Range.Value > Candidate)
				{
					Candidate = Range.Value;
					bMoved    = true;
					break;
				}
			}
		}

		return Candidate;
	}
}

void FDopeSheetController::CopySelectedSections()
{
	if (SelectedSections.IsEmpty())
	{
		return;
	}

	CopiedSections.Reset(SelectedSections.Num());

	for (const TSharedPtr<FDopeSheetSectionViewModel>& SectionModel : SelectedSections)
	{
		if (!SectionModel.IsValid() || !SectionModel->Section
			|| !SectionModel->TrackModelPtr || !SectionModel->TrackModelPtr->ObjPtr)
		{
			continue;
		}

		FDopeSheetCopiedSection Copied;
		Copied.SourceTrackClass = SectionModel->TrackModelPtr->ObjPtr->GetClass();

		// Duplicate into the transient package so the clipboard survives the source node being
		// deselected/rebuilt. StartTime/EndTime and all subclass properties come along for free.
		Copied.Template = TStrongObjectPtr<UDopeSheetTrackSegment>(
			DuplicateObject<UDopeSheetTrackSegment>(SectionModel->Section, GetTransientPackage()));

		if (Copied.Template.IsValid())
		{
			CopiedSections.Add(MoveTemp(Copied));
		}
	}
}

void FDopeSheetController::PasteSections()
{
	if (CopiedSections.IsEmpty())
	{
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "PasteDopeSheetSections_Transaction",
		"Paste Timeline Sections"));

	ClearSelection();

	TArray<UDopeSheetTrackBase*> TouchedTracks;

	for (const FDopeSheetCopiedSection& Copied : CopiedSections)
	{
		if (!Copied.Template.IsValid())
		{
			continue;
		}

		UDopeSheetTrackBase* TargetTrack = ResolvePasteTargetTrack(Copied.SourceTrackClass);
		if (!TargetTrack)
		{
			continue;
		}

		TargetTrack->SetFlags(RF_Transactional);
		TargetTrack->Modify();

		UDopeSheetTrackSegment* NewSection = DuplicateObject<UDopeSheetTrackSegment>(
			Copied.Template.Get(), TargetTrack);
		if (!NewSection)
		{
			continue;
		}

		// Shift the pasted section forward so it doesn't overlap anything already on the target track
		// (including sections pasted earlier in this same operation). Duration is preserved.
		const double Duration     = NewSection->EndTime - NewSection->StartTime;
		const double ResolvedStart = ResolveNonOverlappingStart(TargetTrack, NewSection->StartTime, Duration);
		NewSection->StartTime = ResolvedStart;
		NewSection->EndTime   = ResolvedStart + Duration;

		NewSection->SetFlags(RF_Transactional);
		TargetTrack->Segments.Add(NewSection);

		TouchedTracks.AddUnique(TargetTrack);
	}

	// Once per affected track: repaints its rows and queues its bake.
	for (UDopeSheetTrackBase* Track : TouchedTracks)
	{
		Track->NotifyTrackPropertiesChanged();
	}
}
#endif
