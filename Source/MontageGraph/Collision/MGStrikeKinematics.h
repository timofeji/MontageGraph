// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "MGCollisionBody.h"
#include "MotionCollisionBank.h"

/**
 * THE strike kinematics.  Every consumer that turns a baked collision sample into a place in the world goes
 * through here: the bake's adaptive sampler, the live sweep, the clash volumes, the editor preview, the
 * game's own consumers (reach tests, swing arcs, trails, cut marks).  One definition, so none of them can
 * disagree about where a weapon is.
 *
 *     BodyWorld(t) = Body · Posture(s, Pivot(t), ChainRoot(t)) · Mount(t) · ComponentToWorld(t)
 *
 *   Mount(t)            baked, root-relative component space (FMGStrikeSample)
 *   Posture             what the fighter's stance does to the upper body that the montage cannot know:
 *                       a crouch under a layered slot, and the aim correction.  A pure function of
 *                       replicated state, read identically by the sweep and by the anim graph.
 *   ComponentToWorld(t) the mesh component's transform at the sample's moment — the actor interpolated
 *                       across the tick, times the mesh's relative transform.  No bone is ever read.
 */

/** How the fighter's stance moves the baked upper body.  Identity leaves the bake as it is. */
struct MONTAGEGRAPH_API FMGStrikePosture
{
	/** A rigid rotation of the upper body about the baked pivot, in component space (the aim correction). */
	FQuat AimRotation = FQuat::Identity;

	/**
	 * How far the upper body is carried to the crouched blend root: the crouch blend times the share of the
	 * legs locomotion owns under the montage.  0 when standing, or when the montage owns the legs (the
	 * fighter stands up into a full-body attack and the baked pose is already the rendered one).
	 */
	float CrouchAlpha = 0.f;

	/** Where the slot's blend-root bone sits in the crouched pose, in component space. */
	FVector CrouchChainRoot = FVector::ZeroVector;

	bool IsIdentity() const { return AimRotation.Equals(FQuat::Identity, 1.e-6f) && CrouchAlpha <= 0.f; }

	/**
	 * The aim rotation for a control pitch and a yaw offset from the actor's facing, expressed in the
	 * component space of a mesh whose relative rotation to the actor is MeshRelativeRotation.
	 *
	 * Pitch is clamped to ±MaxPitch, or looking straight down folds the arc through the floor.
	 */
	static FQuat MakeAimRotation(float ControlPitch, float YawOffset, const FQuat& MeshRelativeRotation, float MaxPitch);
};

/** Everything needed to put one sample in the world. */
struct MONTAGEGRAPH_API FMGStrikeFrame
{
	/** The mesh component's world transform at the sample's moment. */
	FTransform ComponentToWorld = FTransform::Identity;

	FMGStrikePosture Posture;
};

/**
 * The frame at both ends of one tick's sweep window.  Samples between the two montage times get the frame
 * interpolated to their own moment, so a lunge sweeps its early samples from where the fighter was then,
 * not from where the tick ends.
 */
struct MONTAGEGRAPH_API FMGStrikeFrameSpan
{
	FMGStrikeFrame Begin;
	FMGStrikeFrame End;
	float BeginTime = 0.f;
	float EndTime   = 0.f;

	static FMGStrikeFrameSpan Constant(const FMGStrikeFrame& Frame)
	{
		FMGStrikeFrameSpan Span;
		Span.Begin = Frame;
		Span.End   = Frame;
		return Span;
	}

	FMGStrikeFrame At(float Time) const;
};

/** Error bounds for the bake's adaptive sampler. */
struct MONTAGEGRAPH_API FMGAdaptiveSampling
{
	/** Seed spacing.  Every interval this long is sampled at least once; bisection only ever adds. */
	float BaseStep = 1.f / 60.f;

	/** Never bisect below this. */
	float MinStep = 1.f / 960.f;

	/** Max distance between the true pose and the interpolated one, measured ProbeReach out on every axis. */
	float MaxChordError = 1.f;

	/** Max rotation of the mount between two consecutive samples. */
	float MaxAngleDegrees = 4.f;

	/** How far out from the mount the chord error is measured: the longest reach a body of this style has. */
	float ProbeReach = 150.f;
};

namespace MGStrike
{
	/** Pose at Time between two samples: positions lerped, rotation slerped. */
	MONTAGEGRAPH_API FMGStrikeSample Interpolate(const FMGStrikeSample& A, const FMGStrikeSample& B, float Time);

	/** The mount in component space with the posture applied. */
	MONTAGEGRAPH_API FTransform PostureMount(const FMGStrikeSample& Sample, const FMGStrikePosture& Posture);

	/** The mount in the world.  Carries the component's scale. */
	MONTAGEGRAPH_API FTransform MountWorld(const FMGStrikeSample& Sample, const FMGStrikeFrame& Frame);

	/**
	 * One body's world pose given its mount's world transform.  Location and rotation only; ShapeScale is
	 * the uniform scale its shape must be grown by (the mesh's, inherited by anything attached to it).
	 */
	MONTAGEGRAPH_API void BodyWorld(const FTransform& MountWorld, const FMGCollisionBody& Body,
	                                FVector& OutLocation, FQuat& OutRotation, float& OutShapeScale);

	/** The same, with Body.LocalRotation already converted (BodyRotation): for loops over many mounts of one body. */
	MONTAGEGRAPH_API void BodyWorld(const FTransform& MountWorld, const FMGCollisionBody& Body, const FQuat& BodyRotation,
	                                FVector& OutLocation, FQuat& OutRotation, float& OutShapeScale);

	/**
	 * A whole baked window pictured with one transform (the swing-arc meshes): the frame with the posture's
	 * aim turn applied about one representative Pivot, and its crouch as a shift of ChainRoot.  Exact for
	 * the sample those came from, an approximation for the rest — the sweep itself never uses this.
	 */
	MONTAGEGRAPH_API FTransform FrameAsTransform(const FMGStrikeFrame& Frame, const FVector& Pivot, const FVector& ChainRoot);

	/** Translation lerped, rotation slerped, scale lerped. */
	MONTAGEGRAPH_API FTransform BlendTransform(const FTransform& A, const FTransform& B, float Alpha);

	/**
	 * Sample [Start, End] with error-bounded spacing.  Evaluate returns the true pose at a time (false where
	 * the animation has no pose, which leaves a gap).  Seeds at BaseStep, endpoints included, then bisects
	 * any interval whose midpoint strays from the interpolation by more than MaxChordError at ProbeReach, or
	 * whose ends are more than MaxAngleDegrees apart.  Output is in increasing time.
	 */
	MONTAGEGRAPH_API void SampleAdaptively(TFunctionRef<bool(float Time, FMGStrikeSample& Out)> Evaluate,
	                                       float Start, float End, const FMGAdaptiveSampling& Settings,
	                                       TArray<FMGStrikeSample>& OutSamples);

	/** Largest distance, over the probe points, between two poses of the mount. */
	MONTAGEGRAPH_API float ProbeError(const FMGStrikeSample& A, const FMGStrikeSample& B, float ProbeReach);
}
