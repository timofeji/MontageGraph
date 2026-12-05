// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_Sequences.h"
#include "MontageTrack_SequencesWidgets.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Graph/MontageGraphPayloadPackages.h"

#include "AlphaBlend.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "UObject/UObjectIterator.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraphEditorStyle.h"
#include "MontageTrack_Sections.h"
#include "ScopedTransaction.h"
#include "DopeSheet/DopeSheetController.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"

#if WITH_EDITOR

#define LOCTEXT_NAMESPACE "MontageTrack_Sequences"


/**
 * Detach every anim instance from this montage before its contents are replaced.
 *
 * The bake refills the existing UAnimMontage in place, so an FAnimMontageInstance can be holding a
 * position into the SlotAnimTracks and, worse, NextSections/PrevSections arrays it sized from
 * CompositeSections.Num() when it started.  Reset those under it and the next Advance indexes
 * arrays that no longer match.
 *
 * Montage_Stop is NOT enough and was the cause of a crash: FAnimMontageInstance::Stop only starts a
 * blend out, so the instance stays in MontageInstances -- still pointing at the montage -- until a
 * later Advance retires it.  Gutting the montage in that window desynced
 * FAnimSingleNodeInstanceProxy::PostUpdate, whose montage-instance loop walks in lockstep with the
 * evaluation data captured earlier in the frame:
 *
 *     check(MontageInstance->Montage == EvaluationData[EvaluationDataIndex].Montage)
 *
 * InitAnim is the only public API that actually drops the montage instances, and it drops the
 * proxy's evaluation data with them, so the two stay consistent.
 *
 * Playback stops rather than resuming at the same position -- restoring it belongs with the live
 * re-bake notification, not here.
 */
static void DetachInstancesFromMontage(UAnimMontage* Montage)
{
	if (!Montage)
	{
		return;
	}

	// Collected first: InitAnim destroys the anim instance and creates a replacement, which must not
	// happen while a TObjectIterator is walking them.
	TArray<USkeletalMeshComponent*> Affected;
	for (TObjectIterator<UAnimInstance> It; It; ++It)
	{
		UAnimInstance* AnimInstance = *It;
		if (!IsValid(AnimInstance) || AnimInstance->HasAnyFlags(RF_ClassDefaultObject))
		{
			continue;
		}

		// GetActiveInstanceForMontage rather than Montage_IsPlaying: an instance that has been asked
		// to stop is still holding the montage, and is exactly the case that crashed.
		if (AnimInstance->GetActiveInstanceForMontage(Montage) == nullptr)
		{
			continue;
		}

		// Via the outer rather than GetSkelMeshComponent(): the accessor's unchecked form is
		// protected and the checked form asserts, and an anim instance being torn down may have
		// neither.
		if (USkeletalMeshComponent* Component = Cast<USkeletalMeshComponent>(AnimInstance->GetOuter()))
		{
			Affected.AddUnique(Component);
		}
	}

	for (USkeletalMeshComponent* Component : Affected)
	{
		if (IsValid(Component))
		{
			Component->InitAnim(/*bForceReinit=*/true);
		}
	}
}

