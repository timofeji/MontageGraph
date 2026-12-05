// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "CollisionShape.h"
#include "GameplayTagContainer.h"

#include "MGCollisionBody.generated.h"

class UPhysicsAsset;
class USkeletalMesh;
struct FReferenceSkeleton;

UENUM(BlueprintType)
enum class EMontageCollisionType : uint8
{
	Sphere,
	Box  = 2,
	Capsule
};

/**
 * One sweepable shape and where it sits relative to the mount it rides on.
 *
 * Never authored by hand.  Bodies come from physics assets — a weapon part's, edited in PhAT, or the
 * fighter's own for a fist or a foot — through MGCollision::AppendPhysicsAssetBodies, so a weapon's
 * melee reach and the shape it lands with when dropped are one fact.
 */
USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FMGCollisionBody
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Shape")
	EMontageCollisionType ShapeType = EMontageCollisionType::Box;

	/** Box half-extents. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Shape",
		meta = (EditCondition = "ShapeType == EMontageCollisionType::Box", EditConditionHides))
	FVector BoxExtent = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Shape",
		meta = (EditCondition = "ShapeType == EMontageCollisionType::Capsule", EditConditionHides))
	float CapsuleRadius = 0.f;

	/** Half-height INCLUDING the caps, as FCollisionShape wants it.  The capsule runs along local Z. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Shape",
		meta = (EditCondition = "ShapeType == EMontageCollisionType::Capsule", EditConditionHides))
	float CapsuleHalfHeight = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Shape",
		meta = (EditCondition = "ShapeType == EMontageCollisionType::Sphere", EditConditionHides))
	float SphereRadius = 0.f;

	/** Centre of the shape in the mount's frame. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Placement")
	FVector LocalOffset = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Placement")
	FRotator LocalRotation = FRotator::ZeroRotator;

	FORCEINLINE FTransform GetLocalTransform() const { return FTransform(LocalRotation, LocalOffset); }

	/** Half-extents / radii packed as Box (X,Y,Z), Capsule (Radius, HalfHeight, 0), Sphere (Radius, 0, 0). */
	FORCEINLINE FVector GetPackedExtent() const
	{
		switch (ShapeType)
		{
		case EMontageCollisionType::Box:     return BoxExtent;
		case EMontageCollisionType::Capsule: return FVector(CapsuleRadius, CapsuleHalfHeight, 0.f);
		case EMontageCollisionType::Sphere:  return FVector(SphereRadius, 0.f, 0.f);
		default:                             return FVector::ZeroVector;
		}
	}

	/** The physics shape to sweep with, grown by a uniform scale (the mesh's, inherited through the mount). */
	FORCEINLINE FCollisionShape MakeCollisionShape(const float Scale = 1.f) const
	{
		const FVector Extent = GetPackedExtent() * Scale;
		switch (ShapeType)
		{
		case EMontageCollisionType::Box:     return FCollisionShape::MakeBox(Extent);
		case EMontageCollisionType::Capsule: return FCollisionShape::MakeCapsule(Extent.X, Extent.Y);
		case EMontageCollisionType::Sphere:  return FCollisionShape::MakeSphere(Extent.X);
		default:                             return FCollisionShape::MakeBox(FVector::ZeroVector);
		}
	}

	FORCEINLINE bool IsSweepable() const { return !GetPackedExtent().IsNearlyZero(); }

	/** Signed distance to the primitive in its own frame. */
	double DistanceToSurface(FVector P) const
	{
		if (ShapeType == EMontageCollisionType::Sphere)
			return P.Size() - SphereRadius;
		if (ShapeType == EMontageCollisionType::Capsule)
		{
			const double Shaft = FMath::Max(0.f, CapsuleHalfHeight - CapsuleRadius);
			P.Z -= FMath::Clamp(P.Z, -Shaft, Shaft);
			return P.Size() - CapsuleRadius;
		}
		const FVector D = P.GetAbs() - BoxExtent;
		return D.ComponentMax(FVector::ZeroVector).Size() + FMath::Min(0., D.GetMax());
	}

	/** Radius of the sphere about LocalOffset that encloses the shape. */
	FORCEINLINE float GetBoundingRadius() const
	{
		switch (ShapeType)
		{
		case EMontageCollisionType::Box:     return static_cast<float>(BoxExtent.Size());
		case EMontageCollisionType::Capsule: return FMath::Max(CapsuleHalfHeight, CapsuleRadius);
		case EMontageCollisionType::Sphere:  return SphereRadius;
		default:                             return 0.f;
		}
	}

	/** Distance from the mount to the farthest point of the shape — how far out this body reaches. */
	FORCEINLINE float GetReach() const { return static_cast<float>(LocalOffset.Size()) + GetBoundingRadius(); }
};


