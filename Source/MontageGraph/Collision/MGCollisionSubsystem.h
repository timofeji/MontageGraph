// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "EngineDefines.h"
#include "Engine/HitResult.h"
#include "GameplayTagContainer.h"
#include "MGCollisionBody.h"
#include "MGCollisionDebug.h"
#include "Subsystems/WorldSubsystem.h"

#include "MGCollisionSubsystem.generated.h"

class UMGCollisionDebugComponent;
class UMontageGraphComponent;
class UPrimitiveComponent;

DECLARE_STATS_GROUP(TEXT("MontageGraph Collision"), STATGROUP_MGCollision, STATCAT_Advanced);

/**
 * Where one body of one strike travelled during this tick, for the strike-vs-strike pass.  Plain values:
 * a volume is dead once the tick that filed it ends.
 */
struct FMGStrikeVolume
{
	TWeakObjectPtr<UMontageGraphComponent> Owner;

	/** The body's own tag (finer than its window's when a parent tag matched several bodies). */
	FGameplayTag BodyTag;

	int32 SegmentIndex = INDEX_NONE;

	/** Body centre at the start and end of this tick's sweep, in world space. */
	FVector StartLocation = FVector::ZeroVector;
	FVector EndLocation   = FVector::ZeroVector;

	/** Tick phase (0..1) of those two ends — where in the tick the sweep began and ended. */
	float StartTau = 0.f;
	float EndTau   = 1.f;

	/** Body orientation at the leading pose.  Debug drawing only — the contact test is rotation-free. */
	FQuat EndRotation = FQuat::Identity;

	FCollisionShape Shape;

	/** Radius of the sphere enclosing Shape about its centre.  This is what the contact test sweeps. */
	float BoundingRadius = 0.f;
};

/** Two strikes' bodies came within reach of each other during one tick. */
struct FMGStrikeContact
{
	const FMGStrikeVolume* Ours   = nullptr;
	const FMGStrikeVolume* Theirs = nullptr;

	/** Midpoint of the two bodies' closest approach over the tick. */
	FVector ImpactPoint = FVector::ZeroVector;
};

/**
 * One linear piece of one collision window's path this tick: the mount at two consecutive poses.  Every body
 * of the window rides it.  A window's tick is a polyline of these, from exactly where the last tick left off
 * to exactly the current montage time, through every baked sample in between.
 */
struct FMGStrikeStep
{
	int32 Strike  = INDEX_NONE;
	int32 Segment = INDEX_NONE;

	FTransform MountA = FTransform::Identity;
	FTransform MountB = FTransform::Identity;

	/** Montage alpha of the two ends: bank data, identical on every machine for the same piece of swing. */
	float AlphaA = 0.f;
	float AlphaB = 0.f;

	/** Tick phase (0..1) of the two ends, the clock every strike's events are ordered by. */
	float TauA = 0.f;
	float TauB = 0.f;
};

/** One body of one window, and the steps it sweeps this tick. */
struct FMGBodyJob
{
	int32 Strike = INDEX_NONE;
	int32 Segment = INDEX_NONE;

	FMGResolvedBody Body;
	TEnumAsByte<ECollisionChannel> Channel = ECC_Visibility;

	int32 FirstStep = 0;
	int32 NumSteps  = 0;

	/** Everything this job's sweeps can reach. */
	FBox Region = FBox(ForceInit);
};

/** A scene or target hit found by the parallel pass, waiting for its turn. */
struct FMGStrikeHit
{
	int32 Job  = INDEX_NONE;
	int32 Step = INDEX_NONE;
	float Tau  = 0.f;
	FHitResult Hit;
};

/** One strike's share of a tick. */
struct FMGStrikeRecord
{
	TWeakObjectPtr<UMontageGraphComponent> Strike;

	/** UMontageGraphComponent::CollisionSweepGeneration when the strike was prepared.  An event dispatched
	 *  after something re-armed or disarmed the strike is stale and is dropped. */
	uint32 Generation = 0;

	FCollisionQueryParams QueryParams;

	/** The actors QueryParams ignores, kept as pointers for the target pass (the params only hold ids). */
	TArray<const AActor*, TInlineAllocator<8>> IgnoredActors;

	/** Tie-break between strikes whose events share a moment: stable for the strike's lifetime. */
	uint32 OrderKey = 0;

	/** This strike's steps are contiguous: [FirstStep, FirstStep + NumSteps). */
	int32 FirstStep = 0;
	int32 NumSteps  = 0;
};

/** Two volumes of two different strikes that met, and when. */
struct FMGContactEvent
{
	int32 VolumeA = INDEX_NONE;
	int32 VolumeB = INDEX_NONE;
	float Tau = 0.f;
	FVector ImpactPoint = FVector::ZeroVector;
};

/** Everything one tick's strikes produced, before any of it is acted on. */
struct FMGStrikeTick
{
	TArray<FMGStrikeRecord> Strikes;
	TArray<FMGStrikeStep>   Steps;
	TArray<FMGBodyJob>      Jobs;
	TArray<FMGStrikeVolume> Volumes;