void UMontageTrack_Sequences::BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
                                          UMontageGraph* OwnerGraph, const FString& DisplayName)
{
	// An unnamed node used to bake a montage literally called "_MotionMontage", and two nodes sharing
	// a display name both claimed the same name in the same outer -- which does not error, it just
	// hands both of them one montage.  Fall back to the node's stable id so an unnamed node still
	// gets somewhere unique to live; genuine duplicates are reported by the compile (the "Montage
	// Graph" Message Log: WarnDuplicateMontageNames and ReportSharedMontages).
	FString BaseName = DisplayName;
	if (BaseName.IsEmpty())
	{
		BaseName = RuntimeNode && RuntimeNode->NodeId.IsValid()
			? FString::Printf(TEXT("Node_%s"), *RuntimeNode->NodeId.ToString(EGuidFormats::Short))
			: TEXT("Node");
	}

	// Bake the AnimMontage asset from this track's sequence sections.
	//
	// Into the node's own generated package when there is one, so the compiled table can hold a soft
	// pointer that actually streams.  A soft pointer into the GRAPH's package streams nothing --
	// resolving it loads the package it came from, which is the package the pointer was supposed to
	// avoid loading.
	//
	// The fallback keeps the old in-graph layout working: a transient graph (a unit test) has no
	// package to hang a generated folder off, and a graph that has not been migrated yet still bakes
	// correctly, just without the streaming benefit.
	UObject* PayloadOuter = BakedData.PayloadOuter;
	if (PayloadOuter)
	{
		// Named for the package it is the primary asset of, so the content browser shows one asset
		// per node rather than a package whose name matches nothing inside it.
		const FName PayloadName(*FMontageGraphPayloadPackages::GetPayloadAssetName(BaseName));

		// GenerateNewDataAsset refills an existing montage in place; only a new one is news to the registry.
		const bool bIsNewMontage = FindObject<UAnimMontage>(PayloadOuter, *PayloadName.ToString()) == nullptr;

		BakedData.Montage = CreateNewDataObject<UAnimMontage>(PayloadOuter, PayloadName);

		if (BakedData.Montage)
		{
			// Tell the registry, or the asset exists in memory and is invisible everywhere until the
			// editor is restarted -- including to the referencer query the reimport watcher runs.
			if (bIsNewMontage)
			{
				FAssetRegistryModule::AssetCreated(BakedData.Montage);
			}
			BakedData.Montage->MarkPackageDirty();
		}
	}
	else
	{
		BakedData.Montage = CreateNewDataObject<UAnimMontage>(OwnerGraph, FName(BaseName + TEXT("_MotionMontage")));
	}
}

UMontageTrack_Sequences::UMontageTrack_Sequences(const FObjectInitializer& ObjectInitializer)
{
	UMontageTrack_Sections* BlendLinksTrack =
		ObjectInitializer.CreateDefaultSubobject<UMontageTrack_Sections>(this,TEXT("TrackMontageSections"));
	BlendLinksTrack->bAllowRename = false;

	SubTracks.Add(BlendLinksTrack);

	bAllowRename     = false;
	bAllowDelete     = false;  // Sequences track is mandatory — it owns the montage asset.
	bAllowAdd        = false;
	bShouldDrawCells = false;
	CollectionName   = FName("Sequences");
}

