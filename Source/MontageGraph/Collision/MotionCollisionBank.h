// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/EngineTypes.h"
#include "GameplayTagContainer.h"

#include "MotionCollisionBank.generated.h"

/**
 * One baked pose of a collision window: where the weapon mount was at one montage time.
 *
 * Everything is in the mesh's COMPONENT space with the root bone's own animation taken out, which is
 * exactly the frame the character renders in at runtime: root motion is extracted onto the capsule, so
 * the mesh root stays at its reference pose and the capsule carries the travel.  Composing a sample
 * with the live mesh component transform therefore puts it where the rendered mount is, with no bone
 * read (see MGStrike::MountWorld).
 */
USTRUCT()
struct MONTAGEGRAPH_API FMGStrikeSample
{
	GENERATED_BODY()

	/** Montage seconds.  Samples are NOT evenly spaced: the bake bisects wherever the mount moves fast. */
	UPROPERTY()
	float Time = 0.f;

	/** The mount (FCollisionSweepSegment::Mount), root-relative component space. */
	UPROPERTY()
	FVector Location = FVector::ZeroVector;

	UPROPERTY()
	FQuat Rotation = FQuat::Identity;

	/** The aim pivot bone at this time, same space.  Aim posture rotates the mount about this point. */
	UPROPERTY()
	FVector Pivot = FVector::ZeroVector;

	/**
	 * The upper body's blend-root bone at this time, same space.  Whatever share of the legs locomotion owns
	 * (the anim graph's lower-body blend) moves the whole upper body by the difference between the
	 * locomotion pose's blend root and this one — which is what a crouch under an attack is.
	 */
	UPROPERTY()
	FVector ChainRoot = FVector::ZeroVector;

	/**
	 * ChainRoot averaged over the sample's whole collision window, same space.  Under a layered attack the drawn
	 * blend root follows part of the clip's own blend-root motion about this (FMGStrikePosture::ChainRootFollow).
	 * Derived from the window's samples (UCollisionTracerBank::DeriveWindowChainRoots); zero: unknown.
	 */
	UPROPERTY()
	FVector3f WindowChainRoot = FVector3f::ZeroVector;

	/** The most aim-chain joints a sample records. */
	static constexpr int32 MaxAimJoints = 8;

	/**
	 * The aim chain at this time, same space: the pivot first, then each joint up to the one the arms hang off.
	 * The anim graph's aim solver turns each of these by its share of the aim about itself, so the arms land
	 * where MGStrike::AimChainMotion puts them, not where a rigid turn about the pivot would.  Zero joints: a
	 * version-2 bake, which turns rigidly about Pivot.
	 */
	UPROPERTY()
	uint8 AimJointCount = 0;

	UPROPERTY()
	FVector3f AimJoints[MaxAimJoints];

	FMGStrikeSample()
	{
		for (FVector3f& Joint : AimJoints)
		{
			Joint = FVector3f::ZeroVector;
		}
	}

	TConstArrayView<FVector3f> GetAimJoints() const
	{
		return TConstArrayView<FVector3f>(AimJoints, FMath::Min<int32>(AimJointCount, MaxAimJoints));
	}
};

/** One collision window of a node, as baked. */
USTRUCT()
struct MONTAGEGRAPH_API FCollisionSweepSegment
{
	GENERATED_BODY()

	/**
	 * Which of the wielder's bodies this window sweeps — a QUERY, matched hierarchically
	 * (MGCollision::GatherMatchingBodies).  Weapon.Body sweeps every weapon body; Weapon.Body.Head only
	 * the head.  When nothing the wielder holds matches, the wielder's OWN bodies on the mount bone sweep
	 * instead (a fist, a foot).
	 */
	UPROPERTY()
	FGameplayTag BodyTag;

	/** The bone or socket the window follows (weapon_r, hand_l, foot_r). */
	UPROPERTY()
	FName Mount = NAME_None;

	/** Montage seconds, inclusive. */
	UPROPERTY()
	float StartTime = 0.f;

	UPROPERTY()
	float EndTime = 0.f;

	UPROPERTY()
	int32 SampleOffset = 0;

	UPROPERTY()
	int32 SampleCount = 0;

	UPROPERTY()
	TEnumAsByte<ECollisionChannel> TraceChannel = ECC_Visibility;

	FORCEINLINE bool ContainsTime(const float Time) const { return Time >= StartTime && Time <= EndTime; }
};

