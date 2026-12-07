// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"

class UAnimMontage;
class UAnimSequence;
class USkeletalMesh;
struct FAnimPose;
struct FAnimPoseEvaluationOptions;
struct FReferenceSkeleton;

/**
 * Reading a montage's pose at bake time the way the game draws it.  The collision bake samples its mounts through
 * these, and so can anything else baked against the same montages (a fighter's whole-body pose for its hurt bodies),
 * so the two never disagree about which clip plays when or where the root is.
 */
namespace MGMontagePose
{
	/**
	 * The sequence Slot plays at MontageTime and the time within it (play rate, start offset, looping), as the montage
	 * player maps it.  A slot the montage does not have falls back to its first, which single-slot montages are.  Null
	 * when nothing plays then.
	 */
	MONTAGEGRAPHEDITOR_API const UAnimSequence* FindSequenceAt(const UAnimMontage& Montage, FName Slot, float MontageTime,
	                                                           float& OutTimeInSequence);

	/**
	 * Where the runtime puts the mesh root for Sequence posed as Pose, in component space.  Root motion is extracted
	 * onto the capsule and the root locked (by RootMotionRootLock); a sequence without root motion renders its root as
	 * animated.
	 */
	MONTAGEGRAPHEDITOR_API FTransform RenderedRoot(const UAnimSequence& Sequence, const FAnimPose& Pose, FName RootBone,
	                                               const FReferenceSkeleton& RefSkeleton, const FAnimPoseEvaluationOptions& Options);

	/**
	 * The aim chain an aim solver bends on RefSkeleton, as the editor settings name its ends: from
	 * StrikePivotBone up toward StrikeAimEndBone, then only as far as the last joint something else hangs off (the
	 * clavicles), the tip's own children not counting.  That joint carries the whole aim, and everything that hangs off
	 * it, the arms and the weapon, is carried rigidly.  Pivot first.  Empty when the bones are missing or the chain is
	 * longer than a collision sample records (FMGStrikeSample::MaxAimJoints).
	 */
	MONTAGEGRAPHEDITOR_API TArray<FName> FindAimChain(const FReferenceSkeleton& RefSkeleton);

	/**
	 * Bones' component-space transforms with Sequence at Time on Mesh (compressed, at Mesh's proportions), the root's
	 * own animation replaced by where the runtime renders the root.  False when the pose does not evaluate or Mesh has
	 * no bone of that name.
	 */
	MONTAGEGRAPHEDITOR_API bool EvaluateBones(const UAnimSequence& Sequence, float Time, const USkeletalMesh& Mesh,
	                                          TConstArrayView<FName> Bones, TArray<FTransform>& Out);
}
