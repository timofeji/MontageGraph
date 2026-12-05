// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "DopeSheet/SDopeSheetTrackSection.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "DopeSheet/Tracks/SDopeSheetTrackTimeline.h"
#include "MontageTrack_Sequences.generated.h"

class FDopeSheetController;

#if WITH_EDITOR
UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrackAnimSegment : public UDopeSheetTrackSegment
{
	GENERATED_BODY()

	
public:

	UPROPERTY(EditAnywhere, Category = "Settings", meta=(DisplayPriority=1))
	UAnimSequence* AnimSequence;
	
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName SlotName = FName("DefaultSlot");
	
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName SectionName = FName("Default");
	

};


UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrack_Sequences : public UDopeSheetTrackBase
{
public:
	GENERATED_BODY()

	UMontageTrack_Sequences(const FObjectInitializer& ObjectInitializer);
	
	virtual UObject* GenerateNewDataAsset(UObject* Outer, FName Name) override;

	virtual void BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
	                        UMontageGraph* OwnerGraph, const FString& DisplayName) override;

	/**
	 * This track IS the montage: it refills BakedData.Montage from the sequence chain.
	 *
	 * So no other track can be re-baked without it — a section, a notify or a collision window is
	 * placed against a length and a slot track this produces.  A track-scoped rebuild that names
	 * this one widens to the whole node.
	 */
	virtual bool IsStructuralBake() const override { return true; }

	virtual bool CanCreateSubTracks() override;
	
	virtual void GetSubTrackClasses(TArray<UClass*>& TrackClasses) override;
	
	/*Begin IDopeSheetTrack Interface*/
	virtual TSharedRef<SWidget> MakeTrackTimelineWidget(TSharedPtr<FDopeSheetTrackViewModel> Shared) const override;
	virtual void                DroppedAssetsOnTrack(TArray<FAssetData> AssetArr) override;
	
	virtual const FText        GetTrackName() const override;
	virtual const FLinearColor GetTrackColor() const override;
	virtual FSlateIcon         GetTrackIcon() const override;
	/*End IDopeSheetTrack Interface*/

	/** Anim segments are laid out back to back, so their times follow the chain rather than being
	 *  authored — a group move would dirty them without moving anything on screen. */
	virtual bool CanMoveSegmentsFreely() const override { return false; }
	
	
	
	UPROPERTY(EditAnywhere, Category = "Settings| Default Blend")
	FMontageBlendSettings BlendInSettings;
	
	UPROPERTY(EditAnywhere, Category = "Settings| Default Blend")
	FMontageBlendSettings BlendOutSettings;
	
	UPROPERTY(EditAnywhere, Category = "Settings| Default Blend")
	float InBlendOutTriggerTime = -1.f;

	float GetDuration() { return MontageDuration;}
	float MontageDuration = 0.f;
};


#endif