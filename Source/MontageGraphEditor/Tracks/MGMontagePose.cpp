// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGMontagePose.h"

#include "AnimPose.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "MontageGraph/Collision/MotionCollisionBank.h"
#include "MontageGraphEditorSettings.h"

const UAnimSequence* MGMontagePose::FindSequenceAt(const UAnimMontage& Montage, const FName Slot, const float MontageTime,
                                                   float& OutTimeInSequence)
{
	OutTimeInSequence = 0.f;
	if (Montage.SlotAnimTracks.IsEmpty())
	{
		return nullptr;
	}

	const FAnimTrack* SlotTrack = &Montage.SlotAnimTracks[0].AnimTrack;
	for (const FSlotAnimationTrack& Track : Montage.SlotAnimTracks)
	{
		if (Track.SlotName == Slot)
		{
			SlotTrack = &Track.AnimTrack;
			break;
		}
	}

	for (const FAnimSegment& Segment : SlotTrack->AnimSegments)
	{
		if (MontageTime < Segment.StartPos || MontageTime > Segment.StartPos + Segment.GetLength())
		{
			continue;
		}
		float Position = 0.f;
		if (const UAnimSequence* Sequence = Cast<UAnimSequence>(Segment.GetAnimationData(MontageTime, Position)))
		{
			OutTimeInSequence = Position;
			return Sequence;
		}
	}
	return nullptr;
}

FTransform MGMontagePose::RenderedRoot(const UAnimSequence& Sequence, const FAnimPose& Pose, const FName RootBone,
                                       const FReferenceSkeleton& RefSkeleton, const FAnimPoseEvaluationOptions& Options)
{
	const FTransform Animated = UAnimPoseExtensions::GetBonePose(Pose, RootBone, EAnimPoseSpaces::World);
	if (!Sequence.bEnableRootMotion && !Sequence.bForceRootLock)
	{
		return Animated;
	}

	switch (Sequence.RootMotionRootLock)
	{
	case ERootMotionRootLock::Zero:
		return FTransform::Identity;
	case ERootMotionRootLock::AnimFirstFrame:
	{
		FAnimPose First;
		UAnimPoseExtensions::GetAnimPoseAtTime(&Sequence, 0.0, Options, First);
		return UAnimPoseExtensions::GetBonePose(First, RootBone, EAnimPoseSpaces::World);
	}
	case ERootMotionRootLock::RefPose:
	default:
		return RefSkeleton.GetNum() > 0 ? RefSkeleton.GetRefBonePose()[0] : FTransform::Identity;
	}
}

TArray<FName> MGMontagePose::FindAimChain(const FReferenceSkeleton& RefSkeleton)
{
	const UMontageGraphEditorSettings* Settings = GetDefault<UMontageGraphEditorSettings>();
	const int32 PivotIndex = RefSkeleton.FindBoneIndex(Settings->StrikePivotBone);
	TArray<int32> Chain;
	for (int32 Walk = RefSkeleton.FindBoneIndex(Settings->StrikeAimEndBone); Walk != INDEX_NONE; Walk = RefSkeleton.GetParentIndex(Walk))
	{
		Chain.Insert(Walk, 0);
		if (Walk == PivotIndex)
		{
			break;
		}
	}
	if (PivotIndex == INDEX_NONE || Chain.IsEmpty() || Chain[0] != PivotIndex)
	{
		return {};
	}

	int32 BranchIndex = INDEX_NONE;
	for (int32 Bone = 0; Bone < RefSkeleton.GetNum(); ++Bone)
	{
		const int32 ParentChainIndex = Chain.Contains(Bone) ? INDEX_NONE : Chain.Find(RefSkeleton.GetParentIndex(Bone));
		if (ParentChainIndex != INDEX_NONE && ParentChainIndex != Chain.Num() - 1)
		{
			BranchIndex = FMath::Max(BranchIndex, ParentChainIndex);
		}
	}
	if (BranchIndex == INDEX_NONE)
	{
		BranchIndex = FMath::Max(Chain.Num() - 2, 0);
	}
	if (BranchIndex >= FMGStrikeSample::MaxAimJoints)
	{
		return {};
	}

	TArray<FName> Out;
	for (int32 Index = 0; Index <= BranchIndex; ++Index)
	{
		Out.Add(RefSkeleton.GetBoneName(Chain[Index]));
	}
	return Out;
}

bool MGMontagePose::EvaluateBones(const UAnimSequence& Sequence, const float Time, const USkeletalMesh& Mesh,
                                  const TConstArrayView<FName> Bones, TArray<FTransform>& Out)
{
	Out.Reset(Bones.Num());

	FAnimPoseEvaluationOptions Options;
	Options.EvaluationType       = EAnimDataEvalType::Compressed;
	Options.OptionalSkeletalMesh = const_cast<USkeletalMesh*>(&Mesh);
	Options.bExtractRootMotion   = false;

	FAnimPose Pose;
	UAnimPoseExtensions::GetAnimPoseAtTime(&Sequence, Time, Options, Pose);
	const FReferenceSkeleton& RefSkeleton = Mesh.GetRefSkeleton();
	if (!UAnimPoseExtensions::IsValid(Pose) || RefSkeleton.GetNum() == 0)
	{
		return false;
	}

	TArray<FName> Names;
	UAnimPoseExtensions::GetBoneNames(Pose, Names);
	const FName      RootBone   = RefSkeleton.GetBoneName(0);
	const FTransform Animated   = UAnimPoseExtensions::GetBonePose(Pose, RootBone, EAnimPoseSpaces::World);
	const FTransform ToRendered = Animated.Inverse() * RenderedRoot(Sequence, Pose, RootBone, RefSkeleton, Options);

	for (const FName Bone : Bones)
	{
		if (!Names.Contains(Bone))
		{
			Out.Reset();
			return false;
		}
		Out.Add(UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World) * ToRendered);
	}
	return true;
}
