// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "CollisionShape.h"

struct FHitResult;

/**
 * One shape swept against one other, with no physics scene in between: what the strike solver tests a target's
 * bodies with (UMGCollisionSubsystem), since a fighter's bodies are placed by the game each tick rather than
 * kept as physics bodies.  The arithmetic is Chaos's own (Chaos::SweepQuery, the narrowphase a scene sweep and
 * UPrimitiveComponent::SweepComponent run), so a body hit here is hit exactly where a component of the same
 * shape would be.
 */
namespace MGNarrowPhase
{
	/**
	 * Sweep Swept, turned by Rotation, from Start to End against Target placed at TargetLocation and TargetRotation.
	 * On a hit fills OutHit as a component sweep does: Time (0 to 1 along the sweep), Distance, Location (the swept
	 * shape's centre at contact), ImpactPoint and ImpactNormal (on Target, facing the swept shape), Normal,
	 * TraceStart and TraceEnd, and bBlockingHit.  A shape that already overlaps Target at Start hits at Time 0 with
	 * bStartPenetrating and PenetrationDepth.  Leaves the component, actor, bone and item to the caller.
	 */
	MONTAGEGRAPH_API bool Sweep(FHitResult& OutHit, const FVector& Start, const FVector& End, const FQuat& Rotation,
	                            const FCollisionShape& Swept, const FCollisionShape& Target, const FVector& TargetLocation,
	                            const FQuat& TargetRotation);

	/** How far Point is outside Shape placed at Location and Rotation: negative inside, by the depth to its surface. */
	MONTAGEGRAPH_API double Distance(const FCollisionShape& Shape, const FVector& Location, const FQuat& Rotation, const FVector& Point);

	/** The box Shape covers at Location and Rotation. */
	MONTAGEGRAPH_API FBox Bounds(const FCollisionShape& Shape, const FVector& Location, const FQuat& Rotation);
}
