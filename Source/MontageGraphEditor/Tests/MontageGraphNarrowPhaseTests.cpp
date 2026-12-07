// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/HitResult.h"
#include "Misc/AutomationTest.h"
#include "MontageGraph/Collision/MGNarrowPhase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMontageGraphNarrowPhaseSweepTest, "MontageGraph.Collision.NarrowPhase.Sweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMontageGraphNarrowPhaseSweepTest::RunTest(const FString& Parameters)
{
	const FCollisionShape Ball  = FCollisionShape::MakeSphere(5.f);
	const FCollisionShape Head  = FCollisionShape::MakeSphere(10.f);
	const FVector Start(0.f, 0.f, 0.f);
	const FVector End(100.f, 0.f, 0.f);
	constexpr float Tolerance = 0.05f;

	FHitResult Hit;
	if (TestTrue(TEXT("A ball swept at a sphere meets it"),
			MGNarrowPhase::Sweep(Hit, Start, End, FQuat::Identity, Ball, Head, FVector(50.f, 0.f, 0.f), FQuat::Identity)))
	{
		TestEqual(TEXT("...when the surfaces touch: 35 of 100 cm"), Hit.Time, .35f, .005f);
		TestEqual(TEXT("...its centre there"), Hit.Location, FVector(35.f, 0.f, 0.f), Tolerance);
		TestEqual(TEXT("...the contact on the sphere's surface"), Hit.ImpactPoint, FVector(40.f, 0.f, 0.f), Tolerance);
		TestEqual(TEXT("...facing the ball"), Hit.ImpactNormal, FVector(-1.f, 0.f, 0.f), .01f);
		TestTrue(TEXT("...a blocking hit"), Hit.bBlockingHit);
		TestFalse(TEXT("...not one it started in"), Hit.bStartPenetrating);
	}
	TestFalse(TEXT("A sphere 30 cm off the line is missed by a 5 cm ball"),
		MGNarrowPhase::Sweep(Hit, Start, End, FQuat::Identity, Ball, Head, FVector(50.f, 30.f, 0.f), FQuat::Identity));

	if (TestTrue(TEXT("A ball that starts inside a sphere hits it"),
			MGNarrowPhase::Sweep(Hit, Start, End, FQuat::Identity, Ball, Head, FVector(2.f, 0.f, 0.f), FQuat::Identity)))
	{
		TestTrue(TEXT("...starting in it"), Hit.bStartPenetrating);
		TestEqual(TEXT("...at time 0"), Hit.Time, 0.f);
		TestEqual(TEXT("...as deep as the overlap"), Hit.PenetrationDepth, 13.f, .1f);
	}

	// A capsule's axis is Z, as on a component: an upright 50 cm half-height, 10 cm radius capsule spans z -50..50.
	const FCollisionShape Torso = FCollisionShape::MakeCapsule(10.f, 50.f);
	const FVector TorsoAt(50.f, 0.f, 40.f);
	if (TestTrue(TEXT("A ball meets an upright capsule's side"),
			MGNarrowPhase::Sweep(Hit, FVector(0.f, 0.f, 70.f), FVector(100.f, 0.f, 70.f), FQuat::Identity, Ball, Torso, TorsoAt,
				FQuat::Identity)))
	{
		TestEqual(TEXT("...35 cm along"), Hit.Time, .35f, .005f);
	}
	TestFalse(TEXT("...and passes 5 cm over its top"),
		MGNarrowPhase::Sweep(Hit, FVector(0.f, 0.f, 105.f), FVector(100.f, 0.f, 105.f), FQuat::Identity, Ball, Torso, TorsoAt,
			FQuat::Identity));
	TestTrue(TEXT("A capsule laid along Y blocks a ball 30 cm to its side in Y"),
		MGNarrowPhase::Sweep(Hit, FVector(0.f, 30.f, 0.f), FVector(100.f, 30.f, 0.f), FQuat::Identity, Ball, Torso,
			FVector(50.f, 0.f, 0.f), FRotator(0.f, 0.f, 90.f).Quaternion()));

	// A box turned 45 degrees about Z shows the ball an edge: 10 * sqrt(2) cm in front of its centre.
	const FCollisionShape Crate = FCollisionShape::MakeBox(FVector(10.f));
	if (TestTrue(TEXT("A ball meets a turned box's edge"),
			MGNarrowPhase::Sweep(Hit, Start, End, FQuat::Identity, Ball, Crate, FVector(50.f, 0.f, 0.f),
				FRotator(0.f, 45.f, 0.f).Quaternion())))
	{
		TestEqual(TEXT("...at its edge"), Hit.Time, (50.f - 10.f * UE_SQRT_2 - 5.f) / 100.f, .005f);
	}
	if (TestTrue(TEXT("A swept box meets a sphere"),
			MGNarrowPhase::Sweep(Hit, Start, End, FQuat::Identity, FCollisionShape::MakeBox(FVector(5.f)), Head,
				FVector(50.f, 0.f, 0.f), FQuat::Identity)))
	{
		TestEqual(TEXT("...when its face touches"), Hit.Time, .35f, .005f);
	}

	TestTrue(TEXT("A sweep that does not move finds an overlap"),
		MGNarrowPhase::Sweep(Hit, Start, Start, FQuat::Identity, Ball, Head, FVector(8.f, 0.f, 0.f), FQuat::Identity)
		&& Hit.bStartPenetrating);
	TestFalse(TEXT("...and nothing where there is none"),
		MGNarrowPhase::Sweep(Hit, Start, Start, FQuat::Identity, Ball, Head, FVector(50.f, 0.f, 0.f), FQuat::Identity));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMontageGraphNarrowPhaseDistanceTest, "MontageGraph.Collision.NarrowPhase.Distance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMontageGraphNarrowPhaseDistanceTest::RunTest(const FString& Parameters)
{
	const FCollisionShape Sphere  = FCollisionShape::MakeSphere(10.f);
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(10.f, 50.f);
	const FCollisionShape Box     = FCollisionShape::MakeBox(FVector(10.f, 20.f, 30.f));
	const FVector Origin = FVector::ZeroVector;
	const FQuat   Level  = FQuat::Identity;

	TestEqual(TEXT("Outside a sphere"), MGNarrowPhase::Distance(Sphere, Origin, Level, FVector(20.f, 0.f, 0.f)), 10.);
	TestEqual(TEXT("Inside a sphere is negative"), MGNarrowPhase::Distance(Sphere, Origin, Level, FVector(5.f, 0.f, 0.f)), -5.);
	TestEqual(TEXT("Above a capsule's cap"), MGNarrowPhase::Distance(Capsule, Origin, Level, FVector(0.f, 0.f, 60.f)), 10.);
	TestEqual(TEXT("Beside a capsule"), MGNarrowPhase::Distance(Capsule, Origin, Level, FVector(30.f, 0.f, 0.f)), 20.);
	TestEqual(TEXT("A laid capsule turns with its rotation"),
		MGNarrowPhase::Distance(Capsule, Origin, FRotator(90.f, 0.f, 0.f).Quaternion(), FVector(60.f, 0.f, 0.f)), 10., 1.e-3);
	TestEqual(TEXT("Off a box's face"), MGNarrowPhase::Distance(Box, Origin, Level, FVector(15.f, 0.f, 0.f)), 5.);
	TestEqual(TEXT("Off a box's corner"), MGNarrowPhase::Distance(Box, Origin, Level, FVector(13.f, 24.f, 30.f)), 5.);
	TestEqual(TEXT("Inside a box, by its nearest face"), MGNarrowPhase::Distance(Box, Origin, Level, FVector(5.f, 0.f, 0.f)), -5.);

	const FBox Turned = MGNarrowPhase::Bounds(Box, FVector(100.f, 0.f, 0.f), FRotator(0.f, 90.f, 0.f).Quaternion());
	TestEqual(TEXT("A box turned a quarter about Z swaps its X and Y extents"), Turned.GetExtent(), FVector(20.f, 10.f, 30.f), 1.e-3f);
	TestEqual(TEXT("...about its centre"), Turned.GetCenter(), FVector(100.f, 0.f, 0.f), 1.e-3f);
	TestEqual(TEXT("An upright capsule's box"), MGNarrowPhase::Bounds(Capsule, Origin, Level).GetExtent(), FVector(10.f, 10.f, 50.f), 1.e-3f);
	return true;
}

#endif
