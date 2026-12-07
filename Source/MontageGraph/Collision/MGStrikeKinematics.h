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
 *     BodyWorld(t) = Body · Posture(s, AimJoints(t), ChainRoot(t)) · Mount(t) · ComponentToWorld(t)
 *
 *   Mount(t)            baked, root-relative component space (FMGStrikeSample)
 *   Posture             what the fighter's stance does to the upper body that the montage cannot know:
 *                       a crouch under a layered slot, and the aim correction.  A pure function of
 *                       replicated state, read identically by the sweep and by the anim graph.  The aim
 *                       bends the baked chain joint by joint (AimChainMotion), the same functions the anim
 *                       graph's aim solver bends the drawn spine with.
 *   ComponentToWorld(t) the mesh component's transform at the sample's moment — the actor interpolated
 *                       across the tick, times the mesh's relative transform.  No bone is ever read.
 */

/** How the fighter's stance moves the baked upper body.  Identity leaves the bake as it is. */
struct MONTAGEGRAPH_API FMGStrikePosture
{
	/**
	 * The aim correction, in component space: the turn the arms receive.  The spine carries it in shares, the
	 * pivot AimPivotShare of it and each joint above a little more, up to all of it at the joint the arms hang
	 * off (MGStrike::AimChainMotion); a sample baked without its chain turns rigidly about its pivot instead.
	 */
	FQuat AimRotation = FQuat::Identity;

	/** How much of AimRotation the aim chain's first joint (the pivot, the hips) carries itself. */
	float AimPivotShare = 0.f;

	/** How far the fighter is into its crouched posture: 0 standing, 1 crouched. */
	float CrouchAlpha = 0.f;

	/**
	 * The share of the legs locomotion owns under the montage.  That share carries the upper body onto
	 * locomotion's blend root (StandChainRoot, CrouchChainRoot); the montage's own share keeps the clip's,
	 * dropped by CrouchDrop when crouched, the legs re-planted by IK (the same clip, lower).  1 for an attack
	 * layered over locomotion.
	 */
	float LegShare = 1.f;

	/** Where the slot's blend-root bone sits under a layered attack, standing, in component space.  Zero: unknown. */
	FVector StandChainRoot = FVector::ZeroVector;

	/** Where the slot's blend-root bone sits under a layered attack, crouched, in component space.  Zero: unknown. */
	FVector CrouchChainRoot = FVector::ZeroVector;

	/**
	 * How much of the clip's own blend-root motion, about its window's mean, the drawn blend root still follows
	 * under a layered attack: 0 holds it at the root above, 1 carries the clip's motion whole.
	 */
	float ChainRootFollow = 0.f;

	/** How far down a crouched full-body attack carries the upper body, in component space. */
	float CrouchDrop = 0.f;

	/**
	 * The lowest the crouch carries the pelvis, as a component-space height: a pose whose pelvis is already low (a
	 * lunge, a slam held at the floor) drops only to it, as far as the legs can fold.  0: no floor.
	 */
	float CrouchFloor = 0.f;

	bool IsIdentity() const
	{
		return AimRotation.Equals(FQuat::Identity, 1.e-6f) && CrouchAlpha <= 0.f && (StandChainRoot.IsZero() || LegShare <= 0.f);
	}

	/**
	 * How far the posture moves the upper body of a sample whose blend root is at SampleChainRoot and whose pelvis
	 * (its aim pivot) is PivotHeight up, in a window whose mean blend root is WindowChainRoot (zero: unknown, so no
	 * follow):
	 *
	 *     Layered(R) = R + ChainRootFollow * (SampleChainRoot - WindowChainRoot) - SampleChainRoot   (zero R or sample: none)
	 *     Shift      = lerp(-MontageDrop(PivotHeight) * Up,
	 *                       lerp(Layered(StandChainRoot), Layered(CrouchChainRoot), CrouchAlpha), LegShare)
	 */
	FVector ChainShift(const FVector& SampleChainRoot, const FVector& WindowChainRoot, float PivotHeight) const;

	/**
	 * How far the crouch carries the pelvis down on the montage's share of the legs, where the clip has it
	 * PelvisHeight up in component space: CrouchDropAt with this posture's crouch.
	 */
	float MontageDrop(float PelvisHeight) const;

	/**
	 * THE crouch drop, one function for the sweep, the hurt rig and the anim graph's aim solver (each with its own
	 * reading of the pelvis's height: baked, from the pose track, live):
	 *
	 *     CrouchDropAt = min(CrouchAlpha * CrouchDrop, max(0, PelvisHeight - CrouchFloor))      (CrouchFloor <= 0: no floor)
	 */
	static float CrouchDropAt(float CrouchAlpha, float CrouchDrop, float CrouchFloor, float PelvisHeight);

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

	/**
	 * How much of the aim turn joint Index of an aim chain has accumulated, as a rotation: PivotShare of Turn at
	 * the pivot (index 0), rising evenly to all of it at BranchIndex, the joint the arms hang off, and all of it
	 * above.  None below the chain (a negative index).
	 */
	MONTAGEGRAPH_API FQuat AimChainTurn(int32 Index, int32 BranchIndex, float PivotShare, const FQuat& Turn);

	/**
	 * One joint of the aim chain turning by its own share, Accumulated over ParentAccumulated, about itself: the
	 * motion of everything the joint carries, given the motion its parent gave it and where the animation put the
	 * joint (component space).  Composed as a transform applied after the animated pose: Animated * Motion.
	 * Turning each joint about itself keeps every bone's length, and the increments telescope, so the joint the
	 * arms hang off carries the whole turn.
	 */
	MONTAGEGRAPH_API FTransform AimChainStep(const FTransform& ParentMotion, const FQuat& Accumulated,
	                                         const FQuat& ParentAccumulated, const FVector& Joint);

	/**
	 * The motion the aim correction gives the joint the arms hang off, the last of Joints (pivot first, the
	 * animated positions in component space): AimChainStep folded up the chain, with AimChainTurn's shares.
	 * Identity for an empty chain.
	 */
	MONTAGEGRAPH_API FTransform AimChainMotion(TConstArrayView<FVector> Joints, const FQuat& Turn, float PivotShare);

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
