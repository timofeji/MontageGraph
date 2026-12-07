// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGStrikeKinematics.h"

FQuat FMGStrikePosture::MakeAimRotation(const float ControlPitch, const float YawOffset, const FQuat& MeshRelativeRotation,
                                        const float MaxPitch)
{
	// In the ACTOR's frame: yaw about up, then pitch about the actor's right.  The same composition the
	// fighter's facing has, so a zero offset and level pitch is exactly identity.
	const float    Pitch    = FMath::Clamp(FRotator::NormalizeAxis(ControlPitch), -MaxPitch, MaxPitch);
	const FQuat    InActor  = FRotator(Pitch, FRotator::NormalizeAxis(YawOffset), 0.f).Quaternion();

	// Re-expressed in component space: mesh -> actor, rotate, actor -> mesh.
	return MeshRelativeRotation.Inverse() * InActor * MeshRelativeRotation;
}

float FMGStrikePosture::CrouchDropAt(const float CrouchAlpha, const float CrouchDrop, const float CrouchFloor,
	const float PelvisHeight)
{
	const float Drop = FMath::Clamp(CrouchAlpha, 0.f, 1.f) * FMath::Max(CrouchDrop, 0.f);
	return CrouchFloor > 0.f ? FMath::Min(Drop, FMath::Max(PelvisHeight - CrouchFloor, 0.f)) : Drop;
}

float FMGStrikePosture::MontageDrop(const float PelvisHeight) const
{
	return CrouchDropAt(CrouchAlpha, CrouchDrop, CrouchFloor, PelvisHeight);
}

FVector FMGStrikePosture::ChainShift(const FVector& SampleChainRoot, const FVector& WindowChainRoot,
	const float PivotHeight) const
{
	const float Alpha = FMath::Clamp(CrouchAlpha, 0.f, 1.f);
	const float Share = FMath::Clamp(LegShare, 0.f, 1.f);

	// Locomotion's share carries the upper body onto its blend root, which still follows part of the clip's own;
	// without that root, or the sample's, it moves nothing.
	const FVector Follow = WindowChainRoot.IsZero() ? FVector::ZeroVector
		: FMath::Clamp(ChainRootFollow, 0.f, 1.f) * (SampleChainRoot - WindowChainRoot);
	const auto Layered = [&](const FVector& Root)
	{
		return Root.IsZero() || SampleChainRoot.IsZero() ? FVector::ZeroVector : Root + Follow - SampleChainRoot;
	};
	const FVector OnLocomotion = FMath::Lerp(Layered(StandChainRoot), Layered(CrouchChainRoot), Alpha);
	const FVector Dropped(0.f, 0.f, -MontageDrop(PivotHeight));
	return Share * OnLocomotion + (1.f - Share) * Dropped;
}

FMGStrikeFrame FMGStrikeFrameSpan::At(const float Time) const
{
	const float Span = EndTime - BeginTime;
	if (Span <= UE_SMALL_NUMBER)
	{
		return End;
	}

	const float Alpha = FMath::Clamp((Time - BeginTime) / Span, 0.f, 1.f);
	FMGStrikeFrame Frame;
	Frame.ComponentToWorld = MGStrike::BlendTransform(Begin.ComponentToWorld, End.ComponentToWorld, Alpha);

	// The posture is a replicated quantity, sampled once per tick: hold the tick's value rather than blend
	// a rotation that the anim graph applies as a single value per frame too.
	Frame.Posture = End.Posture;
	return Frame;
}