UObject* UMontageTrack_Sequences::GenerateNewDataAsset(UObject* Outer, FName Name)
{
	// Reuse the montage this node baked last time rather than making a new one.
	//
	// Identity is the point: an FAnimMontageInstance, a UAnimInstance, the editor preview and a live
	// PIE session all hold a raw UAnimMontage*, so replacing the object left every one of them
	// playing the PREVIOUS bake with nothing to indicate it was stale.  Refilling the same object is
	// what lets a re-bake actually show up.
	UAnimMontage* NewMontage = FindObject<UAnimMontage>(Outer, *Name.ToString());
	if (NewMontage)
	{
		// Anything mid-play is pointing into the arrays about to be reset.
		DetachInstancesFromMontage(NewMontage);

		// Reset everything any track writes.  SlotAnimTracks is cleared further down, but
		// CompositeSections and Notifies are APPENDED to -- by this track and by the sections and
		// gameplay-event tracks -- so on a reused montage they would accumulate a fresh copy of
		// every section and notify on each bake.
		NewMontage->CompositeSections.Reset();
		NewMontage->Notifies.Reset();
	}
	else
	{
		NewMontage = NewObject<UAnimMontage>(Outer, Name, RF_Public | RF_Standalone);
	}

	if (Segments.IsEmpty())
	{
		NewMontage->SlotAnimTracks.Reset();
		NewMontage->SetCompositeLength(0.f);
		return NewMontage;
	}

	// The skeleton comes from the first segment that has a sequence: a leading segment whose sequence
	// was cleared must not empty the whole montage.
	USkeleton* AssetSkeleton = nullptr;
	for (const UDopeSheetTrackSegment* Segment : Segments)
	{
		const UMontageTrackAnimSegment* AnimSegment = Cast<UMontageTrackAnimSegment>(Segment);
		if (AnimSegment && AnimSegment->AnimSequence && AnimSegment->AnimSequence->GetSkeleton())
		{
			AssetSkeleton = AnimSegment->AnimSequence->GetSkeleton();
			break;
		}
	}

	if (!AssetSkeleton)
	{
		// Return the montage rather than null.  Returning null left BakedData.Montage empty,
		// which the collision track then dereferenced unguarded -- and made this node's montage
		// unreferenced, so the orphan sweep destroyed it and the next valid bake had to start
		// from a new object.
		MG_ERROR("Montage track '%s' has no segment with an anim sequence (and skeleton); baking an "
		         "empty montage.", *Name.ToString());
		NewMontage->SlotAnimTracks.Reset();
		NewMontage->SetCompositeLength(0.f);
		return NewMontage;
	}

	NewMontage->SetSkeleton(AssetSkeleton);

	// Build track structure
	TMap<FName, int32> SlotToTrackIndex;
	TArray<float>      TrackLengths;

	// Collect unique slot names and create tracks
	TSet<FName> UniqueSlotNames;
	for (const auto Section : Segments)
	{
		// Same null test as the bake loop below, or a segment with no sequence would claim a slot
		// that then gets an empty AnimTrack -- a slot the montage advertises and never plays.
		if (UMontageTrackAnimSegment* MontageSection = Cast<UMontageTrackAnimSegment>(Section))
		{
			if (MontageSection->AnimSequence)
			{
				UniqueSlotNames.Add(MontageSection->SlotName);
			}
		}
	}

	NewMontage->SlotAnimTracks.Reset();
	for (const FName& SlotName : UniqueSlotNames)
	{
		int32                TrackIndex = NewMontage->SlotAnimTracks.Num();
		FSlotAnimationTrack& NewTrack   = NewMontage->AddSlot(SlotName);
		NewTrack.SlotName               = SlotName;
		SlotToTrackIndex.Add(SlotName, TrackIndex);
		TrackLengths.Add(0.0f);
	}

	// Process segments and build animation data
	float              TotalMontageLength = 0.0f;
	TMap<FName, float> SlotCurrentTime;

	for (const auto Section : Segments)
	{
		if (UMontageTrackAnimSegment* MontageSection = Cast<UMontageTrackAnimSegment>(Section))
		{
			UAnimSequence* Anim = MontageSection->AnimSequence;
			if (!Anim)
			{
				// Clearing a segment's AnimSequence in the details panel now re-bakes immediately,
				// so this arrives as an ordinary edit rather than as a corrupt asset.  Report it and
				// bake the rest of the chain: crashing on a half-finished edit is not a diagnostic.
				MG_ERROR("Montage track '%s' has a segment with no anim sequence; skipping it.",
				         *Name.ToString());
				continue;
			}

			const float SegmentLength = Anim->GetPlayLength();


			// Create animation segment
			FAnimSegment NewSegment;
			NewSegment.SetAnimReference(Anim, true);
			NewSegment.LoopingCount = 1;
			NewSegment.StartPos     = SlotCurrentTime.FindOrAdd(MontageSection->SlotName, 0.0f);

			int32 TrackIndex = SlotToTrackIndex[MontageSection->SlotName];
			NewMontage->SlotAnimTracks[TrackIndex].AnimTrack.AnimSegments.Add(NewSegment);

			// Create composite section
			FCompositeSection NewSection;
			NewSection.SectionName = MontageSection->SectionName;
			NewSection.Link(Anim, SegmentLength);
			NewSection.SetTime(SlotCurrentTime[MontageSection->SlotName]);
			NewMontage->CompositeSections.Add(NewSection);

			// Update timing tracking
			SlotCurrentTime[MontageSection->SlotName] += SegmentLength;
			TrackLengths[TrackIndex] = FMath::Max(TrackLengths[TrackIndex], SlotCurrentTime[MontageSection->SlotName]);
		}
	}
	// Calculate total montage length
	for (float TrackLength : TrackLengths)
	{
		TotalMontageLength = FMath::Max(TotalMontageLength, TrackLength);
	}
	//    
	   // Apply blend settings
	NewMontage->BlendIn = FAlphaBlend(BlendInSettings.Blend);
	NewMontage->BlendModeIn = BlendInSettings.BlendMode;
	NewMontage->BlendProfileIn = BlendInSettings.BlendProfile;
	
	NewMontage->BlendOut = FAlphaBlend(BlendOutSettings.Blend);
	NewMontage->BlendModeOut = BlendOutSettings.BlendMode;
	NewMontage->BlendProfileOut = BlendOutSettings.BlendProfile;
	
	NewMontage->BlendOutTriggerTime = InBlendOutTriggerTime;
	//    
	// Finalize montage
	NewMontage->SetCompositeLength(TotalMontageLength);


	// Trigger post-edit to ensure proper setup
	FProperty*            ChangedProperty = nullptr;
	FPropertyChangedEvent PropertyEvent(ChangedProperty);
	NewMontage->PostEditChangeProperty(PropertyEvent);

	MG_LOG("Created montage %s with %d segments and length %.2f",
	       *NewMontage->GetName(), Segments.Num(), TotalMontageLength);
	return NewMontage;
}

