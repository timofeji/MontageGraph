// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_CollisionCache.h"
#include "MGMontagePose.h"

#include "AnimPose.h"
#include "Algo/AllOf.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "MontageGraphEditorStyle.h"
#include "MontageGraphEditorSettings.h"
#include "MontageGraphEditorLog.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MGStrikeKinematics.h"
#include "MontageGraph/Collision/MotionCollisionBank.h"

UMotionTrackCollisionSegment::UMotionTrackCollisionSegment()
{
	const UMontageGraphEditorSettings* Settings = GetDefault<UMontageGraphEditorSettings>();
	SocketToSample = Settings->DefaultCollisionSocket;
	TraceChannel   = Settings->DefaultCollisionTraceChannel;
}

FMGAdaptiveSampling UMotionTrackCollisionSegment::GetSamplingSettings()
{
	const UMontageGraphEditorSettings* Settings = GetDefault<UMontageGraphEditorSettings>();
	FMGAdaptiveSampling Sampling;
	Sampling.BaseStep        = Settings->StrikeBaseStep;
	Sampling.MinStep         = Settings->StrikeMinStep;
	Sampling.MaxChordError   = Settings->StrikeMaxChordError;
	Sampling.MaxAngleDegrees = Settings->StrikeMaxStepAngle;
	Sampling.ProbeReach      = Settings->StrikeProbeReach;
	return Sampling;
}

namespace MGCollisionBake
{
	/** A bone's, or failing that a socket's, component-space pose in Pose. */
	static bool FindMountPose(const FAnimPose& Pose, const USkeletalMesh* Mesh, const USkeleton* Skeleton, const FName Mount,
	                          FTransform& Out)
	{
		TArray<FName> Bones;
		UAnimPoseExtensions::GetBoneNames(Pose, Bones);
		if (Bones.Contains(Mount))
		{
			Out = UAnimPoseExtensions::GetBonePose(Pose, Mount, EAnimPoseSpaces::World);
			return true;
		}

		// A socket: its parent bone, then its own offset.  Mesh sockets shadow skeleton sockets.
		const USkeletalMeshSocket* Socket = Mesh ? Mesh->FindSocket(Mount) : nullptr;
		if (!Socket && Skeleton)
		{
			Socket = Skeleton->FindSocket(Mount);
		}
		if (Socket && Bones.Contains(Socket->BoneName))
		{
			Out = Socket->GetSocketLocalTransform() * UAnimPoseExtensions::GetBonePose(Pose, Socket->BoneName, EAnimPoseSpaces::World);
			return true;
		}
		return false;
	}
}

TArray<FName> UMotionTrackCollisionSegment::FindAimChain(const UAnimMontage& Montage, const USkeletalMesh* Mesh)
{
	const USkeleton* Skeleton = Mesh ? Mesh->GetSkeleton() : Montage.GetSkeleton();
	const FReferenceSkeleton* RefSkeleton = Mesh ? &Mesh->GetRefSkeleton() : (Skeleton ? &Skeleton->GetReferenceSkeleton() : nullptr);
	return RefSkeleton ? MGMontagePose::FindAimChain(*RefSkeleton) : TArray<FName>();
}

bool UMotionTrackCollisionSegment::EvaluateSample(const UAnimMontage& Montage, const USkeletalMesh* Mesh,
                                                  const float MontageTime, FMGStrikeSample& Out) const
{
	return EvaluateSample(Montage, Mesh, MontageTime, FindAimChain(Montage, Mesh), Out);
}

