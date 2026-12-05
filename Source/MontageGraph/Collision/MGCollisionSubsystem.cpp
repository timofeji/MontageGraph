// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGCollisionSubsystem.h"

#include "Async/ParallelFor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "MGCollisionDebug.h"
#include "MGCollisionDebugComponent.h"
#include "MGStrikeKinematics.h"
#include "MontageGraph/MontageGraphComponent.h"

DECLARE_CYCLE_STAT(TEXT("Solver Tick"),     STAT_MGCollisionSolverTick, STATGROUP_MGCollision);
DECLARE_CYCLE_STAT(TEXT("Prepare"),         STAT_MGCollisionPrepare,    STATGROUP_MGCollision);
DECLARE_CYCLE_STAT(TEXT("Query"),           STAT_MGCollisionQuery,      STATGROUP_MGCollision);
DECLARE_CYCLE_STAT(TEXT("Strike Contacts"), STAT_MGCollisionContacts,   STATGROUP_MGCollision);
DECLARE_CYCLE_STAT(TEXT("Dispatch"),        STAT_MGCollisionDispatch,   STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Strikes"),           STAT_MGCollisionNumStrikes,        STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Steps"),             STAT_MGCollisionNumSteps,          STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Body Jobs"),         STAT_MGCollisionNumJobs,           STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Strike Volumes"),    STAT_MGCollisionNumVolumes,        STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Strike Contacts"),   STAT_MGCollisionNumContacts,       STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Sweeps"),            STAT_MGCollisionNumSweeps,         STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Target Sweeps"),     STAT_MGCollisionNumTargetSweeps,   STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Prefilter Rejects"), STAT_MGCollisionPrefilterRejects,  STATGROUP_MGCollision);
DECLARE_DWORD_COUNTER_STAT(TEXT("Targets"),           STAT_MGCollisionNumTargets,        STATGROUP_MGCollision);

namespace MGCollisionSolverCVars
{
	static int32 bParallel = 1;
	static FAutoConsoleVariableRef CVarParallel(
		TEXT("MontageGraph.ParallelSweeps"), bParallel,
		TEXT("1: run every strike's scene and target queries in parallel. 0: on the game thread, one after another."),
		ECVF_Default);

	static int32 bPrefilter = 1;
	static FAutoConsoleVariableRef CVarPrefilter(
		TEXT("MontageGraph.SweepPrefilter"), bPrefilter,
		TEXT("1: skip a body's scene sweeps when one overlap across everything they could reach finds nothing. 0: always sweep."),
		ECVF_Default);

	/** Grid cell edge for registered targets, cm.  A little larger than a swing's reach. */
	static constexpr double TargetCellSize = 400.0;
}

UMGCollisionSubsystem* UMGCollisionSubsystem::Get(const UWorld* World)
{
	return World ? World->GetSubsystem<UMGCollisionSubsystem>() : nullptr;
}

void UMGCollisionSubsystem::RegisterStrike(UMontageGraphComponent* Strike)
{
	if (Strike && !IsStrikeRegistered(Strike))
	{
		Strikes.Add(Strike);
	}
}

void UMGCollisionSubsystem::UnregisterStrike(const UMontageGraphComponent* Strike)
{
	Strikes.RemoveAll([Strike](const TWeakObjectPtr<UMontageGraphComponent>& Entry)
	{
		return !Entry.IsValid() || Entry.Get() == Strike;
	});
}

bool UMGCollisionSubsystem::IsStrikeRegistered(const UMontageGraphComponent* Strike) const
{
	return Strike && Strikes.ContainsByPredicate([Strike](const TWeakObjectPtr<UMontageGraphComponent>& Entry)
	{
		return Entry.Get() == Strike;
	});
}

void UMGCollisionSubsystem::RegisterTarget(UPrimitiveComponent* Component, const ECollisionChannel Channel)
{
	if (!Component)
	{
		return;
	}
	for (const FMGStrikeTarget& Target : Targets)
	{
		if (Target.Component.Get() == Component)
		{
			return;
		}
	}

	FMGStrikeTarget& Target  = Targets.AddDefaulted_GetRef();
	Target.Component         = Component;
	Target.Channel           = Channel;
	Target.OriginalResponse  = Component->GetCollisionResponseToChannel(Channel);

	// The registry answers for it from now on; the scene must not answer a second time.
	Component->SetCollisionResponseToChannel(Channel, ECR_Ignore);
}