/** One body a consumer supplies to the sweep, named by the tag collision windows match against. */
USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FMGNamedCollisionBody
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Body")
	FGameplayTag Tag;

	/** The physics-asset bone this body came from — what a designer selects in PhAT to change it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Body")
	FName SourceBone = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Body", meta = (ShowOnlyInnerProperties))
	FMGCollisionBody Body;
};


/**
 * A body one collision window sweeps this tick.  A copy, not a reference into the consumer's set: hit
 * callbacks run mid-sweep and may change what the fighter holds.
 */
struct FMGResolvedBody
{
	FMGCollisionBody Body;

	/** The body's own tag, finer than the window's when a parent tag matched several bodies. */
	FGameplayTag Tag;

	/** True when nothing the wielder holds matched and this is one of the wielder's own bodies. */
	bool bIsFallback = false;
};

using FMGResolvedBodyArray = TArray<FMGResolvedBody, TInlineAllocator<4>>;

/** Striking part and its mount at contact, from a live or rewound sweep. */
struct FMGContactPose
{
	FGameplayTag Role;
	FTransform Mount = FTransform::Identity;
	FVector Velocity = FVector::ZeroVector;
	/** Seconds between this contact and its dispatch, including rewind for a validated hit. */
	float Age = 0.f;

	/** Follow the same point on the striking body through both poses, including rotation about the hand. */
	void MeasureVelocity(const FTransform& Before, const FTransform& After, const FVector& WorldPoint, float Seconds)
	{
		const FVector Local = Mount.InverseTransformPosition(WorldPoint);
		Velocity = Seconds > UE_SMALL_NUMBER
			? (After.TransformPosition(Local) - Before.TransformPosition(Local)) / Seconds : FVector::ZeroVector;
	}
};


namespace MGCollision
{
	/**
	 * THE rule for which bodies a collision window sweeps.  Every reader goes through here.
	 *
	 *   - Every body in Set whose tag MATCHES the window's tag, hierarchically: Weapon.Body sweeps the head
	 *     AND the haft; Weapon.Body.Head only the head.
	 *   - Nothing matched (unarmed, an untagged window, or a weapon without that body): every body in
	 *     Fallback — the wielder's own bodies on the window's mount, a fist or a foot.
	 */
	inline void GatherMatchingBodies(const TConstArrayView<FMGNamedCollisionBody> Set, const FGameplayTag& WindowTag,
	                                 const TConstArrayView<FMGNamedCollisionBody> Fallback, FMGResolvedBodyArray& Out)
	{
		Out.Reset();

		if (WindowTag.IsValid())
		{
			for (const FMGNamedCollisionBody& Named : Set)
			{
				if (Named.Tag.MatchesTag(WindowTag) && Named.Body.IsSweepable())
				{
					Out.Add({ Named.Body, Named.Tag, false });
				}
			}
		}

		if (Out.IsEmpty())
		{
			for (const FMGNamedCollisionBody& Named : Fallback)
			{
				if (Named.Body.IsSweepable())
				{
					Out.Add({ Named.Body, Named.Tag.IsValid() ? Named.Tag : WindowTag, true });
				}
			}
		}
	}

	/** One box enclosing every body, in the shared mount frame.  For consumers that draw a window as one band. */
	MONTAGEGRAPH_API FMGCollisionBody MakeEnvelope(TConstArrayView<FMGResolvedBody> Bodies);

	/** A bone's reference-pose transform in component space. */
	MONTAGEGRAPH_API FTransform GetRefPoseComponentTransform(const FReferenceSkeleton& RefSkeleton, int32 BoneIndex);

	/**
	 * Where a mount (bone or socket) sits in Mesh's reference pose, in component space, and the bone it hangs
	 * from.  False when Mesh has neither.
	 */
	MONTAGEGRAPH_API bool FindMountRefTransform(const USkeletalMesh& Mesh, FName Mount, FTransform& OutComponent,
	                                            FName& OutBone);

	/**
	 * Every sphere, box and capsule of PhysicsAsset that Filter accepts, given its bone and the primitive's own
	 * name in PhAT, re-expressed relative to a mount at MountComponent (component-space reference pose).
	 * Filter also names the body's tag.  Convex and tapered elements are skipped: a scene sweep cannot use them.
	 */
	MONTAGEGRAPH_API void AppendPhysicsAssetBodies(const UPhysicsAsset& PhysicsAsset, const FReferenceSkeleton& RefSkeleton,
	                                               const FTransform& MountComponent,
	                                               TFunctionRef<bool(FName Bone, FName Shape, FGameplayTag& OutTag)> Filter,
	                                               TArray<FMGNamedCollisionBody>& Out);

	/**
	 * A fighter's own bodies for a window that follows Mount: those on the mount bone, or on its nearest
	 * ancestor that has any (a weapon socket's hand).  Placed relative to the mount.  PhysicsAsset is the one
	 * the fighter's mesh component uses; null falls back to the mesh's own.
	 */
	MONTAGEGRAPH_API void GatherSelfBodies(const USkeletalMesh& Mesh, const UPhysicsAsset* PhysicsAsset, FName Mount,
	                                       TArray<FMGNamedCollisionBody>& Out);
}
