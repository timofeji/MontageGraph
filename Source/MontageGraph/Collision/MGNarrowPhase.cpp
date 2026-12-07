// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGNarrowPhase.h"

#include "Chaos/ChaosEngineInterface.h"
#include "PhysicsInterfaceDeclaresCore.h"
#include "Chaos/GeometryQueries.h"
#include "Engine/HitResult.h"

namespace MGNarrowPhase
{
	bool Sweep(FHitResult& OutHit, const FVector& Start, const FVector& End, const FQuat& Rotation, const FCollisionShape& Swept,
	           const FCollisionShape& Target, const FVector& TargetLocation, const FQuat& TargetRotation)
	{
		if (Swept.IsLine() || Target.IsLine())
		{
			return false;
		}

		// The adapters build Chaos's geometry from an FCollisionShape and turn it the way a scene query does (a
		// capsule's axis is Z), so a body here and a body on a component are the same solid.
		const FPhysicsShapeAdapter SweptAdapter(Rotation, Swept);
		const FPhysicsShapeAdapter TargetAdapter(TargetRotation, Target);

		const FVector Delta  = End - Start;
		const double  Length = Delta.Size();
		// A sweep that does not move is an overlap test: any direction will do, and a hit can only be at its start.
		const FVector Dir = Length > UE_SMALL_NUMBER ? Delta / Length : FVector::XAxisVector;

		Chaos::FReal Distance = 0.;
		Chaos::FVec3 Position, Normal, FaceNormal;
		int32 FaceIndex = INDEX_NONE;
		if (!Chaos::SweepQuery(TargetAdapter.GetGeometry(), TargetAdapter.GetGeomPose(TargetLocation), SweptAdapter.GetGeometry(),
				SweptAdapter.GetGeomPose(Start), Dir, FMath::Max(Length, UE_SMALL_NUMBER), Distance, Position, Normal, FaceIndex,
				FaceNormal, /*Thickness=*/0., /*bComputeMTD=*/true))
		{
			return false;
		}

		OutHit = FHitResult();
		OutHit.bBlockingHit = true;
		OutHit.TraceStart   = Start;
		OutHit.TraceEnd     = End;
		OutHit.FaceIndex    = INDEX_NONE;
		OutHit.ImpactNormal = OutHit.Normal = FVector(Normal).GetSafeNormal();
		if (Distance <= 0.)
		{
			// Already touching at the start: Chaos gives the penetration as a negative distance, its direction, and
			// the deepest point.
			OutHit.bStartPenetrating = true;
			OutHit.PenetrationDepth  = static_cast<float>(-Distance);
			OutHit.Time              = 0.f;
			OutHit.Distance          = 0.f;
			OutHit.Location          = Start;
			OutHit.ImpactPoint       = Position;
			return true;
		}
		OutHit.Time        = Length > UE_SMALL_NUMBER ? static_cast<float>(FMath::Min(Distance / Length, 1.)) : 0.f;
		OutHit.Distance    = static_cast<float>(Distance);
		OutHit.Location    = Start + Dir * Distance;
		OutHit.ImpactPoint = Position;
		return true;
	}

	double Distance(const FCollisionShape& Shape, const FVector& Location, const FQuat& Rotation, const FVector& Point)
	{
		const FVector Local = Rotation.UnrotateVector(Point - Location);
		switch (Shape.ShapeType)
		{
		case ECollisionShape::Sphere:
			return Local.Size() - Shape.GetSphereRadius();
		case ECollisionShape::Capsule:
		{
			const double Half = Shape.GetCapsuleAxisHalfLength();
			const FVector OnAxis(0., 0., FMath::Clamp(Local.Z, -Half, Half));
			return FVector::Dist(Local, OnAxis) - Shape.GetCapsuleRadius();
		}
		case ECollisionShape::Box:
		{
			const FVector Beyond = Local.GetAbs() - FVector(Shape.GetBox());
			const double Outside = Beyond.ComponentMax(FVector::ZeroVector).Size();
			return Outside > 0. ? Outside : Beyond.GetMax();
		}
		default:
			return FVector::Dist(Point, Location);
		}
	}

	FBox Bounds(const FCollisionShape& Shape, const FVector& Location, const FQuat& Rotation)
	{
		switch (Shape.ShapeType)
		{
		case ECollisionShape::Sphere:
			return FBox::BuildAABB(Location, FVector(Shape.GetSphereRadius()));
		case ECollisionShape::Capsule:
		{
			const FVector Axis = Rotation.GetAxisZ() * Shape.GetCapsuleAxisHalfLength();
			const FVector Radius(Shape.GetCapsuleRadius());
			return FBox(Location - Axis.GetAbs() - Radius, Location + Axis.GetAbs() + Radius);
		}
		case ECollisionShape::Box:
		{
			const FVector Extent = Shape.GetBox();
			const FVector World = (Rotation.GetAxisX() * Extent.X).GetAbs() + (Rotation.GetAxisY() * Extent.Y).GetAbs()
				+ (Rotation.GetAxisZ() * Extent.Z).GetAbs();
			return FBox::BuildAABB(Location, World);
		}
		default:
			return FBox(Location, Location);
		}
	}
}