void UMGCollisionSubsystem::UnregisterTarget(UPrimitiveComponent* Component)
{
	for (int32 Index = Targets.Num() - 1; Index >= 0; --Index)
	{
		const FMGStrikeTarget& Target = Targets[Index];
		UPrimitiveComponent* Registered = Target.Component.Get();
		if (Registered && Registered == Component)
		{
			Registered->SetCollisionResponseToChannel(Target.Channel, Target.OriginalResponse);
			Targets.RemoveAtSwap(Index);
		}
		else if (!Registered)
		{
			Targets.RemoveAtSwap(Index);
		}
	}
}

bool UMGCollisionSubsystem::SweepTargets(FHitResult& OutHit, const FVector& Start, const FVector& End, const FQuat& Rotation,
                                         const FCollisionShape& Shape, const ECollisionChannel Channel,
                                         TFunctionRef<bool(const UPrimitiveComponent& Target)> Accept) const
{
	// The swept shape's box, to skip the narrowphase for every capsule nowhere near it.
	const FVector Extent = Shape.GetExtent();
	const float   Radius = static_cast<float>(Extent.Size());
	FBox Swept(ForceInit);
	Swept += Start;
	Swept += End;
	Swept = Swept.ExpandBy(Radius);

	bool bHit = false;
	for (const FMGStrikeTarget& Target : Targets)
	{
		UPrimitiveComponent* Component = Target.Component.Get();
		if (!Component || Target.Channel != Channel || !Component->IsRegistered() || !Component->IsCollisionEnabled()
			|| !Swept.Intersect(Component->Bounds.GetBox()) || !Accept(*Component))
		{
			continue;
		}

		FHitResult Hit;
		if (Component->SweepComponent(Hit, Start, End, Rotation, Shape, /*bTraceComplex=*/false)
			&& (!bHit || Hit.Time < OutHit.Time))
		{
			Hit.bBlockingHit = true;
			Hit.Component    = Component;
			Hit.HitObjectHandle = FActorInstanceHandle(Component->GetOwner());
			OutHit = Hit;
			bHit   = true;
		}
	}
	return bHit;
}

bool UMGCollisionSubsystem::IsTickable() const
{
#if UE_ENABLE_DEBUG_DRAWING
	if (DebugDraw.IsValid())
	{
		return true;
	}
#endif
	return !Strikes.IsEmpty();
}

#if UE_ENABLE_DEBUG_DRAWING
FMGCollisionDebugDraw* UMGCollisionSubsystem::GetDebugDraw()
{
	return MGCollisionDebug::GetLevel() > 0 ? AcquireDebugDraw() : nullptr;
}

FMGCollisionDebugDraw* UMGCollisionSubsystem::AcquireDebugDraw()
{
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}

	if (!DebugComponent)
	{
		DebugComponent = NewObject<UMGCollisionDebugComponent>(World, TEXT("MGCollisionDebug"), RF_Transient);
		DebugComponent->RegisterComponentWithWorld(World);
	}

	if (!DebugDraw)
	{
		DebugDraw = MakeUnique<FMGCollisionDebugDraw>();
	}
	return DebugDraw.Get();
}

void UMGCollisionSubsystem::FlushDebug()
{
	const int32 Level = MGCollisionDebug::GetLevel();
	if (Level == 0 && LastDebugLevel > 0 && DebugDraw)
	{
		DebugDraw->Clear();
	}
	LastDebugLevel = Level;

	if (FMGCollisionDebugDraw* Draw = GetDebugDraw())
	{
		for (const TWeakObjectPtr<UMontageGraphComponent>& Entry : Strikes)
		{
			if (const UMontageGraphComponent* Strike = Entry.Get())
			{
				Strike->DrawStrikeDebug(*Draw);
			}
		}
	}

	if (!DebugDraw)
	{
		return;
	}

	if (DebugComponent && GetWorld())
	{
		DebugDraw->Flush(*DebugComponent, GetWorld()->GetTimeSeconds());
	}

	if (!DebugDraw->NeedsFlush())
	{
		DebugDraw.Reset();
	}
}
#endif

void UMGCollisionSubsystem::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);
	SCOPE_CYCLE_COUNTER(STAT_MGCollisionSolverTick);

	Solve();

	Strikes.RemoveAll([](const TWeakObjectPtr<UMontageGraphComponent>& Entry) { return !Entry.IsValid(); });