/**
 * Every collision window of one montage-graph node, baked.
 *
 * Version 3 adds the aim chain to each sample.  A version-2 bank still sweeps, its aim turned rigidly about
 * the pivot, which puts the weapon a few centimetres off the drawn one at a steep aim until it is re-baked.
 * A version-1 bank stored socket positions minus a root location, with component-space rotation and an
 * implied even spacing; none of that survives, and it is refused at load (it would sweep somewhere plausible
 * but wrong).  Re-bake the owning graph.
 */
UCLASS()
class MONTAGEGRAPH_API UCollisionTracerBank : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FMGStrikeSample> Samples;

	UPROPERTY()
	TArray<FCollisionSweepSegment> Segments;

	/** The montage's play length when baked, so callers holding a normalized alpha can find a time. */
	UPROPERTY()
	float MontageLength = 0.f;

	static constexpr int32 CurrentBankVersion = 3;

	/** The oldest bake that still sweeps where the weapon is (see the class comment). */
	static constexpr int32 OldestSweepableBankVersion = 2;

	UPROPERTY()
	int32 BankVersion = 0;

	/** False for a bank from a bake too old to sweep (or an empty one): it must not be swept. */
	FORCEINLINE bool IsCurrent() const
	{
		return BankVersion >= OldestSweepableBankVersion && BankVersion <= CurrentBankVersion && !Samples.IsEmpty();
	}

	/** Baked before the current version, sweepable or not: re-bake the owning graph. */
	FORCEINLINE bool IsStale() const { return BankVersion != CurrentBankVersion; }

	/** Stamp every sample with its window's mean chain root (FMGStrikeSample::WindowChainRoot).  Load and bake call it. */
	void DeriveWindowChainRoots();

	FORCEINLINE float AlphaToTime(const float Alpha) const { return Alpha * MontageLength; }
	FORCEINLINE float TimeToAlpha(const float Time) const
	{
		return MontageLength > UE_SMALL_NUMBER ? Time / MontageLength : 0.f;
	}

	// ── Runtime query API ─────────────────────────────────────────────────────

	/** Every segment whose time range contains Time.  Segments are sorted by StartTime. */
	void GetActiveSegmentIndices(float Time, TArray<int32>& OutActiveIndices) const;

	FORCEINLINE TConstArrayView<FMGStrikeSample> GetSegmentSamples(const FCollisionSweepSegment& Segment) const
	{
		return TConstArrayView<FMGStrikeSample>(Samples.GetData() + Segment.SampleOffset, Segment.SampleCount);
	}

	/**
	 * The segment-local index of the last sample at or before Time (binary search), clamped to
	 * [0, SampleCount-1].
	 */
	static int32 FindSampleAtOrBefore(TConstArrayView<FMGStrikeSample> SegmentSamples, float Time);

	/** The segment's pose at Time, interpolated between its two bracketing samples and clamped to its range. */
	FMGStrikeSample SampleAt(const FCollisionSweepSegment& Segment, float Time) const;

	virtual void PostLoad() override;

#if WITH_EDITOR
	/** Drop every segment and sample, ready to be re-recorded from scratch. */
	void ResetBank();

	/** Open a new segment; pair with exactly one FinalizeSegment. */
	int32 BeginSegment();

	/** Append one sample to the open segment.  Times must increase. */
	void AppendSample(const FMGStrikeSample& Sample);

	/** Close the open segment, stamping everything but its sample range from MetaData. */
	void FinalizeSegment(int32 DescIndex, const FCollisionSweepSegment& MetaData);

	/** Sort segments by start time and check the flat array's integrity.  Call once after baking. */
	void SortAndValidate();
#endif
};


/** Per-segment sweep progress of one armed link. */
struct MONTAGEGRAPH_API FActiveSweepState
{
	/** Index into UCollisionTracerBank::Segments.  INDEX_NONE = uninitialised. */
	int32 SegmentIndex = INDEX_NONE;

	/**
	 * Montage time this segment has been swept up to.  Only moves forward; the sweep resumes from the
	 * exact pose it stopped at, part way between two samples if that is where the last tick ended.
	 * Negative until the first evaluation inside the window.
	 */
	float SweptUntil = -1.f;

	FORCEINLINE bool IsValid() const { return SegmentIndex != INDEX_NONE; }
	FORCEINLINE bool HasStarted() const { return SweptUntil >= 0.f; }

	void Initialize(const int32 InSegmentIndex)
	{
		SegmentIndex = InSegmentIndex;
		SweptUntil   = -1.f;
	}

	void Reset() { SweptUntil = -1.f; }
};