namespace MGStrike
{
FMGStrikeSample Interpolate(const FMGStrikeSample& A, const FMGStrikeSample& B, const float Time)
{
	const float Span = B.Time - A.Time;
	if (Span <= UE_SMALL_NUMBER || Time <= A.Time)
	{
		return A;
	}
	if (Time >= B.Time)
	{
		return B;
	}

	const float Alpha = (Time - A.Time) / Span;
	FMGStrikeSample Out;
	Out.Time      = Time;
	Out.Location  = FMath::Lerp(A.Location, B.Location, Alpha);
	Out.Rotation  = FQuat::Slerp(A.Rotation, B.Rotation, Alpha).GetNormalized();
	Out.Pivot     = FMath::Lerp(A.Pivot, B.Pivot, Alpha);
	Out.ChainRoot = FMath::Lerp(A.ChainRoot, B.ChainRoot, Alpha);
	Out.WindowChainRoot = FMath::Lerp(A.WindowChainRoot, B.WindowChainRoot, Alpha);
	Out.AimJointCount = FMath::Min(A.AimJointCount, B.AimJointCount);
	for (int32 Joint = 0; Joint < Out.AimJointCount; ++Joint)
	{
		Out.AimJoints[Joint] = FMath::Lerp(A.AimJoints[Joint], B.AimJoints[Joint], Alpha);
	}
	return Out;
}

FTransform PostureMount(const FMGStrikeSample& Sample, const FMGStrikePosture& Posture)
{
	FVector Location = Sample.Location;
	FQuat   Rotation = Sample.Rotation;
	FVector Pivot    = Sample.Pivot;

	// The whole upper body (mount, pivot and chain alike) moves with the blend root: onto locomotion's where it
	// owns the legs, standing or crouched, and straight down where the montage owns them and the fighter crouches.
	const FVector Shift = Posture.ChainShift(Sample.ChainRoot, FVector(Sample.WindowChainRoot), Sample.Pivot.Z);
	Location += Shift;
	Pivot    += Shift;

	if (Posture.AimRotation.Equals(FQuat::Identity, 1.e-6f))
	{
		return FTransform(Rotation, Location);
	}

	// Aim: the spine bends joint by joint, as the anim graph bends it, and carries the arms with it.
	const TConstArrayView<FVector3f> Baked = Sample.GetAimJoints();
	if (!Baked.IsEmpty())
	{
		TArray<FVector, TInlineAllocator<FMGStrikeSample::MaxAimJoints>> Joints;
		for (const FVector3f& Joint : Baked)
		{
			Joints.Add(FVector(Joint) + Shift);
		}
		const FTransform Motion = AimChainMotion(Joints, Posture.AimRotation, Posture.AimPivotShare);
		return FTransform((Motion.GetRotation() * Rotation).GetNormalized(), Motion.TransformPosition(Location));
	}

	// A sample baked without its chain: a rigid turn of the upper body about the pivot.
	Location = Pivot + Posture.AimRotation.RotateVector(Location - Pivot);
	Rotation = Posture.AimRotation * Rotation;
	return FTransform(Rotation, Location);
}

FQuat AimChainTurn(const int32 Index, const int32 BranchIndex, const float PivotShare, const FQuat& Turn)
{
	float Share;
	if (Index < 0)
	{
		Share = 0.f;
	}
	else if (Index == 0)
	{
		Share = PivotShare;
	}
	else
	{
		// Max'd at 1: a chain whose branch is its pivot carries the whole turn from the first joint above it.
		Share = PivotShare + (1.f - PivotShare) * (static_cast<float>(Index) / static_cast<float>(FMath::Max(BranchIndex, 1)));
	}
	return FQuat::Slerp(FQuat::Identity, Turn, FMath::Clamp(Share, 0.f, 1.f)).GetNormalized();
}

FTransform AimChainStep(const FTransform& ParentMotion, const FQuat& Accumulated, const FQuat& ParentAccumulated,
                        const FVector& Joint)
{
	// This joint's own share, on top of what its parent already carried, about where its parent carried it.
	const FQuat   Increment = (Accumulated * ParentAccumulated.Inverse()).GetNormalized();
	const FVector Carried   = ParentMotion.TransformPosition(Joint);
	return ParentMotion * FTransform(Increment, Carried - Increment.RotateVector(Carried));
}

FTransform AimChainMotion(const TConstArrayView<FVector> Joints, const FQuat& Turn, const float PivotShare)
{
	const int32 BranchIndex = Joints.Num() - 1;
	FTransform Motion = FTransform::Identity;
	for (int32 Index = 0; Index <= BranchIndex; ++Index)
	{
		Motion = AimChainStep(Motion, AimChainTurn(Index, BranchIndex, PivotShare, Turn),
			AimChainTurn(Index - 1, BranchIndex, PivotShare, Turn), Joints[Index]);
	}
	return Motion;
}

FTransform MountWorld(const FMGStrikeSample& Sample, const FMGStrikeFrame& Frame)
{
	return PostureMount(Sample, Frame.Posture) * Frame.ComponentToWorld;
}

void BodyWorld(const FTransform& Mount, const FMGCollisionBody& Body, FVector& OutLocation, FQuat& OutRotation,
               float& OutShapeScale)
{
	BodyWorld(Mount, Body, Body.LocalRotation.Quaternion(), OutLocation, OutRotation, OutShapeScale);
}

void BodyWorld(const FTransform& Mount, const FMGCollisionBody& Body, const FQuat& BodyRotation, FVector& OutLocation,
               FQuat& OutRotation, float& OutShapeScale)
{
	OutLocation   = Mount.TransformPosition(Body.LocalOffset);
	OutRotation   = Mount.GetRotation() * BodyRotation;
	OutShapeScale = static_cast<float>(Mount.GetScale3D().GetAbsMax());
}

FTransform FrameAsTransform(const FMGStrikeFrame& Frame, const FVector& Pivot, const FVector& ChainRoot)
{
	const FMGStrikePosture& Posture = Frame.Posture;
	const FVector Shift = Posture.ChainShift(ChainRoot, FVector::ZeroVector, Pivot.Z);
	const FVector P = Pivot + Shift;

	// Component space: shift, then turn about the (shifted) pivot.  Then the component's own transform.
	const FTransform Turn = FTransform(-P) * FTransform(Posture.AimRotation) * FTransform(P);
	return FTransform(Shift) * Turn * Frame.ComponentToWorld;
}

FTransform BlendTransform(const FTransform& A, const FTransform& B, const float Alpha)
{
	return FTransform(
		FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha).GetNormalized(),
		FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha),
		FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Alpha));
}

