// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGCollisionBody.h"
#include "MontageGraph/MontageGraphTypes.h"
#include "Misc/ScopeLock.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"

FMGCollisionBody MGCollision::MakeEnvelope(const TConstArrayView<FMGResolvedBody> Bodies)
{
	if (Bodies.Num() == 1)
	{
		return Bodies[0].Body;
	}

	FBox Envelope(ForceInit);
	for (const FMGResolvedBody& Resolved : Bodies)
	{
		const FMGCollisionBody& Body = Resolved.Body;
		if (!Body.IsSweepable())
		{
			continue;
		}

		FVector Half;
		switch (Body.ShapeType)
		{
		case EMontageCollisionType::Box:     Half = Body.BoxExtent;                                                           break;
		case EMontageCollisionType::Capsule: Half = FVector(Body.CapsuleRadius, Body.CapsuleRadius, Body.CapsuleHalfHeight); break;
		case EMontageCollisionType::Sphere:  Half = FVector(Body.SphereRadius);                                               break;
		default:                             continue;
		}

		const FTransform Local = Body.GetLocalTransform();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Sign((Corner & 1) ? 1.f : -1.f, (Corner & 2) ? 1.f : -1.f, (Corner & 4) ? 1.f : -1.f);
			Envelope += Local.TransformPosition(Half * Sign);
		}
	}

	if (!Envelope.IsValid)
	{
		return Bodies.Num() > 0 ? Bodies[0].Body : FMGCollisionBody();
	}

	FMGCollisionBody Result;
	Result.ShapeType   = EMontageCollisionType::Box;
	Result.BoxExtent   = Envelope.GetExtent();
	Result.LocalOffset = Envelope.GetCenter();
	return Result;
}

FTransform MGCollision::GetRefPoseComponentTransform(const FReferenceSkeleton& RefSkeleton, int32 BoneIndex)
{
	const TArray<FTransform>& Local = RefSkeleton.GetRefBonePose();
	FTransform Component = FTransform::Identity;
	while (BoneIndex != INDEX_NONE && Local.IsValidIndex(BoneIndex))
	{
		Component = Component * Local[BoneIndex];
		BoneIndex = RefSkeleton.GetParentIndex(BoneIndex);
	}
	return Component;
}

bool MGCollision::FindMountRefTransform(const USkeletalMesh& Mesh, const FName Mount, FTransform& OutComponent, FName& OutBone)
{
	const FReferenceSkeleton& RefSkeleton = Mesh.GetRefSkeleton();

	const int32 BoneIndex = RefSkeleton.FindBoneIndex(Mount);
	if (BoneIndex != INDEX_NONE)
	{
		OutComponent = GetRefPoseComponentTransform(RefSkeleton, BoneIndex);
		OutBone      = Mount;
		return true;
	}

	// A socket: its parent bone, then its own offset.  Mesh sockets shadow skeleton sockets, as the mesh does.
	if (const USkeletalMeshSocket* Socket = Mesh.FindSocket(Mount))
	{
		const int32 Parent = RefSkeleton.FindBoneIndex(Socket->BoneName);
		if (Parent != INDEX_NONE)
		{
			OutComponent = Socket->GetSocketLocalTransform() * GetRefPoseComponentTransform(RefSkeleton, Parent);
			OutBone      = Socket->BoneName;
			return true;
		}
	}
	return false;
}