void UMontageTrack_Sequences::DroppedAssetsOnTrack(TArray<FAssetData> Array)
{
	TArray<UAnimSequence*> Dropped;
	for (const FAssetData& Asset : Array)
	{
		if (Asset.IsInstanceOf(UAnimSequence::StaticClass()))
		{
			if (UAnimSequence* AnimSequence = Cast<UAnimSequence>(Asset.GetAsset()))
			{
				Dropped.Add(AnimSequence);
			}
		}
	}

	if (Dropped.IsEmpty())
	{
		return;
	}

	// This used to add segments with no transaction and no Modify(), so a drop could not be undone.
	const FScopedTransaction Transaction(LOCTEXT("DropSequencesTx", "Add Animation Sequences"));
	Modify();

	for (UAnimSequence* AnimSequence : Dropped)
	{
		UMontageTrackAnimSegment* NewMontageSection = NewObject<UMontageTrackAnimSegment>(this);
		NewMontageSection->AnimSequence = AnimSequence;
		Segments.Add(NewMontageSection);
	}

	NotifyTrackPropertiesChanged();
}



bool UMontageTrack_Sequences::CanCreateSubTracks()
{
	// Only when there is something to offer; an empty "add sub-track" menu is a dead end.
	TArray<UClass*> TrackClasses;
	GetSubTrackClasses(TrackClasses);
	return !TrackClasses.IsEmpty();
}

void UMontageTrack_Sequences::GetSubTrackClasses(TArray<UClass*>& TrackClasses)
{
}

TSharedRef<SWidget> UMontageTrack_Sequences::MakeTrackTimelineWidget(
	TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const
{
	return SNew(SMGSequenceTrack, TrackModelPtr);
}

const FText UMontageTrack_Sequences::GetTrackName() const
{
	return FText::FromString("Sequences");
}

const FLinearColor UMontageTrack_Sequences::GetTrackColor() const
{
	return FColor(80, 123, 72, 255);
}

FSlateIcon UMontageTrack_Sequences::GetTrackIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence");
}

#undef LOCTEXT_NAMESPACE
#endif