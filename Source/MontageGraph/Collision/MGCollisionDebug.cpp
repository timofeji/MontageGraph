// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGCollisionDebug.h"

#include "HAL/IConsoleManager.h"
#include "MGCollisionDebugComponent.h"
#include "MGCollisionSubsystem.h"

namespace MGCollisionDebugCVars
{
	static int32 Level = 0;
	static FAutoConsoleVariableRef CVarLevel(
		TEXT("MontageGraph.ShowCollisionTracers"),
		Level,
		TEXT("Draw melee collision.  0: off.  1: each live body as a shaded volume, the surface its sweep ")
		TEXT("covered, hits and strike contacts.  2: also labels, and the prefilter regions the solver ")
		TEXT("tested instead of sweeping.  Everything fades in world time, so Slomo 0 freezes the picture."),
		ECVF_Cheat);

	static float TrailSeconds = 0.6f;
	static FAutoConsoleVariableRef CVarTrailSeconds(
		TEXT("MontageGraph.Debug.TrailSeconds"),
		TrailSeconds,
		TEXT("World seconds the surface a sweep covered stays on screen."),
		ECVF_Cheat);

	static float HitSeconds = 2.f;
	static FAutoConsoleVariableRef CVarHitSeconds(
		TEXT("MontageGraph.IntersectionDebugHitTime"),
		HitSeconds,
		TEXT("World seconds a hit (impact point, normal, the pose that struck) stays on screen."),
		ECVF_Cheat);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Frame
// ─────────────────────────────────────────────────────────────────────────────

void FMGCollisionDebugFrame::Reset()
{
	Solids.Reset();
	Lines.Reset();
	Triangles.Reset();
	Labels.Reset();
}

void FMGCollisionDebugFrame::Append(const FMGCollisionDebugFrame& Other, const float Fade)
{
	if (Fade >= 1.f)
	{
		Solids.Append(Other.Solids);
		Lines.Append(Other.Lines);
		Triangles.Append(Other.Triangles);
		Labels.Append(Other.Labels);
		return;
	}

	const auto Faded = [Fade](FLinearColor Color)
	{
		Color.A *= Fade;
		return Color;
	};

	for (const FSolid& Solid : Other.Solids)
	{
		FSolid& Copy = Solids.Add_GetRef(Solid);
		Copy.Color = Faded(Solid.Color);
	}
	for (const FLine& Line : Other.Lines)
	{
		FLine& Copy = Lines.Add_GetRef(Line);
		Copy.Color = Faded(Line.Color);
	}
	for (const FTriangle& Triangle : Other.Triangles)
	{
		FTriangle& Copy = Triangles.Add_GetRef(Triangle);
		Copy.Color = Faded(Triangle.Color);
	}
	for (const FLabel& Label : Other.Labels)
	{
		FLabel& Copy = Labels.Add_GetRef(Label);
		Copy.Color = Faded(Label.Color);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Draw
// ─────────────────────────────────────────────────────────────────────────────

FMGCollisionDebugFrame& FMGCollisionDebugDraw::Frame(const float LifetimeSeconds)
{
	if (LifetimeSeconds <= 0.f)
	{
		return Immediate;
	}

	// One batch per lifetime per flush: everything a tick adds with the same lifetime is born together.
	for (const TUniquePtr<FTimedBatch>& Batch : Timed)
	{
		if (Batch->BirthTime < 0.0 && FMath::IsNearlyEqual(Batch->Lifetime, LifetimeSeconds))
		{
			return Batch->Items;
		}
	}

	// Heap-allocated so a reference handed out here survives the next call adding a batch.
	TUniquePtr<FTimedBatch>& Batch = Timed.Add_GetRef(MakeUnique<FTimedBatch>());
	Batch->Lifetime = LifetimeSeconds;
	return Batch->Items;
}

void FMGCollisionDebugDraw::Flush(UMGCollisionDebugComponent& Target, const double WorldTime)
{
	Composite.Reset();

	// Timed first, oldest first, so this frame's live state draws over the trail it is leaving.
	for (int32 Index = 0; Index < Timed.Num();)
	{
		FTimedBatch& Batch = *Timed[Index];
		if (Batch.BirthTime < 0.0)
		{
			Batch.BirthTime = WorldTime;
		}

		// Clamped: a world whose clock restarted (a new PIE session reusing the solver) must not
		// resurrect a batch at full strength or keep it forever.
		const double Age = FMath::Max(WorldTime - Batch.BirthTime, 0.0);
		if (Age >= Batch.Lifetime || Batch.Items.IsEmpty() || WorldTime < Batch.BirthTime)
		{
			Timed.RemoveAt(Index);
			continue;
		}

		const float Fade = 1.f - static_cast<float>(Age / Batch.Lifetime);
		Composite.Append(Batch.Items, Fade);
		++Index;
	}

	Composite.Append(Immediate);
	Immediate.Reset();

	bSubmittedContent = !Composite.IsEmpty();
	Target.Submit(Composite);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Painter
// ─────────────────────────────────────────────────────────────────────────────

namespace
{
	constexpr int32 RingSides = 24;
	constexpr int32 ArcSides  = 12;

	FLinearColor WithIntensity(FLinearColor Color, const float Scale)
	{
		Color.A *= Scale;
		return Color;
	}

	void AddLine(FMGCollisionDebugFrame& Out, const FVector& A, const FVector& B, const FLinearColor& Color, const float Thickness)
	{
		if (Color.A > KINDA_SMALL_NUMBER)
		{
			Out.Lines.Add({ A, B, Color, Thickness });
		}
	}

	void AddArc(FMGCollisionDebugFrame& Out, const FVector& Center, const FVector& AxisX, const FVector& AxisY,
	            const double Radius, const double StartAngle, const double EndAngle, const int32 Sides,
	            const FLinearColor& Color, const float Thickness)
	{
		FVector Previous = Center + Radius * (FMath::Cos(StartAngle) * AxisX + FMath::Sin(StartAngle) * AxisY);
		for (int32 Side = 1; Side <= Sides; ++Side)
		{
			const double Angle = FMath::Lerp(StartAngle, EndAngle, static_cast<double>(Side) / Sides);
			const FVector Point = Center + Radius * (FMath::Cos(Angle) * AxisX + FMath::Sin(Angle) * AxisY);
			AddLine(Out, Previous, Point, Color, Thickness);
			Previous = Point;
		}
	}

	void AddBoxEdges(FMGCollisionDebugFrame& Out, const FVector& Center, const FQuat& Rotation, const FVector& Extent,
	                 const FLinearColor& Color, const float Thickness)
	{
		FVector Corners[8];
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const FVector Local((Index & 1) ? Extent.X : -Extent.X,
			                    (Index & 2) ? Extent.Y : -Extent.Y,
			                    (Index & 4) ? Extent.Z : -Extent.Z);
			Corners[Index] = Center + Rotation.RotateVector(Local);
		}

		// Each corner joins the three that differ from it in exactly one bit.
		for (int32 Index = 0; Index < 8; ++Index)
		{
			for (const int32 Bit : { 1, 2, 4 })
			{
				if (!(Index & Bit))
				{
					AddLine(Out, Corners[Index], Corners[Index | Bit], Color, Thickness);
				}
			}
		}
	}

	void AddShapeEdges(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape, const FVector& Center,
	                   const FQuat& Rotation, const FLinearColor& Color, const float Thickness)
	{
		const FVector X = Rotation.GetAxisX();
		const FVector Y = Rotation.GetAxisY();
		const FVector Z = Rotation.GetAxisZ();

		switch (Shape.ShapeType)
		{
		case ECollisionShape::Box:
			AddBoxEdges(Out, Center, Rotation, Shape.GetExtent(), Color, Thickness);
			break;

		case ECollisionShape::Sphere:
		{
			const double Radius = Shape.GetSphereRadius();
			AddArc(Out, Center, X, Y, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			AddArc(Out, Center, X, Z, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			AddArc(Out, Center, Y, Z, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			break;
		}

		case ECollisionShape::Capsule:
		{
			const double Radius  = Shape.GetCapsuleRadius();
			const double CylHalf = FMath::Max(Shape.GetCapsuleHalfHeight() - Radius, 0.0);
			const FVector Top    = Center + Z * CylHalf;
			const FVector Bottom = Center - Z * CylHalf;

			AddArc(Out, Top,    X, Y, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			AddArc(Out, Bottom, X, Y, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			for (const FVector& Side : { X, -X, Y, -Y })
			{
				AddLine(Out, Top + Side * Radius, Bottom + Side * Radius, Color, Thickness);
			}
			AddArc(Out, Top,    X,  Z, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
			AddArc(Out, Top,    Y,  Z, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
			AddArc(Out, Bottom, X, -Z, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
			AddArc(Out, Bottom, Y, -Z, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
			break;
		}

		default:
			break;
		}
	}

	/** The sphere a contact test swept: both ends, and the four lines that join them. */
	void AddSweptSphere(FMGCollisionDebugFrame& Out, const FVector& Start, const FVector& End, const double Radius,
	                    const FLinearColor& Color, const float Thickness)
	{
		const FVector Path = End - Start;
		const FVector Axis = Path.IsNearlyZero() ? FVector::UpVector : Path.GetUnsafeNormal();
		FVector Side, Up;
		Axis.FindBestAxisVectors(Side, Up);

		AddArc(Out, Start, Side, Up, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
		if (!Path.IsNearlyZero())
		{
			AddArc(Out, End, Side, Up, Radius, 0.0, UE_TWO_PI, RingSides, Color, Thickness);
			for (const FVector& Offset : { Side, -Side, Up, -Up })
			{
				AddLine(Out, Start + Offset * Radius, End + Offset * Radius, Color, Thickness);
			}
		}
		AddArc(Out, End,   Side,  Axis, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
		AddArc(Out, Start, Side, -Axis, Radius, 0.0, UE_PI, ArcSides, Color, Thickness);
	}
}

FLinearColor MGCollisionDebug::GetToneColor(const EMGCollisionTone Tone)
{
	// Picked as a set: warm for "this is dangerous now", cool for "this is not", and every pair that has
	// to be told apart at a glance (live/hit, selected/warning, won/lost) far apart in hue.
	switch (Tone)
	{
	case EMGCollisionTone::Live:     return FLinearColor::FromSRGBColor(FColor(255, 170,  40));
	case EMGCollisionTone::Hit:      return FLinearColor::FromSRGBColor(FColor(255,  48,  88));
	case EMGCollisionTone::Pending:  return FLinearColor::FromSRGBColor(FColor(140, 160, 190));
	case EMGCollisionTone::Selected: return FLinearColor::FromSRGBColor(FColor( 70, 220, 255));
	case EMGCollisionTone::Warning:  return FLinearColor::FromSRGBColor(FColor(255,  80, 220));
	case EMGCollisionTone::Won:      return FLinearColor::FromSRGBColor(FColor( 70, 225, 130));
	case EMGCollisionTone::Lost:     return FLinearColor::FromSRGBColor(FColor(255,  48,  88));
	case EMGCollisionTone::Mutual:   return FLinearColor::FromSRGBColor(FColor(180, 140, 255));
	case EMGCollisionTone::Probe:    return FLinearColor::FromSRGBColor(FColor( 60, 200, 180));
	case EMGCollisionTone::Neutral:
	default:                         return FLinearColor::FromSRGBColor(FColor(245, 245, 250));
	}
}

bool MGCollisionDebug::GetSpine(const FCollisionShape& Shape, FVector& OutLocalA, FVector& OutLocalB)
{
	switch (Shape.ShapeType)
	{
	case ECollisionShape::Box:
	{
		// Along the longest axis: a blade's length, a haft's length, the wide face of a hammer head.
		const FVector Extent = Shape.GetExtent();
		const int32 Axis = Extent.X >= Extent.Y
			? (Extent.X >= Extent.Z ? 0 : 2)
			: (Extent.Y >= Extent.Z ? 1 : 2);
		FVector Half = FVector::ZeroVector;
		Half[Axis] = Extent[Axis];
		OutLocalA = -Half;
		OutLocalB =  Half;
		return true;
	}

	case ECollisionShape::Capsule:
		// The capsule's full length, tip to tip.  A capsule no longer than it is wide is a sphere here.
		if (Shape.GetCapsuleHalfHeight() > Shape.GetCapsuleRadius() + KINDA_SMALL_NUMBER)
		{
			OutLocalA = FVector(0.f, 0.f, -Shape.GetCapsuleHalfHeight());
			OutLocalB = FVector(0.f, 0.f,  Shape.GetCapsuleHalfHeight());
			return true;
		}
		return false;

	default:
		return false;
	}
}

void MGCollisionDebug::AddVolume(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape, const FVector& Location,
                                 const FQuat& Rotation, const FLinearColor& Color, const FMGCollisionDebugStyle& Style)
{
	if (Shape.IsNearlyZero())
	{
		return;
	}

	Out.Solids.Add({ Shape, Location, Rotation, WithIntensity(Color, Style.FillOpacity) });
	AddShapeEdges(Out, Shape, Location, Rotation, WithIntensity(Color, 0.9f), Style.OutlineThickness);
}

void MGCollisionDebug::AddOutline(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape, const FVector& Location,
                                  const FQuat& Rotation, const FLinearColor& Color, const float Thickness)
{
	if (!Shape.IsNearlyZero())
	{
		AddShapeEdges(Out, Shape, Location, Rotation, Color, Thickness);
	}
}

void MGCollisionDebug::AddSweep(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape,
                                const FVector& LocationA, const FQuat& RotationA,
                                const FVector& LocationB, const FQuat& RotationB,
                                const FLinearColor& Color, const FMGCollisionDebugStyle& Style)
{
	FVector LocalA, LocalB;
	if (!GetSpine(Shape, LocalA, LocalB))
	{
		// No long axis: the centre's path, and a faint ghost at each sample so the size still reads.
		AddLine(Out, LocationA, LocationB, WithIntensity(Color, 0.7f), Style.GhostThickness);
		AddShapeEdges(Out, Shape, LocationB, RotationB, WithIntensity(Color, 0.18f), 0.f);
		return;
	}

	const FVector A0 = LocationA + RotationA.RotateVector(LocalA);
	const FVector A1 = LocationA + RotationA.RotateVector(LocalB);
	const FVector B0 = LocationB + RotationB.RotateVector(LocalA);
	const FVector B1 = LocationB + RotationB.RotateVector(LocalB);

	const FLinearColor Surface = WithIntensity(Color, Style.SweepOpacity);
	Out.Triangles.Add({ A0, A1, B1, Surface });
	Out.Triangles.Add({ A0, B1, B0, Surface });

	// The two ends' paths edge the surface; a faint rung at each sample shows how densely it was sampled.
	AddLine(Out, A1, B1, WithIntensity(Color, 0.75f), Style.GhostThickness);
	AddLine(Out, A0, B0, WithIntensity(Color, 0.45f), Style.GhostThickness);
	AddLine(Out, B0, B1, WithIntensity(Color, 0.22f), 0.f);
}

void MGCollisionDebug::AddForecast(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape,
                                   const TConstArrayView<FVector> Locations, const TConstArrayView<FQuat> Rotations,
                                   const FLinearColor& Color, const FMGCollisionDebugStyle& Style)
{
	const int32 Count = FMath::Min(Locations.Num(), Rotations.Num());
	if (Count < 2)
	{
		return;
	}

	FVector LocalA = FVector::ZeroVector;
	FVector LocalB = FVector::ZeroVector;
	const bool bSpine = GetSpine(Shape, LocalA, LocalB);

	const FLinearColor Lead  = WithIntensity(Color, 0.55f);
	const FLinearColor Trail = WithIntensity(Color, 0.3f);

	// Every other step: a dotted path, so the forecast never reads as something already swept.
	for (int32 Index = 0; Index + 1 < Count; Index += 2)
	{
		if (bSpine)
		{
			AddLine(Out, Locations[Index] + Rotations[Index].RotateVector(LocalB),
			             Locations[Index + 1] + Rotations[Index + 1].RotateVector(LocalB), Lead, 0.f);
			AddLine(Out, Locations[Index] + Rotations[Index].RotateVector(LocalA),
			             Locations[Index + 1] + Rotations[Index + 1].RotateVector(LocalA), Trail, 0.f);
		}
		else
		{
			AddLine(Out, Locations[Index], Locations[Index + 1], Lead, 0.f);
		}
	}

	// Where the window closes.
	AddShapeEdges(Out, Shape, Locations[Count - 1], Rotations[Count - 1], WithIntensity(Color, 0.35f), Style.GhostThickness);
}

void MGCollisionDebug::AddHit(FMGCollisionDebugFrame& Out, const FVector& ImpactPoint, const FVector& ImpactNormal,
                              const FLinearColor& Color, const FMGCollisionDebugStyle& Style)
{
	// A small shaded bead at the impact, and a whisker along the struck surface's normal.
	Out.Solids.Add({ FCollisionShape::MakeSphere(2.5f), ImpactPoint, FQuat::Identity, WithIntensity(Color, 0.85f) });

	const FVector Normal = ImpactNormal.GetSafeNormal();
	if (!Normal.IsZero())
	{
		FVector Side, Up;
		Normal.FindBestAxisVectors(Side, Up);
		AddLine(Out, ImpactPoint, ImpactPoint + Normal * 18.f, Color, Style.OutlineThickness);
		AddArc(Out, ImpactPoint, Side, Up, 7.0, 0.0, UE_TWO_PI, 16, WithIntensity(Color, 0.8f), Style.GhostThickness);
	}
}

void MGCollisionDebug::AddLabel(FMGCollisionDebugFrame& Out, const FVector& Location, FString Text, const FLinearColor& Color)
{
	Out.Labels.Add({ Location, MoveTemp(Text), Color });
}

FString MGCollisionDebug::DescribeBody(const FGameplayTag& BodyTag, const bool bIsFallback)
{
	if (!BodyTag.IsValid())
	{
		return TEXT("own shape");
	}

	const FString Leaf = BodyTag.GetTagLeafName().ToString();
	return bIsFallback ? FString::Printf(TEXT("%s (own shape)"), *Leaf) : Leaf;
}

void MGCollisionDebug::AddStrikeContact(FMGCollisionDebugFrame& Out, const FMGStrikeContact& Contact,
                                        const FLinearColor& OursColor, const FLinearColor& TheirsColor,
                                        const FMGCollisionDebugStyle& Style)
{
	const auto AddSide = [&Out, &Style](const FMGStrikeVolume* Volume, const FLinearColor& Color)
	{
		if (!Volume)
		{
			return;
		}

		AddVolume(Out, Volume->Shape, Volume->EndLocation, Volume->EndRotation, Color, Style);

		// What the contact test actually compared: the sphere enclosing the body, swept along its centre.
		AddSweptSphere(Out, Volume->StartLocation, Volume->EndLocation, Volume->BoundingRadius,
			Tone(EMGCollisionTone::Probe, 0.35f), 0.f);
		AddLine(Out, Volume->StartLocation, Volume->EndLocation, Tone(EMGCollisionTone::Probe, 0.8f), Style.GhostThickness);
	};

	AddSide(Contact.Ours,   OursColor);
	AddSide(Contact.Theirs, TheirsColor);

	AddHit(Out, Contact.ImpactPoint, FVector::ZeroVector, Tone(EMGCollisionTone::Neutral), Style);
	if (Contact.Ours && Contact.Theirs)
	{
		AddLine(Out, Contact.Ours->EndLocation,   Contact.ImpactPoint, Tone(EMGCollisionTone::Neutral, 0.6f), Style.GhostThickness);
		AddLine(Out, Contact.Theirs->EndLocation, Contact.ImpactPoint, Tone(EMGCollisionTone::Neutral, 0.6f), Style.GhostThickness);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Game switches
// ─────────────────────────────────────────────────────────────────────────────

int32 MGCollisionDebug::GetLevel()
{
	return MGCollisionDebugCVars::Level;
}

float MGCollisionDebug::GetTrailSeconds()
{
	return FMath::Max(MGCollisionDebugCVars::TrailSeconds, 0.f);
}

float MGCollisionDebug::GetHitSeconds()
{
	return FMath::Max(MGCollisionDebugCVars::HitSeconds, 0.f);
}

FMGCollisionDebugStyle MGCollisionDebug::GetGameStyle()
{
	FMGCollisionDebugStyle Style;
	Style.bLabels = GetLevel() >= 2;
	return Style;
}