void MGCollision::AppendPhysicsAssetBodies(const UPhysicsAsset& PhysicsAsset, const FReferenceSkeleton& RefSkeleton,
                                           const FTransform& MountComponent,
                                           TFunctionRef<bool(FName Bone, FName Shape, FGameplayTag& OutTag)> Filter,
                                           TArray<FMGNamedCollisionBody>& Out)
{
	for (const TObjectPtr<USkeletalBodySetup>& Setup : PhysicsAsset.SkeletalBodySetups)
	{
		if (!Setup)
		{
			continue;
		}

		const int32 BoneIndex = RefSkeleton.FindBoneIndex(Setup->BoneName);
		if (BoneIndex == INDEX_NONE)
		{
			continue;
		}

		// Element (bone space) -> component space -> mount space.  A bone's reference-pose scale sizes its shapes, as
		// it does where the physics asset is instantiated on the mesh: PhAT draws them that way and the dropped weapon
		// collides that way, so a rig exported ten times large (a root bone scaled 10) is authored in its
		// bone's units.  The transform carries the scale into the element's offset; the sizes take it here.
		FTransform BoneComponent = GetRefPoseComponentTransform(RefSkeleton, BoneIndex);
		const FVector BoneScale = BoneComponent.GetScale3D();
		const float ShapeScale = FMath::Max(static_cast<float>(UE_KINDA_SMALL_NUMBER),
			static_cast<float>((FMath::Abs(BoneScale.X) + FMath::Abs(BoneScale.Y) + FMath::Abs(BoneScale.Z)) / 3.0));
		FTransform Mount = MountComponent;
		Mount.SetScale3D(FVector::OneVector);

		const auto Emit = [&](const FKShapeElem& Element, const FTransform& ElementInBone, const FMGCollisionBody& Shape)
		{
			FGameplayTag Tag;
			if (!Filter(Setup->BoneName, Element.GetName(), Tag))
			{
				return;
			}

			const FTransform InMount = (ElementInBone * BoneComponent).GetRelativeTransform(Mount);

			FMGNamedCollisionBody& Named = Out.AddDefaulted_GetRef();
			Named.Tag                        = Tag;
			Named.SourceBone                 = Setup->BoneName;
			Named.Body                       = Shape;
			Named.Body.BoxExtent            *= ShapeScale;
			Named.Body.CapsuleRadius        *= ShapeScale;
			Named.Body.CapsuleHalfHeight    *= ShapeScale;
			Named.Body.SphereRadius         *= ShapeScale;
			Named.Body.LocalOffset           = InMount.GetLocation();
			Named.Body.LocalRotation         = InMount.Rotator();
		};

		const FKAggregateGeom& Geom = Setup->AggGeom;
		for (const FKSphereElem& Sphere : Geom.SphereElems)
		{
			FMGCollisionBody Shape;
			Shape.ShapeType    = EMontageCollisionType::Sphere;
			Shape.SphereRadius = Sphere.Radius;
			Emit(Sphere, Sphere.GetTransform(), Shape);
		}
		for (const FKBoxElem& Box : Geom.BoxElems)
		{
			FMGCollisionBody Shape;
			Shape.ShapeType = EMontageCollisionType::Box;
			Shape.BoxExtent = FVector(Box.X, Box.Y, Box.Z) * 0.5f;
			Emit(Box, Box.GetTransform(), Shape);
		}
		for (const FKSphylElem& Sphyl : Geom.SphylElems)
		{
			FMGCollisionBody Shape;
			Shape.ShapeType         = EMontageCollisionType::Capsule;
			Shape.CapsuleRadius     = Sphyl.Radius;
			Shape.CapsuleHalfHeight = Sphyl.Length * 0.5f + Sphyl.Radius;
			Emit(Sphyl, Sphyl.GetTransform(), Shape);
		}
	}
}

void MGCollision::GatherSelfBodies(const USkeletalMesh& Mesh, const UPhysicsAsset* PhysicsAsset, const FName Mount,
                                   TArray<FMGNamedCollisionBody>& Out)
{
	if (!PhysicsAsset)
	{
		PhysicsAsset = Mesh.GetPhysicsAsset();
	}
	if (!PhysicsAsset)
	{
		return;
	}

	FTransform MountComponent;
	FName      MountBone;
	if (!FindMountRefTransform(Mesh, Mount, MountComponent, MountBone))
	{
		return;
	}

	// The mount bone, or the nearest ancestor that has a body.
	const FReferenceSkeleton& RefSkeleton = Mesh.GetRefSkeleton();
	int32 Climbed = 0;
	for (int32 BoneIndex = RefSkeleton.FindBoneIndex(MountBone); BoneIndex != INDEX_NONE;
	     BoneIndex = RefSkeleton.GetParentIndex(BoneIndex), ++Climbed)
	{
		const FName Bone = RefSkeleton.GetBoneName(BoneIndex);
		if (PhysicsAsset->FindBodyIndex(Bone) == INDEX_NONE)
		{
			continue;
		}

		// One level up is the usual case (a socket bone under the hand).  Further up, the strike sweeps a
		// body that may be far from the mount -- the forearm, the spine -- so say so, once per mesh and mount.
		if (Climbed > 1)
		{
			static FCriticalSection    WarnedLock;
			static TSet<FString>       Warned;
			const FString Key = FString::Printf(TEXT("%s|%s"), *Mesh.GetPathName(), *Mount.ToString());
			bool bFirst = false;
			{
				FScopeLock Lock(&WarnedLock);
				Warned.Add(Key, &bFirst);
				bFirst = !bFirst;
			}
			if (bFirst)
			{
				UE_LOG(LogMontageGraph, Warning,
					TEXT("Mount '%s' on %s has no physics body of its own; its strike uses the body on '%s', %d bones up. "
					     "Give the mount bone a body in %s, or pick a mount that has one."),
					*Mount.ToString(), *Mesh.GetName(), *Bone.ToString(), Climbed, *PhysicsAsset->GetName());
			}
		}

		AppendPhysicsAssetBodies(*PhysicsAsset, RefSkeleton, MountComponent,
			[Bone](const FName Candidate, FName, FGameplayTag&) { return Candidate == Bone; }, Out);
		return;
	}
}
