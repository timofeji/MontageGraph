// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "CollisionShape.h"
#include "UObject/Interface.h"

#include "MGStrikeTarget.generated.h"

class UPrimitiveComponent;

/** One body of a strike target, placed in the world where it is now. */
struct FMGTargetBody
{
	FCollisionShape Shape;
	FVector Location = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;

	/** What a hit on this body reports: FHitResult::BoneName and FHitResult::Item. */
	FName Bone;
	int32 Item = INDEX_NONE;
};

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UMGStrikeTarget : public UInterface
{
	GENERATED_BODY()
};

/**
 * Something strikes reach as a set of bodies the game places, rather than through the physics scene: a fighter,
 * whose bodies follow its animation as the game models it (UMGCollisionSubsystem::RegisterTarget).
 *
 * The solver asks for the bodies only of a target some sweep this tick may reach, once per pass, and sweeps
 * each of them with MGNarrowPhase.  A hit reports the target's component, so its owner is the actor struck, and
 * the body's bone and item.
 */
class MONTAGEGRAPH_API IMGStrikeTarget
{
	GENERATED_BODY()

public:
	/** The component a hit reports (FHitResult::Component).  Its owner is the actor struck.  None: not a target. */
	virtual UPrimitiveComponent* GetStrikeTargetComponent() const = 0;

	/** A box no body leaves until the next solver pass.  An invalid box takes the target out of this pass. */
	virtual FBox GetStrikeTargetBounds() const = 0;

	/** The bodies where they are now, in world space.  Game thread only. */
	virtual void GetStrikeTargetBodies(TArray<FMGTargetBody>& OutBodies) const = 0;
};