bool UMotionTrackCollisionSegment::EvaluateSample(const UAnimMontage& Montage, const USkeletalMesh* Mesh,
                                                  const float MontageTime, const TConstArrayView<FName> AimChain,
                                                  FMGStrikeSample& Out) const
{
	if (SocketToSample.IsNone() || Montage.SlotAnimTracks.IsEmpty())
	{
		return false;
	}

	// The anim segment the slot plays at this time, mapped through it exactly as the montage player maps it.
	float PositionInAnim = 0.f;
	const UAnimSequence* Sequence = MGMontagePose::FindSequenceAt(Montage, SlotName, MontageTime, PositionInAnim);
	if (!Sequence)
	{
		return false;
	}

	// Compressed, on the bake mesh: what the game renders, at that character's proportions.
	FAnimPoseEvaluationOptions Options;
	Options.EvaluationType       = EAnimDataEvalType::Compressed;
	Options.OptionalSkeletalMesh = const_cast<USkeletalMesh*>(Mesh);
	Options.bExtractRootMotion   = false;

	FAnimPose Pose;
	UAnimPoseExtensions::GetAnimPoseAtTime(Sequence, PositionInAnim, Options, Pose);
	if (!UAnimPoseExtensions::IsValid(Pose))
	{
		return false;
	}

	const USkeleton* Skeleton = Sequence->GetSkeleton();
	const FReferenceSkeleton& RefSkeleton = Mesh ? Mesh->GetRefSkeleton() : Skeleton->GetReferenceSkeleton();
	if (RefSkeleton.GetNum() == 0)
	{
		return false;
	}

	FTransform MountCS;
	if (!MGCollisionBake::FindMountPose(Pose, Mesh, Skeleton, SocketToSample, MountCS))
	{
		return false;
	}

	// Component space, the root's own animation replaced by where the runtime renders the root.
	const FName      RootBone = RefSkeleton.GetBoneName(0);
	const FTransform Animated = UAnimPoseExtensions::GetBonePose(Pose, RootBone, EAnimPoseSpaces::World);
	const FTransform Rendered = MGMontagePose::RenderedRoot(*Sequence, Pose, RootBone, RefSkeleton, Options);
	const FTransform ToRendered = Animated.Inverse() * Rendered;

	const FTransform Mount = MountCS * ToRendered;
	Out.Time     = MontageTime;
	Out.Location = Mount.GetLocation();
	Out.Rotation = Mount.GetRotation().GetNormalized();

	const UMontageGraphEditorSettings* Settings = GetDefault<UMontageGraphEditorSettings>();
	TArray<FName> Bones;
	UAnimPoseExtensions::GetBoneNames(Pose, Bones);
	const auto BoneLocation = [&](const FName Bone, const FVector& Fallback)
	{
		return Bones.Contains(Bone)
			? ToRendered.TransformPosition(UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World).GetLocation())
			: Fallback;
	};
	Out.Pivot     = BoneLocation(Settings->StrikePivotBone, Rendered.GetLocation());
	Out.ChainRoot = BoneLocation(Settings->StrikeChainRootBone, Out.Pivot);

	// The aim chain, all of it or none: a sample without it turns rigidly about the pivot.
	Out.AimJointCount = 0;
	if (AimChain.Num() <= FMGStrikeSample::MaxAimJoints
		&& Algo::AllOf(AimChain, [&Bones](const FName Joint) { return Bones.Contains(Joint); }))
	{
		for (const FName Joint : AimChain)
		{
			Out.AimJoints[Out.AimJointCount++] = FVector3f(BoneLocation(Joint, FVector::ZeroVector));
		}
	}
	return true;
}

void UMotionTrackCollisionSegment::BuildSamples(const UAnimMontage& Montage, const USkeletalMesh* Mesh,
                                                TArray<FMGStrikeSample>& OutSamples) const
{
	const float Start = FMath::Max(0.f, static_cast<float>(StartTime));
	const float End   = FMath::Min(Montage.GetPlayLength(), static_cast<float>(EndTime));
	const TArray<FName> AimChain = FindAimChain(Montage, Mesh);
	MGStrike::SampleAdaptively([this, &Montage, Mesh, &AimChain](const float Time, FMGStrikeSample& Out)
	{
		return EvaluateSample(Montage, Mesh, Time, AimChain, Out);
	}, Start, End, GetSamplingSettings(), OutSamples);
}

UMontageTrack_CollisionCache::UMontageTrack_CollisionCache(const FObjectInitializer& ObjectInitializer)
{
	bAllowRename = true;
}

void UMontageTrack_CollisionCache::UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData)
{
	if (BakedData.CollisionTracer)
	{
		BakedData.CollisionTracer->ResetBank();
	}
}