#if UE_ENABLE_DEBUG_DRAWING
	FlushDebug();
#endif
}

void UMGCollisionSubsystem::BuildTargetGrid()
{
	using namespace MGCollisionSolverCVars;

	TargetCells.Reset();
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		const UPrimitiveComponent* Component = Targets[Index].Component.Get();
		if (!Component || !Component->IsRegistered() || !Component->IsCollisionEnabled())
		{
			continue;
		}

		const FBox Box = Component->Bounds.GetBox();
		const FIntVector Min(FMath::FloorToInt(Box.Min.X / TargetCellSize), FMath::FloorToInt(Box.Min.Y / TargetCellSize),
		                     FMath::FloorToInt(Box.Min.Z / TargetCellSize));
		const FIntVector Max(FMath::FloorToInt(Box.Max.X / TargetCellSize), FMath::FloorToInt(Box.Max.Y / TargetCellSize),
		                     FMath::FloorToInt(Box.Max.Z / TargetCellSize));
		for (int32 X = Min.X; X <= Max.X; ++X)
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
		{
			TargetCells.FindOrAdd(FIntVector(X, Y, Z)).Add(Index);
		}
	}
	SET_DWORD_STAT(STAT_MGCollisionNumTargets, Targets.Num());
}

void UMGCollisionSubsystem::QueryJob(const int32 JobIndex, TArray<FMGStrikeHit>& OutHits) const
{
	using namespace MGCollisionSolverCVars;

	UWorld* World = GetWorld();
	const FMGBodyJob& Job = Pass.Jobs[JobIndex];
	const FMGStrikeRecord& Record = Pass.Strikes[Job.Strike];
	if (!World || Job.NumSteps <= 0)
	{
		return;
	}

	const FMGCollisionBody& Body = Job.Body.Body;

	// Targets this job's region touches, once each.
	TArray<int32, TInlineAllocator<16>> Candidates;
	if (!TargetCells.IsEmpty())
	{
		const FBox& Region = Job.Region;
		const FIntVector Min(FMath::FloorToInt(Region.Min.X / TargetCellSize), FMath::FloorToInt(Region.Min.Y / TargetCellSize),
		                     FMath::FloorToInt(Region.Min.Z / TargetCellSize));
		const FIntVector Max(FMath::FloorToInt(Region.Max.X / TargetCellSize), FMath::FloorToInt(Region.Max.Y / TargetCellSize),
		                     FMath::FloorToInt(Region.Max.Z / TargetCellSize));
		for (int32 X = Min.X; X <= Max.X; ++X)
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
		{
			if (const auto* Cell = TargetCells.Find(FIntVector(X, Y, Z)))
			{
				for (const int32 TargetIndex : *Cell)
				{
					const FMGStrikeTarget& Target = Targets[TargetIndex];
					const UPrimitiveComponent* Component = Target.Component.Get();
					if (Component && Target.Channel == Job.Channel
						&& Component->Bounds.GetBox().Intersect(Region)
						&& !Record.IgnoredActors.Contains(Component->GetOwner()))
					{
						Candidates.AddUnique(TargetIndex);
					}
				}
			}
		}
	}

	// One overlap over everything the scene sweeps below could touch.  Nothing there, no sweep can hit.
	bool bSceneCandidates = true;
	if (bPrefilter)
	{
		bSceneCandidates = World->OverlapAnyTestByChannel(Job.Region.GetCenter(), FQuat::Identity, Job.Channel,
			FCollisionShape::MakeBox(Job.Region.GetExtent()), Record.QueryParams);
		if (!bSceneCandidates)
		{
			INC_DWORD_STAT(STAT_MGCollisionPrefilterRejects);
		}
	}

	if (!bSceneCandidates && Candidates.IsEmpty())
	{
		return;
	}

	TArray<FHitResult> Hits;
	const FQuat BodyRotation = Body.LocalRotation.Quaternion();
	for (int32 StepIndex = Job.FirstStep; StepIndex < Job.FirstStep + Job.NumSteps; ++StepIndex)
	{
		const FMGStrikeStep& Step = Pass.Steps[StepIndex];

		FVector StartLocation, EndLocation;
		FQuat   StartRotation, EndRotation;
		float   Scale = 1.f;
		MGStrike::BodyWorld(Step.MountA, Body, BodyRotation, StartLocation, StartRotation, Scale);
		MGStrike::BodyWorld(Step.MountB, Body, BodyRotation, EndLocation, EndRotation, Scale);

		// A scene sweep cannot rotate, so it sweeps the middle orientation.  The bake bounds how far a mount
		// turns between samples (FMGAdaptiveSampling::MaxAngleDegrees), which bounds what this costs.
		const FQuat Rotation = FQuat::Slerp(StartRotation, EndRotation, 0.5f).GetNormalized();
		const FCollisionShape Shape = Body.MakeCollisionShape(Scale);

		const auto Emit = [&](const FHitResult& Hit)
		{
			FMGStrikeHit& Out = OutHits.AddDefaulted_GetRef();
			Out.Job  = JobIndex;
			Out.Step = StepIndex;
			Out.Tau  = FMath::Lerp(Step.TauA, Step.TauB, FMath::Clamp(Hit.Time, 0.f, 1.f));
			Out.Hit  = Hit;
		};

		if (bSceneCandidates)
		{
			Hits.Reset();
			World->SweepMultiByChannel(Hits, StartLocation, EndLocation, Rotation, Job.Channel, Shape, Record.QueryParams);
			INC_DWORD_STAT(STAT_MGCollisionNumSweeps);
			for (const FHitResult& Hit : Hits)
			{
				Emit(Hit);
			}
		}

		for (const int32 TargetIndex : Candidates)
		{
			UPrimitiveComponent* Component = Targets[TargetIndex].Component.Get();
			if (!Component)
			{
				continue;
			}
			FHitResult Hit;
			INC_DWORD_STAT(STAT_MGCollisionNumTargetSweeps);
			if (Component->SweepComponent(Hit, StartLocation, EndLocation, Rotation, Shape, /*bTraceComplex=*/false))
			{
				Hit.bBlockingHit = true;
				Emit(Hit);
			}
		}
	}
}