float ProbeError(const FMGStrikeSample& A, const FMGStrikeSample& B, const float ProbeReach)
{
	static const FVector Probes[] =
	{
		FVector::ZeroVector,
		FVector( 1, 0, 0), FVector(-1, 0, 0),
		FVector( 0, 1, 0), FVector( 0,-1, 0),
		FVector( 0, 0, 1), FVector( 0, 0,-1),
	};

	float Worst = 0.f;
	for (const FVector& Probe : Probes)
	{
		const FVector Local = Probe * ProbeReach;
		const FVector PA = A.Location + A.Rotation.RotateVector(Local);
		const FVector PB = B.Location + B.Rotation.RotateVector(Local);
		Worst = FMath::Max(Worst, static_cast<float>(FVector::Dist(PA, PB)));
	}
	return Worst;
}

namespace
{
	/** Is the straight interpolation from A to B within bounds?  Mid is the true pose half way. */
	bool IsWithinBounds(const FMGStrikeSample& A, const FMGStrikeSample& B, const FMGStrikeSample& Mid,
	                    const FMGAdaptiveSampling& Settings)
	{
		const float AngleDegrees = FMath::RadiansToDegrees(static_cast<float>(A.Rotation.AngularDistance(B.Rotation)));
		if (AngleDegrees > Settings.MaxAngleDegrees)
		{
			return false;
		}
		const FMGStrikeSample Interpolated = Interpolate(A, B, Mid.Time);
		return ProbeError(Interpolated, Mid, Settings.ProbeReach) <= Settings.MaxChordError;
	}

	void Refine(TFunctionRef<bool(float, FMGStrikeSample&)> Evaluate, const FMGStrikeSample& A, const FMGStrikeSample& B,
	            const FMGAdaptiveSampling& Settings, TArray<FMGStrikeSample>& Out, const int32 Depth)
	{
		// B is appended by the caller; this only ever inserts what lies strictly between.
		const float Span = B.Time - A.Time;
		if (Span <= Settings.MinStep * 2.f || Depth > 16)
		{
			return;
		}

		FMGStrikeSample Mid;
		if (!Evaluate(A.Time + Span * 0.5f, Mid))
		{
			return;
		}
		Mid.Time = A.Time + Span * 0.5f;

		if (IsWithinBounds(A, B, Mid, Settings))
		{
			return;
		}

		Refine(Evaluate, A, Mid, Settings, Out, Depth + 1);
		Out.Add(Mid);
		Refine(Evaluate, Mid, B, Settings, Out, Depth + 1);
	}
}

void SampleAdaptively(TFunctionRef<bool(float Time, FMGStrikeSample& Out)> Evaluate, const float Start, const float End,
                      const FMGAdaptiveSampling& Settings, TArray<FMGStrikeSample>& OutSamples)
{
	OutSamples.Reset();
	if (End <= Start)
	{
		return;
	}

	// Seed on an even grid, endpoints exact.  Integer steps, so long windows accrue no drift.
	const float BaseStep  = FMath::Max(Settings.BaseStep, Settings.MinStep);
	const int32 Intervals = FMath::Max(1, FMath::CeilToInt32((End - Start) / BaseStep));

	TArray<FMGStrikeSample, TInlineAllocator<64>> Seeds;
	for (int32 Step = 0; Step <= Intervals; ++Step)
	{
		const float Time = (Step == Intervals) ? End : Start + (End - Start) * (static_cast<float>(Step) / Intervals);
		FMGStrikeSample Sample;
		if (Evaluate(Time, Sample))
		{
			Sample.Time = Time;
			Seeds.Add(Sample);
		}
	}

	for (int32 i = 0; i < Seeds.Num(); ++i)
	{
		if (i > 0)
		{
			Refine(Evaluate, Seeds[i - 1], Seeds[i], Settings, OutSamples, 0);
		}
		OutSamples.Add(Seeds[i]);
	}
}
}
