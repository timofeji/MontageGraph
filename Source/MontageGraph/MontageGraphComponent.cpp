// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphComponent.h"

#include "MontageGraphGlobals.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameplayPrediction.h"
#include "MontageGraph.h"
#include "MontageGraphDelegates.h"
#include "Nodes/MGNode.h"
#include "Nodes/MGNode_Montage.h"

#include "AbilitySystemComponent.h"
#include "DisplayDebugHelpers.h"
#include "MontageGraphTypes.h"
#include "Engine/Canvas.h"
#include "GameFramework/HUD.h"
#include "Nodes/MGEdge.h"
#include "Collision/MotionCollisionBank.h"
#include "Collision/MontageGameplayEffectBank.h"
#include "Collision/MGCollisionSubsystem.h"
#include "Collision/MGCollisionBodyProvider.h"
#include "Collision/MGCollisionDebug.h"
#include "Engine/OverlapResult.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"

DEFINE_LOG_CATEGORY(LogMontageGraph);


DECLARE_STATS_GROUP(TEXT("MontageGraphComponent"), STATGROUP_MontageGraph, STATCAT_Advanced);

DECLARE_CYCLE_STAT(TEXT("MontageGraph - SearchGraph"),    STAT_SearchGraph,              STATGROUP_MontageGraph);
DECLARE_CYCLE_STAT(TEXT("MontageGraph - CollisionTick"),  STAT_MontageGraphCollisionTick, STATGROUP_MontageGraph);

// The collision debug's switches (MontageGraph.ShowCollisionTracers and friends) live with the debug
// itself, in Collision/MGCollisionDebug.cpp.  The sweep's own switches (MontageGraph.SweepPrefilter,
// MontageGraph.ParallelSweeps) live with the solver, in Collision/MGCollisionSubsystem.cpp.
// The diagnostic console commands (montagegraph.dump, .branches, .validate, .bodies) live in
// MontageGraphConsoleCommands.cpp.


// ─────────────────────────────────────────────────────────────────────────────
//  Constructor & Component lifecycle
// ─────────────────────────────────────────────────────────────────────────────

UMontageGraphComponent::UMontageGraphComponent()
{
	// The base has no TickComponent of its own — an armed link is evaluated by UMGCollisionSubsystem's
	// single tick.  Subclasses that need a per-frame update (a combat state machine, say) turn this back on in
	// their own constructor.
	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.TickGroup    = TG_PrePhysics;

	// UninitializeComponent unbinds what Init bound; the engine only calls it on a component that
	// asked to be initialized.
	bWantsInitializeComponent = true;

	// Not replicated: the base has no replicated state.  The server and the owning client each run the
	// sweep for themselves (see ActivateNode); a subclass that replicates state turns this on.
}

void UMontageGraphComponent::Init(UAnimInstance* AnimInstance)
{
	CachedAnimInstance = AnimInstance;

	if (!CachedAnimInstance.IsValid())
	{
		return;
	}

	CachedAnimInstance->OnMontageBlendingOut.RemoveAll(this);

	// No OnMontageStarted binding: arming is explicit (ActivateNode), not inferred from whatever
	// montage happened to start.
	CachedAnimInstance->OnMontageBlendingOut.AddDynamic(this, &ThisClass::OnMontageBlendingOut);

#if WITH_EDITOR
	FMontageGraphDelegates::OnGraphInitialized.Broadcast(this);

	// Bound from Init rather than BeginPlay: a preview component in the montage-graph editor is
	// initialised but never begins play, and it is the one that most needs to see a re-bake.
	if (!GraphRecompiledHandle.IsValid())
	{
		GraphRecompiledHandle = FMontageGraphDelegates::OnGraphRecompiled.AddUObject(
			this, &UMontageGraphComponent::HandleGraphRecompiled);
	}
#endif
}

#if WITH_EDITOR
void UMontageGraphComponent::HandleGraphRecompiled(UMontageGraph* RecompiledGraph)
{
	if (!Graph || RecompiledGraph != Graph)
	{
		return;
	}

	// Nothing armed: the next ActivateNode reads the new table anyway.
	if (!ActiveNodeId.IsValid())
	{
		return;
	}

	// By identity, never by the handle we are holding -- a full recompile renumbers CompiledNodes,
	// so that handle already names a different action by the time we get here.
	const FMGNodeHandle NewHandle = Graph->FindNode(ActiveNodeId);
	const FMGCompiledNode* Compiled = Graph->GetNode(NewHandle);

	if (!Compiled)
	{
		// The node was deleted or disconnected from every entry.  Drop cleanly rather than keep
		// sweeping a bank that no longer belongs to anything.
		UE_LOG(LogMontageGraph, Log,
			TEXT("[%s]: live node %s is gone from '%s' after a re-bake; clearing the link."),
			*GetFullNameSafe(this), *ActiveNodeId.ToString(EGuidFormats::Short), *GetNameSafe(Graph));
		ClearLink();
		return;
	}

	UAnimMontage* NewMontage = Compiled->Montage.Get();
	if (!NewMontage)
	{
		ClearLink();
		return;
	}

	// Re-arm at the position the montage is actually at.
	//
	// Not from zero: the sweep watermarks would replay every frame the swing has already passed and
	// hit everything a second time.  ActivateNode's own StartAlpha path does exactly this sync, so
	// re-running it is both the correct behaviour and the only copy of it.
	//
	// The montage object itself is refilled in place by the bake, so a montage already playing keeps
	// playing and simply picks up the new sections, notifies and length.
	float StartAlpha = -1.f;
	if (UAnimInstance* AnimInstance = GetAnimInstance())
	{
		const float Length = NewMontage->GetPlayLength();
		if (Length > SMALL_NUMBER)
		{
			StartAlpha = FMath::Clamp(AnimInstance->Montage_GetPosition(NewMontage) / Length, 0.f, 1.f);
		}
	}

	ActivateNode(NewHandle, NewMontage, StartAlpha);
}
#endif

void UMontageGraphComponent::UninitializeComponent()
{
	// Unbind what Init bound: OnMontageBlendingOut, which is what stops the collision sweep.  Super:: runs
	// unconditionally: an anim instance that has already gone away is a reason to skip the unbinds, never
	// a reason to skip component teardown.
	if (CachedAnimInstance.IsValid())
	{
		CachedAnimInstance->OnMontageBlendingOut.RemoveDynamic(this, &ThisClass::OnMontageBlendingOut);
	}

#if WITH_EDITOR
	if (GraphRecompiledHandle.IsValid())
	{
		FMontageGraphDelegates::OnGraphRecompiled.Remove(GraphRecompiledHandle);
		GraphRecompiledHandle.Reset();
	}
#endif

	Super::UninitializeComponent();
}

void UMontageGraphComponent::OnUnregister()
{
	// The solver holds a weak pointer and would drop a dead strike on its own, but an UNREGISTERED one is
	// still alive — and must not keep sweeping a world it has left.
	if (UMGCollisionSubsystem* Solver = UMGCollisionSubsystem::Get(GetWorld()))
	{
		Solver->UnregisterStrike(this);
	}

	Super::OnUnregister();
}