	void Reset()
	{
		Strikes.Reset();
		Steps.Reset();
		Jobs.Reset();
		Volumes.Reset();
	}
};

/**
 * A primitive the solver tests directly instead of through the physics scene — a fighter's hit capsules.
 *
 * Hundreds of fighters means hundreds of capsules that move every frame; leaving them to the scene query made
 * every sweep pay the broadphase for all of them.  Registered targets live in a uniform grid rebuilt once a
 * tick and are swept against one at a time (UPrimitiveComponent::SweepComponent: the same narrowphase, exact).
 * While registered, the component ignores the channel in the scene, so nothing can hit it twice.
 */
struct FMGStrikeTarget
{
	TWeakObjectPtr<UPrimitiveComponent> Component;
	TEnumAsByte<ECollisionChannel> Channel = ECC_Visibility;

	/** The component's own response to Channel before registration, restored on unregister. */
	TEnumAsByte<ECollisionResponse> OriginalResponse = ECR_Block;
};

/**
 * The one place every live strike is evaluated, once per frame, in stages:
 *
 *   1. PREPARE   (game thread) every strike: its effect windows, then the polyline each collision window
 *                travels this tick, its bodies, its contact volumes.  Pure description — nothing is hit yet.
 *   2. QUERY     (parallel) every body job: one prefilter overlap over its region, then its steps against the
 *                physics scene (world geometry) and against the registered targets in the job's cells.
 *   3. ORDER     every hit and every strike-vs-strike contact, by the moment inside the tick it happened.
 *   4. DISPATCH  (game thread) in that order.  An event whose strike was re-armed or disarmed by an earlier
 *                one is dropped, so a blade that stopped on a wall at 0.3 of the tick never reaches the
 *                fighter it would have met at 0.6, and a clash at 0.2 pre-empts both blows it interrupted.
 *
 * The verdicts depend only on what happened when, never on which fighter registered first.
 *
 * Ticks right after TG_PostPhysics (where FTickableGameObjects run): the poses it reads were finalised
 * earlier in the frame.  Also owns the world's collision debug (MontageGraph.ShowCollisionTracers).
 */
UCLASS()
class MONTAGEGRAPH_API UMGCollisionSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UMGCollisionSubsystem* Get(const UWorld* World);

	/** Idempotent.  Called when a link arms; the strike is evaluated from the next solver tick. */
	void RegisterStrike(UMontageGraphComponent* Strike);

	/** Idempotent, and safe from inside a strike's own dispatch. */
	void UnregisterStrike(const UMontageGraphComponent* Strike);

	bool IsStrikeRegistered(const UMontageGraphComponent* Strike) const;

	/**
	 * Test Component against strikes on Channel directly rather than through the scene.  Idempotent.  The
	 * component stops responding to Channel in the scene until it is unregistered.
	 */
	void RegisterTarget(UPrimitiveComponent* Component, ECollisionChannel Channel);
	void UnregisterTarget(UPrimitiveComponent* Component);

	/**
	 * Sweep one shape against the targets registered on Channel -- the fighters' hit capsules, which a scene query
	 * on that channel no longer sees -- for something that is not a strike yet must reach fighters exactly as a
	 * blade does: a thrown weapon.  The earliest blocking hit whose component Accept allows, or false.
	 *
	 * Walks the target list rather than the grid, which only exists inside Solve.
	 */
	bool SweepTargets(FHitResult& OutHit, const FVector& Start, const FVector& End, const FQuat& Rotation,
	                  const FCollisionShape& Shape, ECollisionChannel Channel,
	                  TFunctionRef<bool(const UPrimitiveComponent& Target)> Accept) const;

	/**
	 * Run one solver pass now.  Tick calls this; tests call it directly with a chosen strike set, so the
	 * ordering and the target pass can be proven without a world clock.
	 */
	void Solve();

#if UE_ENABLE_DEBUG_DRAWING
	FMGCollisionDebugDraw* GetDebugDraw();
	FMGCollisionDebugDraw* AcquireDebugDraw();
#endif

	// ── FTickableGameObject ───────────────────────────────────────────────────
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;

	virtual void Deinitialize() override;

private:
	/** Registration order.  Weak: a component torn down mid-strike simply drops out. */
	TArray<TWeakObjectPtr<UMontageGraphComponent>> Strikes;

	TArray<FMGStrikeTarget> Targets;

	/** Cell -> indices into Targets, rebuilt each pass. */
	TMap<FIntVector, TArray<int32, TInlineAllocator<4>>> TargetCells;

	FMGStrikeTick Pass;

	void BuildTargetGrid();
	void QueryJob(int32 JobIndex, TArray<FMGStrikeHit>& OutHits) const;
	void FindContacts(TArray<FMGContactEvent>& OutContacts) const;

	UPROPERTY(Transient)
	TObjectPtr<UMGCollisionDebugComponent> DebugComponent;

#if UE_ENABLE_DEBUG_DRAWING
	TUniquePtr<FMGCollisionDebugDraw> DebugDraw;
	int32 LastDebugLevel = 0;
	void FlushDebug();
#endif
};