void UMGCollisionSubsystem::FindContacts(TArray<FMGContactEvent>& OutContacts) const
{
	SCOPE_CYCLE_COUNTER(STAT_MGCollisionContacts);

	struct FSpan
	{
		int32 Begin = 0;
		int32 End   = 0;
		FBox  Bounds = FBox(ForceInit);
		const UMontageGraphComponent* Owner = nullptr;
	};

	// Each strike filed its volumes contiguously, so a strike is a span.
	TArray<FSpan, TInlineAllocator<16>> Spans;
	for (int32 Index = 0; Index < Pass.Volumes.Num(); ++Index)
	{
		const FMGStrikeVolume& Volume = Pass.Volumes[Index];
		const UMontageGraphComponent* Owner = Volume.Owner.Get();
		if (!Owner)
		{
			continue;
		}
		if (Spans.IsEmpty() || Spans.Last().Owner != Owner)
		{
			FSpan& Span = Spans.AddDefaulted_GetRef();
			Span.Begin = Index;
			Span.Owner = Owner;
		}
		FSpan& Span = Spans.Last();
		Span.End = Index + 1;
		Span.Bounds += FBox::BuildAABB(Volume.StartLocation, FVector(Volume.BoundingRadius));
		Span.Bounds += FBox::BuildAABB(Volume.EndLocation,   FVector(Volume.BoundingRadius));
	}

	// One contact per pair of strikes per tick: the EARLIEST approach among their bodies.  Swept bounding
	// spheres, so two blades that cross between frames meet at any frame rate.
	for (int32 i = 0; i < Spans.Num(); ++i)
	{
		for (int32 j = i + 1; j < Spans.Num(); ++j)
		{
			const FSpan& A = Spans[i];
			const FSpan& B = Spans[j];
			if (A.Owner == B.Owner || !A.Bounds.Intersect(B.Bounds))
			{
				continue;
			}

			FMGContactEvent Best;
			Best.Tau = TNumericLimits<float>::Max();
			for (int32 a = A.Begin; a < A.End; ++a)
			{
				for (int32 b = B.Begin; b < B.End; ++b)
				{
					const FMGStrikeVolume& VA = Pass.Volumes[a];
					const FMGStrikeVolume& VB = Pass.Volumes[b];

					FVector PointA, PointB;
					FMath::SegmentDistToSegmentSafe(VA.StartLocation, VA.EndLocation, VB.StartLocation, VB.EndLocation,
						PointA, PointB);

					const float Reach = VA.BoundingRadius + VB.BoundingRadius;
					if (FVector::DistSquared(PointA, PointB) > Reach * Reach)
					{
						continue;
					}

					const double Length = FVector::Dist(VA.StartLocation, VA.EndLocation);
					const float  Along  = Length > UE_SMALL_NUMBER
						? static_cast<float>(FVector::Dist(VA.StartLocation, PointA) / Length) : 0.f;
					const float  Tau    = FMath::Lerp(VA.StartTau, VA.EndTau, Along);
					if (Tau < Best.Tau)
					{
						Best.VolumeA     = a;
						Best.VolumeB     = b;
						Best.Tau         = Tau;
						Best.ImpactPoint = (PointA + PointB) * 0.5f;
					}
				}
			}

			if (Best.VolumeA != INDEX_NONE)
			{
				OutContacts.Add(Best);
			}
		}
	}
}