void UMontageGraphComponent::RegisterComponentTickFunctions(bool bRegister)
{
	Super::RegisterComponentTickFunctions(bRegister);

	// The owner ticks AFTER this component.  A subclass driving the montage (rate, position, hit
	// stop) must have written this frame's values before the owner ticks its mesh and evaluates the
	// anim graph — otherwise every write lands one frame late.
	AActor* Owner = GetOwner();
	if (bRegister && PrimaryComponentTick.bCanEverTick && Owner && Owner->CanEverTick())
	{
		Owner->PrimaryActorTick.AddPrerequisite(this, PrimaryComponentTick);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Strike frame, clock and bodies
//
//  The three answers a baked sample needs to become a place in the world (see MGStrikeKinematics.h).
//  None of them reads a bone: the frame is the mesh component's transform, the clock is the montage
//  position (or a deterministic timeline in a subclass), and the bodies come from physics assets.
// ─────────────────────────────────────────────────────────────────────────────

FMGStrikeFrame UMontageGraphComponent::GetStrikeFrame() const
{
	FMGStrikeFrame Frame;
	if (const UAnimInstance* AnimInstance = GetAnimInstance())
	{
		if (const USkeletalMeshComponent* Mesh = AnimInstance->GetSkelMeshComponent())
		{
			Frame.ComponentToWorld = Mesh->GetComponentTransform();
		}
	}
	return Frame;
}

float UMontageGraphComponent::GetStrikeMontageTime() const
{
	const UAnimInstance* AnimInstance = GetAnimInstance();
	return (AnimInstance && ActiveLink.Montage) ? AnimInstance->Montage_GetPosition(ActiveLink.Montage) : 0.f;
}

bool UMontageGraphComponent::IsStrikeAdvancing() const
{
	const UAnimInstance* AnimInstance = GetAnimInstance();
	return AnimInstance && ActiveLink.Montage && AnimInstance->Montage_GetPlayRate(ActiveLink.Montage) > 0.f;
}

TConstArrayView<FMGNamedCollisionBody> UMontageGraphComponent::GetSelfBodies(const FName Mount) const
{
	const UAnimInstance*          AnimInstance  = GetAnimInstance();
	const USkeletalMeshComponent* MeshComponent = AnimInstance ? AnimInstance->GetSkelMeshComponent() : nullptr;
	const USkeletalMesh*          Mesh          = MeshComponent ? MeshComponent->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh || Mount.IsNone())
	{
		return {};
	}

	// Rebuilt when the mesh changes (a runtime-generated mesh hands the component a new one).
	if (SelfBodyMesh.Get() != Mesh)
	{
		SelfBodyCache.Reset();
		SelfBodyMesh = Mesh;
	}

	if (const TArray<FMGNamedCollisionBody>* Cached = SelfBodyCache.Find(Mount))
	{
		return *Cached;
	}

	TArray<FMGNamedCollisionBody>& Bodies = SelfBodyCache.Add(Mount);
	MGCollision::GatherSelfBodies(*Mesh, MeshComponent->GetPhysicsAsset(), Mount, Bodies);
	return Bodies;
}

FTransform UMontageGraphComponent::GetMountWorldAt(const UCollisionTracerBank& Bank, const FCollisionSweepSegment& Segment,
                                                   const float Time, const FMGStrikeFrame& Frame)
{
	return MGStrike::MountWorld(Bank.SampleAt(Segment, Time), Frame);
}

FMontageSweepStep UMontageGraphComponent::ToSweepStep(const FMGStrikeStep& Step, const FGameplayTag& BodyTag)
{
	FMontageSweepStep Out;
	Out.SegmentIndex = Step.Segment;
	Out.AlphaA       = Step.AlphaA;
	Out.AlphaB       = Step.AlphaB;
	Out.WorldSocketA = Step.MountA;
	Out.WorldSocketB = Step.MountB;
	Out.BodyTag      = BodyTag;
	return Out;
}

bool UMontageGraphComponent::MakePriorSweepStep(const FMontageSweepStep& Step, FMontageSweepStep& OutPrior) const
{
	const UCollisionTracerBank* Bank = ActiveLink.TracerBank;
	if (!Bank || !Bank->Segments.IsValidIndex(Step.SegmentIndex))
	{
		return false;
	}

	const FCollisionSweepSegment&          Segment = Bank->Segments[Step.SegmentIndex];
	const TConstArrayView<FMGStrikeSample> Run     = Bank->GetSegmentSamples(Segment);
	const float                            TimeA   = Bank->AlphaToTime(Step.AlphaA);

	// The last baked sample strictly before the step's start.
	int32 Index = UCollisionTracerBank::FindSampleAtOrBefore(Run, TimeA);
	if (Run.IsValidIndex(Index) && Run[Index].Time >= TimeA - UE_KINDA_SMALL_NUMBER)
	{
		--Index;
	}
	if (!Run.IsValidIndex(Index))
	{
		return false;
	}

	OutPrior              = Step;
	OutPrior.AlphaA       = Bank->TimeToAlpha(Run[Index].Time);
	OutPrior.AlphaB       = Step.AlphaA;
	OutPrior.WorldSocketA = MGStrike::MountWorld(Run[Index], GetStrikeFrame());
	OutPrior.WorldSocketB = Step.WorldSocketA;
	return true;
}

// ─────────────────────────────────────────────────────────────────────────────
//  PrepareStrike — stage 1 of a solver pass (UMGCollisionSubsystem::Solve)
//
//  Gating:
//   - The clock is GetStrikeMontageTime, never accumulated wall time: windups stretch, charges hold at
//     rate 0, charged releases start mid-montage.
//   - Nothing sweeps while the montage is not moving forward (a charge hold, or a rewind pulling the blade
//     back through what the forward pass already resolved).
//   - A montage that has gone, or played out, takes the strike off the solver after this last pass.
//
//  Never skipping:
//   - EVERY window that has started and not finished is swept, not just the ones containing the current
//     time.  A short window that opened and closed between two ticks (a 20 ms jab at 30 Hz) is swept whole.
//   - Each window resumes from the exact time it stopped at and sweeps to the exact current time, through
//     every baked sample between.  The leading pose is where the animation is, not the sample before it.
//   - Each pose is placed with the frame interpolated to its own moment within the tick.
// ─────────────────────────────────────────────────────────────────────────────

void UMontageGraphComponent::PrepareStrike(FMGStrikeTick& Pass, const int32 StrikeIndex, UMGCollisionSubsystem& Solver)
{
	SCOPE_CYCLE_COUNTER(STAT_MontageGraphCollisionTick);

	Pass.Strikes[StrikeIndex].Generation = CollisionSweepGeneration;
	Pass.Strikes[StrikeIndex].FirstStep  = Pass.Steps.Num();

	UAnimInstance* const AnimInstance = GetAnimInstance();
	UAnimMontage* const  Montage      = ActiveLink.Montage;
	if (!AnimInstance || !Montage || Montage->GetPlayLength() <= SMALL_NUMBER)
	{
		return;
	}

	if (!AnimInstance->Montage_IsActive(Montage))
	{
		Solver.UnregisterStrike(this);
		return;
	}

	const float MontageLength = Montage->GetPlayLength();
	const float Now           = FMath::Clamp(GetStrikeMontageTime(), 0.f, MontageLength);
	const bool  bAdvancing    = IsStrikeAdvancing();

	// Played out: this is the last pass, and what it owes is still swept.  Dropped first so a hit that
	// re-arms the link (a combo launched off the impact) re-registers rather than being torn down after.
	if (Now >= MontageLength)
	{
		Solver.UnregisterStrike(this);
	}

	if (!bAdvancing)
	{
		ActiveLink.LastStrikeTime  = Now;
		ActiveLink.LastStrikeFrame = GetStrikeFrame();
		return;
	}

	const uint32 Generation = CollisionSweepGeneration;
	TickGameplayEffects(Now / MontageLength);
	if (CollisionSweepGeneration != Generation)
	{
		return;
	}

	const FMGStrikeFrame FrameNow = GetStrikeFrame();

	// A forward jump BACK in time is a new pass over the montage (a loop, a section jump): everything it
	// touched before may be touched again.
	if (ActiveLink.LastStrikeTime > Now + UE_KINDA_SMALL_NUMBER)
	{
		for (FActiveSweepState& State : ActiveLink.ActiveSweepStates)
		{
			State.Reset();
		}
		ActorIntersectionMap.Reset();
#if !UE_BUILD_SHIPPING
		DebugHitSegments.Init(false, DebugHitSegments.Num());
#endif
		ActiveLink.LastStrikeTime = -1.f;
	}

	const bool           bHasPrevious = ActiveLink.LastStrikeTime >= 0.f;
	FMGStrikeFrameSpan   Span;
	Span.Begin     = bHasPrevious ? ActiveLink.LastStrikeFrame : FrameNow;
	Span.BeginTime = bHasPrevious ? ActiveLink.LastStrikeTime : Now;
	Span.End       = FrameNow;
	Span.EndTime   = Now;

	ActiveLink.LastStrikeTime  = Now;
	ActiveLink.LastStrikeFrame = FrameNow;

	const UCollisionTracerBank* Bank = ActiveLink.TracerBank;
	if (!Bank || !Bank->IsCurrent())
	{
		return;
	}

	// ── Which windows owe a sweep, and over what ──────────────────────────────
	struct FRange
	{
		int32 Segment;
		float From;
		float To;
	};
	TArray<FRange, TInlineAllocator<8>> Ranges;
	for (int32 SegIdx = 0; SegIdx < Bank->Segments.Num(); ++SegIdx)
	{
		const FCollisionSweepSegment& Seg   = Bank->Segments[SegIdx];
		FActiveSweepState*            State = ActiveLink.GetSweepState(SegIdx);
		if (Seg.StartTime > Now)
		{
			break; // sorted by start
		}
		if (!State || Seg.SampleCount < 2)
		{
			continue;
		}

		const float From = State->HasStarted() ? FMath::Max(State->SweptUntil, Seg.StartTime) : Seg.StartTime;
		const float To   = FMath::Min(Now, Seg.EndTime);
		if (To <= From)
		{
			continue;
		}
		Ranges.Add({ SegIdx, From, To });
		State->SweptUntil = To;
	}

	if (Ranges.IsEmpty())
	{
		return;
	}

	// The first pass after arming has no previous frame: hold this one, and spread the tick phase over the
	// earliest time owed so events still order within the strike.
	if (!bHasPrevious)
	{
		for (const FRange& Range : Ranges)
		{
			Span.BeginTime = FMath::Min(Span.BeginTime, Range.From);
		}
	}

	const float TickSpan = Span.EndTime - Span.BeginTime;
	const auto  TauAt    = [&Span, TickSpan](const float Time)
	{
		return TickSpan > UE_SMALL_NUMBER ? FMath::Clamp((Time - Span.BeginTime) / TickSpan, 0.f, 1.f) : 1.f;
	};

	FMGStrikeRecord& Record = Pass.Strikes[StrikeIndex];
	Record.QueryParams = FCollisionQueryParams(SCENE_QUERY_STAT(UMontageGraphComponent), /*bTraceComplex=*/false);
	Record.QueryParams.bReturnPhysicalMaterial = true;
	TraceActorsToIgnore.RemoveAllSwap([](const TWeakObjectPtr<AActor>& Ignored) { return !Ignored.IsValid(); });
	for (const TWeakObjectPtr<AActor>& Ignored : TraceActorsToIgnore)
	{
		Record.QueryParams.AddIgnoredActor(Ignored.Get());
		Record.IgnoredActors.Add(Ignored.Get());
	}
	// The strike's own bodies sit inside the owner's capsule and mesh: never report the owner as a hit.
	if (AActor* Owner = GetOwner(); Owner && !TraceActorsToIgnore.Contains(Owner))
	{
		Record.QueryParams.AddIgnoredActor(Owner);
		Record.IgnoredActors.Add(Owner);
	}
	GatherStrikeIgnoredComponents(Record.QueryParams);

	const bool bWantsContacts = WantsStrikeContacts();

#if UE_ENABLE_DEBUG_DRAWING
	FMGCollisionDebugDraw* const Debug      = Solver.GetDebugDraw();
	const FMGCollisionDebugStyle DebugStyle = MGCollisionDebug::GetGameStyle();
#endif

	TArray<FMGStrikeSample, TInlineAllocator<32>> Points;
	for (const FRange& Range : Ranges)
	{
		const FCollisionSweepSegment&          Seg = Bank->Segments[Range.Segment];
		const TConstArrayView<FMGStrikeSample> Run = Bank->GetSegmentSamples(Seg);

		// The polyline: the exact pose at From, every baked sample strictly between, the exact pose at To.
		Points.Reset();
		Points.Add(Bank->SampleAt(Seg, Range.From));
		for (int32 k = UCollisionTracerBank::FindSampleAtOrBefore(Run, Range.From) + 1; k < Run.Num() && Run[k].Time < Range.To; ++k)
		{
			if (Run[k].Time > Range.From)
			{
				Points.Add(Run[k]);
			}
		}
		Points.Add(Bank->SampleAt(Seg, Range.To));

		const int32 FirstStep = Pass.Steps.Num();
		FTransform  PreviousMount = MGStrike::MountWorld(Points[0], Span.At(Points[0].Time));
		for (int32 k = 1; k < Points.Num(); ++k)
		{
			const FTransform Mount = MGStrike::MountWorld(Points[k], Span.At(Points[k].Time));

			FMGStrikeStep& Step = Pass.Steps.AddDefaulted_GetRef();
			Step.Strike  = StrikeIndex;
			Step.Segment = Range.Segment;
			Step.MountA  = PreviousMount;
			Step.MountB  = Mount;
			Step.AlphaA  = Points[k - 1].Time / MontageLength;
			Step.AlphaB  = Points[k].Time / MontageLength;
			Step.TauA    = TauAt(Points[k - 1].Time);
			Step.TauB    = TauAt(Points[k].Time);

			PreviousMount = Mount;
		}
		const int32 NumSteps = Pass.Steps.Num() - FirstStep;
		if (NumSteps <= 0)
		{
			continue;
		}

		// ── Bodies ───────────────────────────────────────────────────────────
		GatherCollisionBodies(Seg, SegmentBodies);
		for (const FMGResolvedBody& Resolved : SegmentBodies)
		{
			FMGBodyJob& Job = Pass.Jobs.AddDefaulted_GetRef();
			Job.Strike    = StrikeIndex;
			Job.Segment   = Range.Segment;
			Job.Body      = Resolved;
			Job.Channel   = Seg.TraceChannel;
			Job.FirstStep = FirstStep;
			Job.NumSteps  = NumSteps;

			FVector     First = FVector::ZeroVector, Last = FVector::ZeroVector;
			FQuat       LastRotation = FQuat::Identity;
			float       Scale = 1.f;
			const FQuat BodyRotation = Resolved.Body.LocalRotation.Quaternion();
			for (int32 s = FirstStep; s < FirstStep + NumSteps; ++s)
			{
				const FMGStrikeStep& Step = Pass.Steps[s];
				FVector A, B;
				FQuat   RotA, RotB;
				MGStrike::BodyWorld(Step.MountA, Resolved.Body, BodyRotation, A, RotA, Scale);
				MGStrike::BodyWorld(Step.MountB, Resolved.Body, BodyRotation, B, RotB, Scale);
				Job.Region += A;
				Job.Region += B;
				if (s == FirstStep)
				{
					First = A;
				}
				Last         = B;
				LastRotation = RotB;

#if UE_ENABLE_DEBUG_DRAWING
				if (Debug)
				{
					MGCollisionDebug::AddSweep(Debug->Frame(MGCollisionDebug::GetTrailSeconds()),
						Resolved.Body.MakeCollisionShape(Scale), A, RotA, B, RotB,
						MGCollisionDebug::Tone(EMGCollisionTone::Live), DebugStyle);
				}
#endif
			}
			const float Bound = Resolved.Body.GetBoundingRadius() * Scale;
			Job.Region = Job.Region.ExpandBy(Bound);

			// Where this body went this tick, for the strike-vs-strike pass.
			if (bWantsContacts)
			{
				FMGStrikeVolume& Volume = Pass.Volumes.AddDefaulted_GetRef();
				Volume.Owner          = this;
				Volume.BodyTag        = Resolved.Tag;
				Volume.SegmentIndex   = Range.Segment;
				Volume.StartLocation  = First;
				Volume.EndLocation    = Last;
				Volume.StartTau       = Pass.Steps[FirstStep].TauA;
				Volume.EndTau         = Pass.Steps[FirstStep + NumSteps - 1].TauB;
				Volume.EndRotation    = LastRotation;
				Volume.Shape          = Resolved.Body.MakeCollisionShape(Scale);
				Volume.BoundingRadius = Bound;
			}
		}
	}

	Pass.Strikes[StrikeIndex].NumSteps = Pass.Steps.Num() - Pass.Strikes[StrikeIndex].FirstStep;
}

void UMontageGraphComponent::DispatchStrikeStep(const FMGStrikeTick& Pass, const FMGStrikeStep& Step)
{
	// Asked live, not at prepare: a cut that begins on a hit earlier this tick wants the rest of it.
	const UCollisionTracerBank* Bank = ActiveLink.TracerBank;
	if (bWantsCollisionSweepSteps && Bank && Bank->Segments.IsValidIndex(Step.Segment))
	{
		NotifyCollisionSweepStep(ToSweepStep(Step, Bank->Segments[Step.Segment].BodyTag));
	}
}

void UMontageGraphComponent::DispatchStrikeHit(const FMGStrikeTick& Pass, const FMGBodyJob& Job, const FMGStrikeStep& Step,
                                               const FHitResult& Hit)
{
	const uint32            Generation = CollisionSweepGeneration;
	const FMontageSweepStep SweepStep  = ToSweepStep(Step, Job.Body.Tag);

#if !UE_BUILD_SHIPPING
	if (DebugHitSegments.IsValidIndex(Step.Segment))
	{
		DebugHitSegments[Step.Segment] = true;
	}
#endif

#if UE_ENABLE_DEBUG_DRAWING
	if (UMGCollisionSubsystem* Solver = UMGCollisionSubsystem::Get(GetWorld()))
	{
		if (FMGCollisionDebugDraw* Debug = Solver->GetDebugDraw())
		{
			const FMGCollisionDebugStyle DebugStyle = MGCollisionDebug::GetGameStyle();
			FMGCollisionDebugFrame& HitFrame = Debug->Frame(MGCollisionDebug::GetHitSeconds());
			const FLinearColor HitColor = MGCollisionDebug::Tone(EMGCollisionTone::Hit);
			FVector Location;
			FQuat   Rotation;
			float   Scale;
			MGStrike::BodyWorld(Step.MountA, Job.Body.Body, Location, Rotation, Scale);
			MGCollisionDebug::AddOutline(HitFrame, Job.Body.Body.MakeCollisionShape(Scale), Hit.Location, Rotation, HitColor,
				DebugStyle.OutlineThickness);
			MGCollisionDebug::AddHit(HitFrame, Hit.ImpactPoint, Hit.ImpactNormal, HitColor, DebugStyle);
			if (DebugStyle.bLabels)
			{
				MGCollisionDebug::AddLabel(HitFrame, Hit.ImpactPoint, FString::Printf(TEXT("%s > %s"),
					*MGCollisionDebug::DescribeBody(Job.Body.Tag, Job.Body.bIsFallback), *GetNameSafe(Hit.GetActor())), HitColor);
			}
		}
	}
#endif

	const AActor* HitActor = Hit.GetActor();
	if (!HitActor)
	{
		NotifyCollisionSweepContact(SweepStep, Job.Body, Hit, false);
		return;
	}

	// Keyed by actor, not by body: a head and a haft passing through one fighter are one contact with them.
	FCollisionSweepIntersection& Intersection = ActorIntersectionMap.FindOrAdd(HitActor);
	Intersection.ContactPose.Role = Job.Body.bIsFallback ? FGameplayTag() : Job.Body.Tag;
	Intersection.ContactPose.Mount.Blend(Step.MountA, Step.MountB, Hit.Time);
	const float FrameSeconds = GetWorld()->GetDeltaSeconds();
	Intersection.ContactPose.MeasureVelocity(Step.MountA, Step.MountB, Hit.ImpactPoint, (Step.TauB - Step.TauA) * FrameSeconds);
	Intersection.ContactPose.Age = (1.f - FMath::Lerp(Step.TauA, Step.TauB, Hit.Time)) * FrameSeconds;
	const bool bFirstContact = !Intersection.Actor;
	if (bFirstContact)
	{
		Intersection.Actor          = HitActor;
		Intersection.InstigatingHit = Hit;
		BeginIntersection(Intersection, Hit, ResolveCollisionTag(Job.Body));
	}
	else
	{
		UpdateIntersection(Intersection, Hit);
	}

	if (CollisionSweepGeneration != Generation)
	{
		return;
	}
	NotifyCollisionSweepContact(SweepStep, Job.Body, Hit, bFirstContact);
}

#if UE_ENABLE_DEBUG_DRAWING
// ─────────────────────────────────────────────────────────────────────────────
//  DrawStrikeDebug
//
//  The live half of MontageGraph.ShowCollisionTracers: every window's bodies where the sweep has reached —
//  the animation's exact current pose, since the sweep now runs to it — and where they go next.
// ─────────────────────────────────────────────────────────────────────────────

void UMontageGraphComponent::DrawStrikeDebug(FMGCollisionDebugDraw& Draw) const
{
	const UCollisionTracerBank* Bank = ActiveLink.TracerBank;
	if (!Bank || !Bank->IsCurrent() || !ActiveLink.Montage)
	{
		return;
	}

	const FMGCollisionDebugStyle Style = MGCollisionDebug::GetGameStyle();
	FMGCollisionDebugFrame&      Out   = Draw.Frame();
	const FMGStrikeFrame         Frame = GetStrikeFrame();

	FMGResolvedBodyArray                  Bodies;
	TArray<FVector, TInlineAllocator<64>> Locations;
	TArray<FQuat, TInlineAllocator<64>>   Rotations;

	for (int32 SegIdx = 0; SegIdx < Bank->Segments.Num(); ++SegIdx)
	{
		const FCollisionSweepSegment& Seg   = Bank->Segments[SegIdx];
		const FActiveSweepState*      State = ActiveLink.GetSweepState(SegIdx);
		if (!State || !State->HasStarted() || State->SweptUntil >= Seg.EndTime)
		{
			continue;
		}

		const bool bWindowHit = DebugHitSegments.IsValidIndex(SegIdx) && DebugHitSegments[SegIdx];
		const FLinearColor Color = MGCollisionDebug::Tone(bWindowHit ? EMGCollisionTone::Hit : EMGCollisionTone::Live);
		const TConstArrayView<FMGStrikeSample> Run = Bank->GetSegmentSamples(Seg);

		GatherCollisionBodies(Seg, Bodies);
		for (const FMGResolvedBody& Resolved : Bodies)
		{
			const auto PoseAt = [&](const FMGStrikeSample& Sample, FVector& OutLocation, FQuat& OutRotation, float& OutScale)
			{
				MGStrike::BodyWorld(MGStrike::MountWorld(Sample, Frame), Resolved.Body, OutLocation, OutRotation, OutScale);
			};

			FVector Location;
			FQuat   Rotation;
			float   Scale = 1.f;
			PoseAt(Bank->SampleAt(Seg, State->SweptUntil), Location, Rotation, Scale);
			const FCollisionShape Shape = Resolved.Body.MakeCollisionShape(Scale);
			MGCollisionDebug::AddVolume(Out, Shape, Location, Rotation, Color, Style);

			if (Style.bForecast)
			{
				Locations.Reset();
				Rotations.Reset();
				Locations.Add(Location);
				Rotations.Add(Rotation);
				for (int32 k = UCollisionTracerBank::FindSampleAtOrBefore(Run, State->SweptUntil) + 1; k < Run.Num(); ++k)
				{
					float Ignored;
					PoseAt(Run[k], Locations.AddDefaulted_GetRef(), Rotations.AddDefaulted_GetRef(), Ignored);
				}
				if (Locations.Num() > 1)
				{
					MGCollisionDebug::AddForecast(Out, Shape, Locations, Rotations, MGCollisionDebug::Tone(EMGCollisionTone::Pending), Style);
				}
			}

			if (Style.bLabels)
			{
				MGCollisionDebug::AddLabel(Out, Location, FString::Printf(TEXT("%s - %s  %.2fs/%.2fs"),
					*GetNameSafe(GetOwner()), *MGCollisionDebug::DescribeBody(Resolved.Tag, Resolved.bIsFallback),
					State->SweptUntil, Seg.EndTime), Color);
			}
		}
	}
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
//  UpdateIntersection / BeginIntersection
// ─────────────────────────────────────────────────────────────────────────────

void UMontageGraphComponent::UpdateIntersection(const FCollisionSweepIntersection& Intersection,
                                                 const FHitResult&                  Hit)
{
	// Extension point.  Repeat contact with an actor already in the intersection map — the graph
	// itself has no opinion on it; only BeginIntersection broadcasts.  Override to react.
}

void UMontageGraphComponent::BeginIntersection(const FCollisionSweepIntersection& Intersection,
	const FHitResult&                                                             Hit, const FGameplayTag& CollisionTag)
{
	OnCollisionIntersection.Broadcast(Intersection, Hit, CollisionTag);
	OnCollisionHit.Broadcast(Hit, CollisionTag, const_cast<AActor*>(Intersection.Actor));
}

// ─────────────────────────────────────────────────────────────────────────────
//  GetCollisionVelocity
//
//  World displacement of the outermost body over the last baked step the sweep crossed, in the first
//  window that has one — for knockback proportional to how fast the blade was moving.
// ─────────────────────────────────────────────────────────────────────────────

const FVector UMontageGraphComponent::GetCollisionVelocity() const
{
	const UCollisionTracerBank* Bank = ActiveLink.TracerBank;
	if (!Bank || !Bank->IsCurrent())
	{
		return FVector::ZeroVector;
	}

	const FMGStrikeFrame Frame = GetStrikeFrame();
	for (int32 SegIdx = 0; SegIdx < Bank->Segments.Num(); ++SegIdx)
	{
		const FCollisionSweepSegment& Seg   = Bank->Segments[SegIdx];
		const FActiveSweepState*      State = ActiveLink.GetSweepState(SegIdx);
		if (!State || !State->HasStarted() || State->SweptUntil <= Seg.StartTime)
		{
			continue;
		}

		const TConstArrayView<FMGStrikeSample> Run = Bank->GetSegmentSamples(Seg);
		const int32 B = FMath::Max(UCollisionTracerBank::FindSampleAtOrBefore(Run, State->SweptUntil), 1);
		const int32 A = B - 1;
		if (!Run.IsValidIndex(B))
		{
			continue;
		}

		// Measured where the shape is: a long weapon's head travels a much wider arc than the hand.
		FMGResolvedBodyArray Bodies;
		GatherCollisionBodies(Seg, Bodies);
		if (Bodies.IsEmpty())
		{
			continue;
		}
		const FMGResolvedBody* Outermost = &Bodies[0];
		for (const FMGResolvedBody& Resolved : Bodies)
		{
			if (Resolved.Body.GetReach() > Outermost->Body.GetReach())
			{
				Outermost = &Resolved;
			}
		}

		FVector PosA, PosB;
		FQuat   RotA, RotB;
		float   Scale;
		MGStrike::BodyWorld(MGStrike::MountWorld(Run[A], Frame), Outermost->Body, PosA, RotA, Scale);
		MGStrike::BodyWorld(MGStrike::MountWorld(Run[B], Frame), Outermost->Body, PosB, RotB, Scale);
		return PosB - PosA;
	}

	return FVector::ZeroVector;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Trace-ignore list
// ─────────────────────────────────────────────────────────────────────────────

FMGNodeHandle UMontageGraphComponent::FindEntryNode(const FGameplayTag EntryTag) const
{
	return Graph ? Graph->FindEntry(EntryTag) : FMGNodeHandle();
}

FMGNodeHandle UMontageGraphComponent::K2_WalkGraph(const FMGNodeHandle Start, const FGameplayTagContainer& Tags) const
{
	return WalkGraph(Start, Tags);
}

bool UMontageGraphComponent::PlayNode(const FMGNodeHandle Node, const float PlayRate)
{
	UAnimInstance* AnimInstance = GetAnimInstance();
	UAnimMontage*  Montage      = GetNodeMontage(Node);
	if (!AnimInstance || !Montage)
	{
		UE_LOG(LogMontageGraph, Warning,
			TEXT("[%s]: PlayNode has no %s.  Call Init with the anim instance, and check the node has a resident montage."),
			*GetFullNameSafe(this), AnimInstance ? TEXT("montage") : TEXT("anim instance"));
		return false;
	}

	if (AnimInstance->Montage_Play(Montage, PlayRate) <= 0.f)
	{
		return false;
	}
	ActivateNode(Node, Montage, 0.f);
	return true;
}

void UMontageGraphComponent::SetTraceActorsToIgnore(const TArray<AActor*>& ActorsToIgnore)
{
	TraceActorsToIgnore.Reset(ActorsToIgnore.Num());
	for (AActor* Actor : ActorsToIgnore)
	{
		if (Actor)
		{
			TraceActorsToIgnore.AddUnique(Actor);
		}
	}
}

void UMontageGraphComponent::AddTraceActorsToIgnore(AActor* ActorToIgnore)
{
	TraceActorsToIgnore.RemoveAllSwap([](const TWeakObjectPtr<AActor>& Ignored) { return !Ignored.IsValid(); });
	if (ActorToIgnore)
	{
		TraceActorsToIgnore.AddUnique(ActorToIgnore);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  WalkGraph — the single graph descent.
//
//  Reads only the compiled table: no UObject traversal, no Cast<> per edge, and
//  no reading of the owner's live tags.  Ctx.Tags is the whole context, which is
//  what lets a caller correct it (substituting the committed attack's flags for
//  the owner's live ones) without the walk quietly putting the stale ones back.
// ─────────────────────────────────────────────────────────────────────────────

FMGNodeHandle UMontageGraphComponent::WalkGraph(const FMGNodeHandle Start, const FMGWalkContext& Ctx) const
{
	SCOPE_CYCLE_COUNTER(STAT_SearchGraph);

	return Graph ? Graph->Walk(Start, Ctx) : FMGNodeHandle();
}

UMGNode* UMontageGraphComponent::ResolveAuthoringNode(const FMGNodeHandle Handle) const
{
#if WITH_EDITORONLY_DATA
	const FMGCompiledNode* Node = Graph ? Graph->GetNode(Handle) : nullptr;
	return Node ? Node->AuthoringNode.Get() : nullptr;
#else
	return nullptr;
#endif
}

void UMontageGraphComponent::SetGraph(UMontageGraph* InGraph)
{
	if (Graph == InGraph)
	{
		return;
	}

	// Claims belong to the OLD graph and mean nothing against the new one -- and a handle keyed on a
	// graph nothing points at any more can never be released, which is a package held forever.
	ReleaseAllBranches();

	Graph = InGraph;

	if (Graph)
	{
		OnGraphChanged();
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Branch residency
// ─────────────────────────────────────────────────────────────────────────────

FMGBranchHandle UMontageGraphComponent::RequestBranch(const FGameplayTag EntryTag)
{
	if (!Graph || !EntryTag.IsValid())
	{
		return FMGBranchHandle();
	}

	const FMGBranchHandle Handle = UMontageGraphGlobals::Get().RequestBranch(Graph, EntryTag);
	if (Handle.IsValid())
	{
		HeldBranches.Add(Handle);
	}

	return Handle;
}

void UMontageGraphComponent::ReleaseBranch(FMGBranchHandle& Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}

	// Removed from the held list FIRST: ReleaseBranch clears the handle, so removing afterwards would
	// be looking for an empty one.
	HeldBranches.RemoveSingle(Handle);
	UMontageGraphGlobals::Get().ReleaseBranch(Handle);
}

void UMontageGraphComponent::SetActiveBranch(const FGameplayTag EntryTag)
{
	if (ActiveBranch.IsValid() && ActiveBranch.EntryTag == EntryTag)
	{
		return;
	}

	// Requested BEFORE the old one is released.  Nodes shared between two branches -- a common
	// recovery, a shared conduit -- would otherwise be dropped and immediately re-requested, which
	// turns a weapon swap between related styles into an avoidable round trip through disk.
	const FMGBranchHandle NewBranch = RequestBranch(EntryTag);

	ReleaseBranch(ActiveBranch);
	ActiveBranch = NewBranch;
}

bool UMontageGraphComponent::IsActiveBranchResident() const
{
	return Graph && ActiveBranch.IsValid()
		&& UMontageGraphGlobals::Get().IsBranchResident(Graph, ActiveBranch.EntryTag);
}

void UMontageGraphComponent::ReleaseAllBranches()
{
	UMontageGraphGlobals& Globals = UMontageGraphGlobals::Get();

	// Copied out first: ReleaseBranch mutates HeldBranches.
	TArray<FMGBranchHandle> ToRelease = MoveTemp(HeldBranches);
	HeldBranches.Reset();

	for (FMGBranchHandle& Handle : ToRelease)
	{
		Globals.ReleaseBranch(Handle);
	}

	ActiveBranch.Reset();
}

void UMontageGraphComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ReleaseAllBranches();
	Super::EndPlay(EndPlayReason);
}

const UMontageGraph* UMontageGraphComponent::GetGraph() const
{
	return Graph;
}

void UMontageGraphComponent::SetAbilitySystemComponent(UAbilitySystemComponent* InASC)
{
	ASC = InASC;

	// Best-effort fallback only.  Init() is the authoritative binding — it takes the anim instance the
	// owner actually wants driven, which on a multi-mesh actor is not necessarily the first one found.
	if (CachedAnimInstance.IsValid())
	{
		return;
	}

	if (const AActor* Owner = GetOwner())
	{
		if (USkeletalMeshComponent* SkelMesh = Owner->FindComponentByClass<USkeletalMeshComponent>())
		{
			CachedAnimInstance = SkelMesh->GetAnimInstance();
		}
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  TickGameplayEffects
//
//  ActiveGameplayEffectStates is index-parallel with the bank's Segments (see
//  ActivateNode), so "is my segment active" is a direct range test on
//  the same index — no query array, no allocation, no Contains scan.
//
//  Range is half-open [Start, End) to match the authored segment boundaries:
//  two back-to-back segments must not both be live on the shared frame.
// ─────────────────────────────────────────────────────────────────────────────

void UMontageGraphComponent::TickGameplayEffects(float AnimAlpha)
{
	UGameplayEffectBank* Bank = ActiveLink.GameplayEffectBank;
	if (!ASC || !Bank)
	{
		return;
	}

	// The server applies and replicates; the owning client applies only when the project predicts.
	const ENetRole Role = GetOwnerRole();
	if (Role != ROLE_Authority && !(Role == ROLE_AutonomousProxy && ShouldPredictGameplayEffects()))
	{
		return;
	}

	const int32  Num        = FMath::Min(ActiveLink.ActiveGameplayEffectStates.Num(), Bank->Segments.Num());
	const uint32 Generation = CollisionSweepGeneration;

	for (int32 i = 0; i < Num; ++i)
	{
		FActiveGameplayEffectState&   State = ActiveLink.ActiveGameplayEffectStates[i];
		const FGameplayEffectSegment& Seg   = Bank->Segments[i];

		if (AnimAlpha < Seg.StartAlpha || AnimAlpha >= Seg.EndAlpha)
		{
			// Left the window — re-arm so a montage that loops or scrubs back can apply again.
			State.bIsInRange = false;
			State.bApplied   = false;
			continue;
		}

		State.bIsInRange = true;
		if (State.bApplied)
		{
			continue;
		}

		const TSubclassOf<UGameplayEffect> EffectClass = Bank->GetResolvedClass(i);
		if (!EffectClass)
		{
			// Mark applied anyway: a segment whose class failed to resolve will never resolve, and
			// retrying the lookup every frame for the whole window buys nothing.
			State.bApplied = true;
			continue;
		}

		FGameplayEffectContextHandle EffectContext = ASC->MakeEffectContext();
		EffectContext.AddInstigator(GetOwner(), GetOwner());

		FGameplayEffectSpecHandle SpecHandle = ASC->MakeOutgoingSpec(EffectClass, 1.f, EffectContext);
		if (!SpecHandle.IsValid())
		{
			continue;
		}

		if (Seg.bDynamicDuration && ActiveLink.Montage && ActiveLink.Montage->GetPlayLength() > SMALL_NUMBER)
		{
			const float SegmentDuration = (Seg.EndAlpha - Seg.StartAlpha) * ActiveLink.Montage->GetPlayLength();
			if (const FGameplayTag DurationTag = GetEffectDurationTag(); DurationTag.IsValid())
			{
				SpecHandle.Data->SetSetByCallerMagnitude(DurationTag, SegmentDuration);
			}
			SpecHandle.Data->SetDuration(SegmentDuration, false);
		}

		FPredictionKey PredictionKey;
		if (GetOwnerRole() == ROLE_AutonomousProxy)
		{
			PredictionKey = FPredictionKey::CreateNewPredictionKey(ASC);
		}

		// Marked before applying: the effect can activate an ability that re-arms or disarms this link,
		// which rebuilds the state array and swaps the bank under this loop.
		State.bApplied = true;
		ASC->ApplyGameplayEffectSpecToSelf(*SpecHandle.Data, PredictionKey);
		if (CollisionSweepGeneration != Generation)
		{
			return;
		}
	}
}

void UMontageGraphComponent::ResetActiveLink()
{
	ClearLink();
}

void UMontageGraphComponent::DisarmCollision()
{
	++CollisionSweepGeneration;
	StopLinkedCollisionTick();

	// Montage deliberately survives: the animation is usually still playing, and callers derive
	// position and rate from it after the sweep is over (recovery, hit stop, charge holds).
	ActiveLink.TracerBank         = nullptr;
	ActiveLink.GameplayEffectBank = nullptr;
	ActiveLink.ActiveSweepStates.Reset();
	ActiveLink.ActiveGameplayEffectStates.Reset();
}

void UMontageGraphComponent::ClearLink()
{
	// Goes through DisarmCollision so a subclass's teardown (clearing the combat tags that say a
	// sweep is live) runs on both paths, not just the one that keeps the montage.
	DisarmCollision();

	const bool bHadNode = ActiveLink.Node.IsValid();
	ActiveLink.Reset();

#if WITH_EDITOR
	ActiveNodeId.Invalidate();
#endif

	if (bHadNode)
	{
		NotifyNodeActivated(ActiveLink.Node);
	}
}

void UMontageGraphComponent::ActivateMontageOnly(UAnimMontage* MontageToPlay)
{
	// A montage the graph drives but has nothing to sweep for — a guard loop is the canonical case.
	// Saying so explicitly is the point: the alternative was letting OnMontageStarted match the
	// montage back to its node and quietly arm that node's bank, which is how a raised guard could
	// end up holding a swing's collision.
	// ClearLink announces the transition to "no node" for us when there was one to clear.
	ClearLink();
	ActiveLink.Montage = MontageToPlay;
}

void UMontageGraphComponent::ActivateNode(const FMGNodeHandle Node, UAnimMontage* MontageToPlay,
                                          const float StartAlphaOverride)
{
	++CollisionSweepGeneration;
	ActiveLink.Node    = Node;
	ActiveLink.Montage = MontageToPlay;
	ActiveLink.TracerBank = nullptr;
	ActiveLink.GameplayEffectBank = nullptr;

	// Both banks come from the same compiled record.  They used to come from different places — the
	// tracer from Graph->CollisionTracers[ID], the effects from MontageNodes[ID]->BakedData through
	// an FName map lookup — so any skew between those arrays armed one node's collision with
	// another node's effects, and the FName lookup ran on every arm.
	const FMGCompiledNode* Compiled = Graph ? Graph->GetNode(Node) : nullptr;

#if WITH_EDITOR
	// Remember WHAT is playing, not just where it currently sits in the table -- see
	// HandleGraphRecompiled.  Stamped from the compiled record so it is empty exactly when the arm
	// failed, which is the same condition ClearLink would leave behind.
	ActiveNodeId = Compiled ? Compiled->NodeId : FGuid();
#endif

	if (!Compiled)
	{
		if (Graph)
		{
			UE_LOG(LogMontageGraph, Warning,
				TEXT("[%s]: no compiled node for handle %s in graph '%s' — collision will not arm. Re-bake the graph."),
				*GetFullNameSafe(this), *Node.ToString(), *GetNameSafe(Graph));
		}

		// Still announce: the montage is playing either way, and a listener tracking the live node
		// must not be left believing the previous one is still up.
		NotifyNodeActivated(Node);
		return;
	}

	// Through the graph's accessors, NOT Compiled->TracerBank.Get().
	//
	// These payloads are soft and streamed per branch, and a bare TSoftObjectPtr::Get() on a package
	// that is not resident answers null — silently, with no warning and no way to tell it apart from
	// a node that legitimately authors no bank.  The montage on the line above resolves through
	// UMontageGraph::GetNodeMontage, which applies the miss policy (a logged blocking load), so a node
	// whose branch had not landed yet played its whole montage with no collision and said nothing.
	// Same record either way — GetNode(Node) is the Compiled we already hold — so this only changes
	// what a MISS does, which is the entire point.
	if (UCollisionTracerBank* Bank = Graph->GetNodeTracerBank(Node))
	{
		ActiveLink.InitializeCollision(Bank);
	}
	ActiveLink.GameplayEffectBank = Graph->GetNodeEffectBank(Node);

	// After the banks are bound, so a listener reading GetActiveTracerBank() from the notify sees
	// this node's bank rather than the outgoing one's.
	NotifyNodeActivated(Node);

	if (ActiveLink.GameplayEffectBank)
	{
		// Resolve here rather than on the sweep tick.  A bank read off disk resolved in PostLoad and
		// this is a single int compare; a bank the editor just baked has never seen a PostLoad, and
		// arming is the one point that covers both.
		ActiveLink.GameplayEffectBank->ResolveEffectClasses();

		// States are index-parallel with Segments — no per-entry identity to write.
		ActiveLink.ActiveGameplayEffectStates.Reset();
		ActiveLink.ActiveGameplayEffectStates.SetNum(ActiveLink.GameplayEffectBank->Segments.Num());
	}

	// Sync each segment's sweep watermark to the actual starting position so
	// no frame before the montage's initial play position is ever swept.
	//
	// Without this, a montage started mid-section (Montage_Play with
	// InTimeToStartMontageAt > 0, or Montage_JumpToSection before the first
	// tick) would sweep from frame 0 on the very first tick and fire phantom
	// collision events for frames that have already passed.
	//
	// The caller may pass the alpha it started the montage at; otherwise we ask the anim instance,
	// whose Montage_GetPosition already reflects InTimeToStartMontageAt before the first update.
	if (MontageToPlay && MontageToPlay->GetPlayLength() > SMALL_NUMBER)
	{
		float StartAlpha = StartAlphaOverride;

		if (StartAlpha < 0.f)
		{
			UAnimInstance* AI = GetAnimInstance();
			StartAlpha = AI ? (AI->Montage_GetPosition(MontageToPlay) / MontageToPlay->GetPlayLength()) : 0.f;
		}

		if (StartAlpha > 0.f)
		{
			ActiveLink.SyncToMontageTime(FMath::Clamp(StartAlpha, 0.f, 1.f) * MontageToPlay->GetPlayLength());
		}
	}

	if (GetOwnerRole() > ROLE_SimulatedProxy)
	{
		StartLinkedCollisionTick(MontageToPlay);
	}
}

// NOTE: OnMontageStarted used to live here.  It matched the started montage back to a node with a
// linear Graph->Montages.Find and armed that node's collision — so two nodes sharing one montage
// asset always armed the first one's bank, and a guard loop silently armed the guard node's.  Arming
// is now explicit: ActivateNode / ActivateMontageOnly, called by whoever decided what to play.

void UMontageGraphComponent::OnMontageBlendingOut(UAnimMontage* AnimMontage, bool bInterrupted)
{
	if (ActiveLink.Montage == AnimMontage)
	{
		StopLinkedCollisionTick();
	}
}

UAnimInstance* UMontageGraphComponent::GetAnimInstance() const
{
	if (CachedAnimInstance.IsValid())
	{
		return CachedAnimInstance.Get();
	}
	return nullptr;
}

void UMontageGraphComponent::StartLinkedCollisionTick(const UAnimMontage* Montage)
{
	// Clear the intersection map so actors from the previous sweep are not carried over into this one
	// (prevents phantom BeginIntersection suppression).
	ActorIntersectionMap.Reset();

	UMGCollisionSubsystem* Solver = UMGCollisionSubsystem::Get(GetWorld());
	if (!Solver)
	{
		return;
	}

	// Nothing to evaluate — no montage, or a node with neither a collision nor an effect track — is not a
	// strike.  Whatever was registered for the previous node goes with it.
	if (!Montage || (!ActiveLink.TracerBank && !ActiveLink.GameplayEffectBank))
	{
		Solver->UnregisterStrike(this);
		return;
	}

#if !UE_BUILD_SHIPPING
	DebugHitSegments.Init(false, ActiveLink.TracerBank ? ActiveLink.TracerBank->Segments.Num() : 0);
#endif

	// The solver reads the strike's clock on every pass (see PrepareStrike),
	// so the sweep tracks the animation exactly through ping-slack-stretched windups, charge-pose scrubbing
	// and charged releases that start mid-montage.  Registering is all arming takes.
	Solver->RegisterStrike(this);
}

void UMontageGraphComponent::StopLinkedCollisionTick()
{
	ActorIntersectionMap.Reset();

	if (UMGCollisionSubsystem* Solver = UMGCollisionSubsystem::Get(GetWorld()))
	{
		Solver->UnregisterStrike(this);
	}
}

void UMontageGraphComponent::StopLinkedMontage(float BlendTimeOverride)
{
	if (UAnimInstance* AnimInstance = GetAnimInstance())
	{
		if (ActiveLink.Montage)
		{
			AnimInstance->Montage_Stop(BlendTimeOverride, ActiveLink.Montage);
		}
	}

	ResetActiveLink();
}

void UMontageGraphComponent::NotifyNodeActivated(const FMGNodeHandle Node)
{
	OnNodeActivated.Broadcast(Node);

#if WITH_EDITOR
	// The debugger wants the authoring object; an invalid handle (idle, or a montage-only link) has
	// none, and it is not an error — it is the graph saying nothing is playing.
	if (UMGNode* Authoring = ResolveAuthoringNode(Node))
	{
		FMontageGraphDelegates::OnGraphNodeSelected.Broadcast(this, *Authoring);
	}
#endif
}

const FGameplayTagContainer& UMontageGraphComponent::GetActiveNodeTags() const
{
	return GetNodeTags(ActiveLink.Node);
}

const FGameplayTagContainer& UMontageGraphComponent::GetNodeTags(const FMGNodeHandle Node) const
{
	return Graph ? Graph->GetNodeTags(Node) : FGameplayTagContainer::EmptyContainer;
}

UCollisionTracerBank* UMontageGraphComponent::GetNodeTracerBank(const FMGNodeHandle Node) const
{
	return Graph ? Graph->GetNodeTracerBank(Node) : nullptr;
}

UAnimMontage* UMontageGraphComponent::GetNodeMontage(const FMGNodeHandle Node) const
{
	return Graph ? Graph->GetNodeMontage(Node) : nullptr;
}

UObject* UMontageGraphComponent::GetNodeExtendedPayload(const FMGNodeHandle Node, const FName Key) const
{
	return Graph ? Graph->GetNodeExtendedPayload(Node, Key) : nullptr;
}

FInstancedStruct UMontageGraphComponent::FindNodeConfig(const FMGNodeHandle Node, UScriptStruct* ConfigType) const
{
	FInstancedStruct Result;

	const FMGCompiledNode* Compiled = Graph ? Graph->GetNode(Node) : nullptr;
	if (!Compiled || !ConfigType)
	{
		return Result;
	}

	for (const TInstancedStruct<FMGNodeConfig>& Config : Compiled->Configs)
	{
		const UScriptStruct* Type = Config.GetScriptStruct();
		if (Type && Type->IsChildOf(ConfigType))
		{
			// Returns a COPY, unlike the C++ path.  Blueprint has no way to hold a borrowed pointer
			// safely, and a value cannot dangle when the graph is re-baked mid-PIE.
			Result.InitializeAs(Type, Config.GetMemory());
			break;
		}
	}
	return Result;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Debug
// ─────────────────────────────────────────────────────────────────────────────

void UMontageGraphComponent::OnShowDebugInfo(AHUD* HUD, UCanvas* Canvas,
                                              const FDebugDisplayInfo& DisplayInfo,
                                              float& YL, float& YPos)
{
	if (DisplayInfo.IsDisplayOn(TEXT("MontageGraph")))
	{
		UMontageGraphComponent* MGC = nullptr;
		if (AActor* Actor = HUD->GetCurrentDebugTargetActor())
		{
			MGC = Actor->FindComponentByClass<UMontageGraphComponent>();
		}

		if (MGC)
		{
			TArray<FName>     LocalDisplayNames;
			FDebugDisplayInfo LocalDisplayInfo(LocalDisplayNames, TArray<FName>());
			MGC->DisplayDebug(Canvas, LocalDisplayInfo, YL, YPos);
		}
	}
}



void UMontageGraphComponent::DisplayDebug(class UCanvas* Canvas,
                                           const class FDebugDisplayInfo& DebugDisplay,
                                           float& YL, float& YPos)
{
	if (!Canvas || !GEngine)
	{
		return;
	}

	FFontRenderInfo RenderInfo;
	RenderInfo.bEnableShadow = true;

	UFont* Font = GEngine->GetMediumFont();
	if (!Font)
	{
		return;
	}

	// ── Bank summary ──────────────────────────────────────────────────────────
	Canvas->SetDrawColor(FColor::White);

	if (UCollisionTracerBank* Bank = ActiveLink.TracerBank)
	{
		const UAnimInstance* AnimInstance  = GetAnimInstance();
		const float          MontageLength = ActiveLink.Montage ? ActiveLink.Montage->GetPlayLength() : 0.f;
		const float          AnimAlpha     = (AnimInstance && MontageLength > SMALL_NUMBER)
			? FMath::Clamp(AnimInstance->Montage_GetPosition(ActiveLink.Montage) / MontageLength, 0.f, 1.f)
			: 0.f;

		const FString Header = FString::Printf(
			TEXT("Anim Alpha: %f CollisionBank: %d segment(s), %d total samples"),
			AnimAlpha,
			Bank->Segments.Num(),
			Bank->Samples.Num() );

		YPos += Font->GetStringHeightSize(*Header) + 2.f;
		Canvas->DrawText(Font, Header, 8.f, YPos, 1.f, 1.f, RenderInfo);


		for (int32 i = 0; i < Bank->Segments.Num(); ++i)
		{
			const FCollisionSweepSegment& Seg   = Bank->Segments[i];
			const FActiveSweepState*      State = ActiveLink.GetSweepState(i);
			const float                   SweptUntil = State ? State->SweptUntil : -1.f;

			const FString SegLine = FString::Printf(
				TEXT("  Seg[%d] %s: [%.3fs, %.3fs]  samples=%d  swept to %.3fs"),
				i,
				*Seg.Mount.ToString(),
				Seg.StartTime,
				Seg.EndTime,
				Seg.SampleCount,
				SweptUntil);

			YPos += Font->GetStringHeightSize(*SegLine) + 2.f;
			Canvas->DrawText(Font, SegLine, 8.f, YPos, 1.f, 1.f, RenderInfo);
		}
	}

	// ── Active intersections ──────────────────────────────────────────────────
	Canvas->SetDrawColor(FColor::Orange);

	for (const auto& Pair : ActorIntersectionMap)
	{
		// Through the key: the actor may have been destroyed since it was hit.
		const AActor* Actor = Pair.Key.ResolveObjectPtr();
		if (!Actor)
		{
			continue;
		}

#if !UE_BUILD_SHIPPING
		const FString Line = FString::Printf(
			TEXT("[%s]: intersecting  {predicted: %d}"),
			*Actor->GetName(),
			Pair.Value.PredictedHitCount);
#else
		const FString Line = FString::Printf(TEXT("[%s]: intersecting"), *Actor->GetName());
#endif

		const int32 LineHeight = Font->GetStringHeightSize(*Line) + 2.f;
		YPos += LineHeight;
		Canvas->DrawText(Font, Line, 8.f, YPos, 1.5f, 1.5f, RenderInfo);
	}
}