void UMontageTrack_CollisionCache::BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
                                               UMontageGraph* OwnerGraph, const FString& DisplayName)
{
	UAnimMontage* Montage = BakedData.Montage;
	if (!Montage || Montage->GetPlayLength() <= 0.0 || Montage->SlotAnimTracks.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("UMontageTrack_CollisionCache::BakeToNode — node '%s' has no playable montage; "
			"skipping collision bake."), *DisplayName);
		return;
	}

	// Every collision track of a node accumulates into one bank, parented to the montage: the first track to
	// bake claims (and clears) it, the rest append.
	if (!BakedData.CollisionTracer)
	{
		// Same fallback the sequences track uses, so an unnamed node's bank is not called "_Collision".
		const FString BaseName = !DisplayName.IsEmpty()
			? DisplayName
			: (RuntimeNode && RuntimeNode->NodeId.IsValid()
				? FString::Printf(TEXT("Node_%s"), *RuntimeNode->NodeId.ToString(EGuidFormats::Short))
				: FString(TEXT("Node")));
		BakedData.CollisionTracer = CreateNewDataObject<UCollisionTracerBank>(Montage, FName(BaseName + TEXT("_Collision")));
		if (BakedData.CollisionTracer)
		{
			BakedData.CollisionTracer->ResetBank();
		}
	}

	UCollisionTracerBank* Bank = BakedData.CollisionTracer;
	if (!Bank)
	{
		return;
	}

	// The bake reference mesh, else the preview mesh: its proportions are the ones the bake records.
	const USkeletalMesh* Mesh = nullptr;
	if (OwnerGraph)
	{
		Mesh = OwnerGraph->BakeReferenceMesh.LoadSynchronous();
		if (!Mesh)
		{
			Mesh = OwnerGraph->GetPreviewMesh();
		}
	}
	if (!Mesh)
	{
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("Collision bake '%s': graph '%s' has neither a bake reference mesh nor a "
			"preview mesh; sampling on the skeleton's reference proportions, which may not be your character's."),
			*DisplayName, *GetNameSafe(OwnerGraph));
	}

	// Aim and crouch correction are recorded about these bones.  One missing from the skeleton makes
	// EvaluateSample fall back to the root, so the runtime turns and crouches the strike about the wrong
	// place: say so once per bake rather than once per sample.
	const UMontageGraphEditorSettings* Settings = GetDefault<UMontageGraphEditorSettings>();
	const USkeleton* BakeSkeleton = Mesh ? Mesh->GetSkeleton() : Montage->GetSkeleton();
	const FReferenceSkeleton* RefSkeleton = Mesh ? &Mesh->GetRefSkeleton()
		: (BakeSkeleton ? &BakeSkeleton->GetReferenceSkeleton() : nullptr);
	if (RefSkeleton && !Segments.IsEmpty())
	{
		const TPair<FName, const TCHAR*> RequiredBones[] = {
			{Settings->StrikePivotBone, TEXT("Strike Pivot Bone")},
			{Settings->StrikeChainRootBone, TEXT("Strike Chain Root Bone")},
			{Settings->StrikeAimEndBone, TEXT("Strike Aim End Bone")},
		};
		for (const TPair<FName, const TCHAR*>& Required : RequiredBones)
		{
			if (RefSkeleton->FindBoneIndex(Required.Key) == INDEX_NONE)
			{
				UE_LOG(LogMontageGraphEditor, Warning, TEXT("Collision bake '%s': bone '%s' (%s) is not on skeleton '%s', so aim "
					"and crouch correction is recorded about the root instead. Set %s in Project Settings > Plugins > "
					"Montage Graph to a bone of this skeleton."), *DisplayName, *Required.Key.ToString(), Required.Value,
					*GetNameSafe(BakeSkeleton), Required.Value);
			}
		}
	}

	// The aim chain each sample records, once per bake: say which joints, or that the aim will turn rigidly.
	const TArray<FName> AimChain = UMotionTrackCollisionSegment::FindAimChain(*Montage, Mesh);
	if (!Segments.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Log, TEXT("Collision bake '%s': aim chain %s."), *DisplayName,
			AimChain.IsEmpty() ? TEXT("not found, so the aim turns rigidly about the pivot")
				: *FString::JoinBy(AimChain, TEXT(" > "), [](const FName Joint) { return Joint.ToString(); }));
	}

	TArray<FMGStrikeSample> Samples;
	for (UDopeSheetTrackSegment* RawSegment : Segments)
	{
		const UMotionTrackCollisionSegment* Window = Cast<UMotionTrackCollisionSegment>(RawSegment);
		if (!Window)
		{
			continue;
		}
		if (Window->SocketToSample.IsNone() || Window->EndTime <= Window->StartTime)
		{
			UE_LOG(LogMontageGraphEditor, Warning, TEXT("Collision window '%s' of '%s' has no mount or no duration; skipping."),
				*Window->GetName(), *DisplayName);
			continue;
		}

		Window->BuildSamples(*Montage, Mesh, Samples);
		if (Samples.Num() < 2)
		{
			UE_LOG(LogMontageGraphEditor, Warning, TEXT("Collision window '%s' of '%s': mount '%s' could not be sampled over "
				"[%.3fs, %.3fs]; skipping."), *Window->GetName(), *DisplayName, *Window->SocketToSample.ToString(),
				Window->StartTime, Window->EndTime);
			continue;
		}

		const int32 DescIndex = Bank->BeginSegment();
		for (const FMGStrikeSample& Sample : Samples)
		{
			Bank->AppendSample(Sample);
		}

		FCollisionSweepSegment Meta;
		Meta.BodyTag      = Window->BodyTag;
		Meta.Mount        = Window->SocketToSample;
		Meta.StartTime    = Samples[0].Time;
		Meta.EndTime      = Samples.Last().Time;
		Meta.TraceChannel = Window->TraceChannel;
		Bank->FinalizeSegment(DescIndex, Meta);
	}

	Bank->MontageLength = Montage->GetPlayLength();
	Bank->BankVersion   = UCollisionTracerBank::CurrentBankVersion;
	Bank->SortAndValidate();
}

UObject* UMontageTrack_CollisionCache::GenerateNewDataAsset(UObject* Outer, FName Name)
{
	return NewObject<UCollisionTracerBank>(Outer, Name, RF_Public | RF_Standalone);
}

UDopeSheetTrackSegment* UMontageTrack_CollisionCache::MakeSegment()
{
	return NewObject<UMotionTrackCollisionSegment>(this, NAME_None, RF_Transactional);
}

const FText UMontageTrack_CollisionCache::GetTrackName() const
{
	return FText::FromString("Collision");
}

const FLinearColor UMontageTrack_CollisionCache::GetTrackColor() const
{
	return FColor(145, 5, 0, 255);
}

FSlateIcon UMontageTrack_CollisionCache::GetTrackIcon() const
{
	return FSlateIcon(FMontageGraphEditorStyle::Get().GetStyleSetName(), "MontageGraph.Icon.Tracers");
}
