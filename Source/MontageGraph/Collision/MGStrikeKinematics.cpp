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
	return Out;
}

FTransform PostureMount(const FMGStrikeSample& Sample, const FMGStrikePosture& Posture)
{
	FVector Location = Sample.Location;
	FQuat   Rotation = Sample.Rotation;
	FVector Pivot    = Sample.Pivot;

	// Crouch: where locomotion owns the legs it owns everything below the blend root, so the whole upper
	// body (mount and pivot alike) rides on the crouched blend root instead of the montage's own.
	if (Posture.CrouchAlpha > 0.f)
	{
		const FVector Shift = (Posture.CrouchChainRoot - Sample.ChainRoot) * FMath::Clamp(Posture.CrouchAlpha, 0.f, 1.f);
		Location += Shift;
		Pivot    += Shift;
	}

	// Aim: a rigid rotation of the upper body about the pivot.
	if (!Posture.AimRotation.Equals(FQuat::Identity, 1.e-6f))
	{
		Location = Pivot + Posture.AimRotation.RotateVector(Location - Pivot);
		Rotation = Posture.AimRotation * Rotation;
	}

	return FTransform(Rotation, Location);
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
	const FVector Shift = Posture.CrouchAlpha > 0.f
		? (Posture.CrouchChainRoot - ChainRoot) * FMath::Clamp(Posture.CrouchAlpha, 0.f, 1.f)
		: FVector::ZeroVector;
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
