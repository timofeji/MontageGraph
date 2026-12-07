// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "MontageGraph/Collision/MotionCollisionBank.h"
#include "MontageTrack_CollisionCache.generated.h"


class UAnimMontage;
class USkeletalMesh;
class UMontageGraph;
struct FMGAdaptiveSampling;



#if WITH_EDITOR
/**
 * One collision window on a montage node: WHEN the strike is live and WHAT it follows.  Never what it is
 * shaped like — that is the weapon's physics asset, or the fighter's own for a fist or a foot.
 */
UCLASS()
class MONTAGEGRAPHEDITOR_API UMotionTrackCollisionSegment : public UDopeSheetTrackSegment
{
	GENERATED_BODY()

public:
	UMotionTrackCollisionSegment();

	/**
	 * Which montage slot this window is timed against.  A montage's slots each run their own timeline from
	 * zero; empty falls back to the montage's first slot.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collision")
	FName SlotName = FName("DefaultSlot");

	/** The bone or socket the window follows: weapon_r for a weapon, hand_l or foot_r for an unarmed strike. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collision", meta = (DisplayName = "Mount"))
	FName SocketToSample = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collision")
	TEnumAsByte<ECollisionChannel> TraceChannel = ECC_Visibility;

	/**
	 * Which of the wielder's bodies this window sweeps, matched hierarchically: Weapon.Body sweeps every
	 * weapon body, Weapon.Body.Head only the head.  When the wielder holds nothing that matches, their own
	 * bodies on the mount sweep instead.  Set the graph's Preview Body Provider to see a real weapon here.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collision")
	FGameplayTag BodyTag;

	/**
	 * The mount's pose at one montage time, as the bake records it: root-relative component space on Mesh,
	 * with the pivot, chain-root and aim-chain bones the runtime posture needs.  THE sampling rule — the bake
	 * and the montage-graph viewport both call it, so the preview always shows what was baked.
	 */
	bool EvaluateSample(const UAnimMontage& Montage, const USkeletalMesh* Mesh, float MontageTime, FMGStrikeSample& Out) const;

	/**
	 * The aim chain a sample records on Mesh (or Montage's skeleton): the anim graph's aim solver's chain, from
	 * the pivot bone up to the last joint something else hangs off.  Empty where it cannot be found.
	 */
	static TArray<FName> FindAimChain(const UAnimMontage& Montage, const USkeletalMesh* Mesh);

	/** Every sample the bake would record for this window, in time order (MGStrike::SampleAdaptively). */
	void BuildSamples(const UAnimMontage& Montage, const USkeletalMesh* Mesh, TArray<FMGStrikeSample>& OutSamples) const;

	/** The project's sampling bounds (UMontageGraphEditorSettings). */
	static FMGAdaptiveSampling GetSamplingSettings();

private:
	/** EvaluateSample with the aim chain found once for a whole window. */
	bool EvaluateSample(const UAnimMontage& Montage, const USkeletalMesh* Mesh, float MontageTime,
	                    TConstArrayView<FName> AimChain, FMGStrikeSample& Out) const;
};


UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrack_CollisionCache : public UDopeSheetTrackBase
{
public:
	GENERATED_BODY()
	UMontageTrack_CollisionCache(const FObjectInitializer& ObjectInitializer);


	virtual UObject* GenerateNewDataAsset(UObject* Outer, FName Name) override;

	virtual void BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
	                        UMontageGraph* OwnerGraph, const FString& DisplayName) override;

	/**
	 * Empty the tracer bank so a partial re-bake does not append a second copy of every sweep.  All collision
	 * tracks of a node share one bank; BakeTracks re-bakes every track of this class together.
	 */
	virtual void UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData) override;

	 virtual UDopeSheetTrackSegment* MakeSegment() override;

	/*Begin IDopeSheetTrack Interface*/
	virtual const FText        GetTrackName() const override;
	virtual const FLinearColor GetTrackColor() const override;
	virtual FSlateIcon   GetTrackIcon() const override;
	/*End IDopeSheetTrack Interface*/

};

#endif