void UMGCollisionSubsystem::Solve()
{
	// ── 1. Prepare ────────────────────────────────────────────────────────────
	// Gameplay runs here too (effect windows), and may arm or disarm strikes: a snapshot keeps the loop safe,
	// and a strike armed during this pass is prepared next tick.
	{
		SCOPE_CYCLE_COUNTER(STAT_MGCollisionPrepare);
		Pass.Reset();

		const TArray<TWeakObjectPtr<UMontageGraphComponent>> Snapshot = Strikes;
		for (const TWeakObjectPtr<UMontageGraphComponent>& Entry : Snapshot)
		{
			UMontageGraphComponent* Strike = Entry.Get();
			if (!IsValid(Strike) || !IsStrikeRegistered(Strike))
			{
				continue;
			}

			const int32 Index = Pass.Strikes.AddDefaulted();
			Pass.Strikes[Index].Strike   = Strike;
			Pass.Strikes[Index].OrderKey = Strike->GetUniqueID();
			Strike->PrepareStrike(Pass, Index, *this);
		}

		SET_DWORD_STAT(STAT_MGCollisionNumStrikes, Pass.Strikes.Num());
		SET_DWORD_STAT(STAT_MGCollisionNumSteps,   Pass.Steps.Num());
		SET_DWORD_STAT(STAT_MGCollisionNumJobs,    Pass.Jobs.Num());
		SET_DWORD_STAT(STAT_MGCollisionNumVolumes, Pass.Volumes.Num());
	}

	if (Pass.Steps.IsEmpty())
	{
		return;
	}

	// ── 2. Query ──────────────────────────────────────────────────────────────
	TArray<FMGStrikeHit> Hits;
	{
		SCOPE_CYCLE_COUNTER(STAT_MGCollisionQuery);
		BuildTargetGrid();

		TArray<TArray<FMGStrikeHit>> PerJob;
		PerJob.SetNum(Pass.Jobs.Num());
		const bool bParallel = MGCollisionSolverCVars::bParallel != 0 && Pass.Jobs.Num() > 1;
		ParallelFor(Pass.Jobs.Num(), [this, &PerJob](const int32 JobIndex)
		{
			QueryJob(JobIndex, PerJob[JobIndex]);
		}, bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

		for (TArray<FMGStrikeHit>& JobHits : PerJob)
		{
			Hits.Append(MoveTemp(JobHits));
		}
	}

	TArray<FMGContactEvent> Contacts;
	if (Pass.Volumes.Num() >= 2)
	{
		FindContacts(Contacts);
	}
	SET_DWORD_STAT(STAT_MGCollisionNumContacts, Contacts.Num());

	// ── 3. Order ──────────────────────────────────────────────────────────────
	enum class EKind : uint8 { Step, Contact, Hit };
	struct FEvent
	{
		float  Tau;
		EKind  Kind;
		uint32 OrderKey;
		int32  Sequence;
		int32  Index;
	};

	TArray<FEvent> Events;
	Events.Reserve(Pass.Steps.Num() + Hits.Num() + Contacts.Num());
	for (int32 Index = 0; Index < Pass.Steps.Num(); ++Index)
	{
		const FMGStrikeStep& Step = Pass.Steps[Index];
		Events.Add({ Step.TauA, EKind::Step, Pass.Strikes[Step.Strike].OrderKey, Index, Index });
	}
	for (int32 Index = 0; Index < Hits.Num(); ++Index)
	{
		const FMGStrikeHit& Hit = Hits[Index];
		// Sequence: step order, then the order the scene reported (nearest first within one sweep).
		Events.Add({ Hit.Tau, EKind::Hit, Pass.Strikes[Pass.Jobs[Hit.Job].Strike].OrderKey, Hit.Step, Index });
	}
	for (int32 Index = 0; Index < Contacts.Num(); ++Index)
	{
		const FMGStrikeVolume& Volume = Pass.Volumes[Contacts[Index].VolumeA];
		Events.Add({ Contacts[Index].Tau, EKind::Contact, Volume.Owner.IsValid() ? Volume.Owner->GetUniqueID() : 0u, 0, Index });
	}

	Events.StableSort([](const FEvent& A, const FEvent& B)
	{
		if (A.Tau != B.Tau)           { return A.Tau < B.Tau; }
		if (A.Kind != B.Kind)         { return A.Kind < B.Kind; }
		if (A.OrderKey != B.OrderKey) { return A.OrderKey < B.OrderKey; }
		return A.Sequence < B.Sequence;
	});

	// ── 4. Dispatch ───────────────────────────────────────────────────────────
	SCOPE_CYCLE_COUNTER(STAT_MGCollisionDispatch);

	const auto IsLive = [this](const int32 StrikeIndex) -> UMontageGraphComponent*
	{
		const FMGStrikeRecord& Record = Pass.Strikes[StrikeIndex];
		UMontageGraphComponent* Strike = Record.Strike.Get();
		return (IsValid(Strike) && Strike->GetCollisionSweepGeneration() == Record.Generation) ? Strike : nullptr;
	};

	const auto StrikeOfVolume = [this](const int32 VolumeIndex) -> int32
	{
		const UMontageGraphComponent* Owner = Pass.Volumes[VolumeIndex].Owner.Get();
		return Pass.Strikes.IndexOfByPredicate([Owner](const FMGStrikeRecord& Record) { return Record.Strike.Get() == Owner; });
	};

	for (const FEvent& Event : Events)
	{
		switch (Event.Kind)
		{
		case EKind::Step:
		{
			const FMGStrikeStep& Step = Pass.Steps[Event.Index];
			if (UMontageGraphComponent* Strike = IsLive(Step.Strike))
			{
				Strike->DispatchStrikeStep(Pass, Step);
			}
			break;
		}
		case EKind::Hit:
		{
			const FMGStrikeHit& Hit = Hits[Event.Index];
			const FMGBodyJob&   Job = Pass.Jobs[Hit.Job];
			if (UMontageGraphComponent* Strike = IsLive(Job.Strike))
			{
				Strike->DispatchStrikeHit(Pass, Job, Pass.Steps[Hit.Step], Hit.Hit);
			}
			break;
		}
		case EKind::Contact:
		{
			const FMGContactEvent& Contact = Contacts[Event.Index];
			const int32 StrikeA = StrikeOfVolume(Contact.VolumeA);
			const int32 StrikeB = StrikeOfVolume(Contact.VolumeB);
			UMontageGraphComponent* Ours   = StrikeA != INDEX_NONE ? IsLive(StrikeA) : nullptr;
			UMontageGraphComponent* Theirs = StrikeB != INDEX_NONE ? IsLive(StrikeB) : nullptr;
			if (!Ours || !Theirs || !Ours->CanStrikeContact(*Theirs) || !Theirs->CanStrikeContact(*Ours))
			{
				break;
			}

			FMGStrikeContact Resolved;
			Resolved.Ours        = &Pass.Volumes[Contact.VolumeA];
			Resolved.Theirs      = &Pass.Volumes[Contact.VolumeB];
			Resolved.ImpactPoint = Contact.ImpactPoint;

			// ONE call per pair, on the lower id: a contact is one event with two participants.
			if (Ours->GetUniqueID() > Theirs->GetUniqueID())
			{
				Swap(Ours, Theirs);
				Swap(Resolved.Ours, Resolved.Theirs);
			}
			Ours->ResolveStrikeContact(*Theirs, Resolved);
			break;
		}
		}
	}
}

void UMGCollisionSubsystem::Deinitialize()
{
	for (int32 Index = Targets.Num() - 1; Index >= 0; --Index)
	{
		UnregisterTarget(Targets[Index].Component.Get());
	}
	Targets.Reset();
	Strikes.Reset();
	Pass.Reset();

#if UE_ENABLE_DEBUG_DRAWING
	DebugDraw.Reset();
#endif
	if (DebugComponent)
	{
		DebugComponent->DestroyComponent();
		DebugComponent = nullptr;
	}

	Super::Deinitialize();
}

TStatId UMGCollisionSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMGCollisionSubsystem, STATGROUP_Tickables);
}
