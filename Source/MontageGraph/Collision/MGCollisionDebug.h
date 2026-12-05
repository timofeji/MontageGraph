// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "CollisionShape.h"
#include "EngineDefines.h"
#include "GameplayTagContainer.h"

class UMGCollisionDebugComponent;
struct FMGStrikeContact;

/**
 * What a collision debug colour MEANS.  Colour is state, never identity: a window's index, a body's slot
 * or a fighter's name must never pick a hue, because then the same picture means different things on
 * different montages.  Identity goes in a label.  The legend lives in Plugins/MontageGraph/README.md
 * ("Seeing collision") and in the montage-graph viewport's collision settings menu.
 */
enum class EMGCollisionTone : uint8
{
	Live,      // an armed body, sweeping                                   amber
	Hit,       // its sweep reported a blocking hit                           crimson
	Pending,   // where the window goes next, not swept yet                   slate
	Selected,  // the window being edited (montage-graph viewport)            cyan
	Warning,   // the window names a body the weapon lacks: own shape swept   magenta
	Won,       // a strike contact, from each side's point of view            green
	Lost,      //                                                             crimson
	Mutual,    //                                                             violet
	Probe,     // what the solver tested rather than swept: prefilter, reach   teal
	Neutral,   // impact points, labels with no state of their own            white
};

/** How loud the debug is.  Shared shape for the game (cvars) and the montage-graph viewport (its menu). */
struct FMGCollisionDebugStyle
{
	/** Opacity of a current volume's shaded fill. */
	float FillOpacity = 0.32f;

	/** Opacity of the surface a body swept between two samples. */
	float SweepOpacity = 0.16f;

	/** Screen-space pixels.  Current volumes and contacts use OutlineThickness, trails GhostThickness. */
	float OutlineThickness = 2.f;
	float GhostThickness   = 1.f;

	/** Draw the not-yet-swept remainder of a live window. */
	bool bForecast = true;

	/** Name what is drawn (body, owner, hit actor).  Off by default in game: a melee is crowded. */
	bool bLabels = false;
};

/**
 * One frame of collision debug geometry, in world space.  Plain data: built on the game thread, copied to
 * the render thread whole (UMGCollisionDebugComponent::Submit).
 *
 * Every colour's alpha is an INTENSITY in [0,1], not a final opacity — the renderer turns it into
 * fill/line opacity, and fading a timed item scales it.
 */
struct MONTAGEGRAPH_API FMGCollisionDebugFrame
{
	/** A shaded volume: the body as it is right now. */
	struct FSolid
	{
		FCollisionShape Shape;
		FVector         Location = FVector::ZeroVector;
		FQuat           Rotation = FQuat::Identity;
		FLinearColor    Color;
	};

	/** Screen-space thickness in pixels; 0 is a hairline. */
	struct FLine
	{
		FVector      Start = FVector::ZeroVector;
		FVector      End   = FVector::ZeroVector;
		FLinearColor Color;
		float        Thickness = 0.f;
	};

	/** A two-sided surface triangle (swept ribbons). */
	struct FTriangle
	{
		FVector      A = FVector::ZeroVector;
		FVector      B = FVector::ZeroVector;
		FVector      C = FVector::ZeroVector;
		FLinearColor Color;
	};

	struct FLabel
	{
		FVector      Location = FVector::ZeroVector;
		FString      Text;
		FLinearColor Color;
	};

	TArray<FSolid>    Solids;
	TArray<FLine>     Lines;
	TArray<FTriangle> Triangles;
	TArray<FLabel>    Labels;

	bool IsEmpty() const { return Solids.IsEmpty() && Lines.IsEmpty() && Triangles.IsEmpty() && Labels.IsEmpty(); }

	/** Empties the frame, keeping its allocations. */
	void Reset();

	/** Appends Other with every intensity scaled by Fade. */
	void Append(const FMGCollisionDebugFrame& Other, float Fade = 1.f);
};

/**
 * The collision debug of one world: what to draw this frame, and what to keep drawing for a while.
 *
 * Two kinds of item, on purpose:
 *  - THIS FRAME (Frame()): the live state, rebuilt every tick by whoever owns it — a strike's current
 *    volumes, the montage-graph viewport's ghosts.  Redrawn from state, so a frozen world (`Slomo 0`,
 *    `pause`) keeps showing it.
 *  - TIMED (Frame(Seconds)): what a sweep produced — the surface it covered, where it hit, a clash.  Born
 *    when the sweep ran, faded and retired by WORLD time, so slowing the world slows the fade and freezing
 *    it freezes the picture on the moment you stopped at.
 */
class MONTAGEGRAPH_API FMGCollisionDebugDraw
{
public:
	FMGCollisionDebugDraw() = default;
	FMGCollisionDebugDraw(const FMGCollisionDebugDraw&) = delete;
	FMGCollisionDebugDraw& operator=(const FMGCollisionDebugDraw&) = delete;

	/** Where to add items: this frame's (0), or a batch that lives Seconds of world time. */
	FMGCollisionDebugFrame& Frame(float LifetimeSeconds = 0.f);

	/**
	 * Composites this frame's items with every live timed batch, faded by age, hands the result to Target,
	 * and starts the next frame.  WorldTime stamps the batches added since the last flush.
	 */
	void Flush(UMGCollisionDebugComponent& Target, double WorldTime);

	/** True while a flush would still change what is on screen. */
	bool NeedsFlush() const { return !Timed.IsEmpty() || !Immediate.IsEmpty() || bSubmittedContent; }

	/** Drops everything, timed or not.  The next flush clears the screen. */
	void Clear()
	{
		Immediate.Reset();
		Timed.Reset();
	}

private:
	struct FTimedBatch
	{
		FMGCollisionDebugFrame Items;
		double BirthTime = -1.0;   // stamped by the first flush after it was filled
		float  Lifetime  = 0.f;
	};

	FMGCollisionDebugFrame             Immediate;
	TArray<TUniquePtr<FTimedBatch>>    Timed;   // heap: a Frame() reference must survive the next Frame()
	FMGCollisionDebugFrame Composite;
	bool                   bSubmittedContent = false;
};

/**
 * The painter: the one visual vocabulary for collision, used by the game's sweep, the strike-contact
 * pass, the combat module's clash debug and the montage-graph viewport.  Everything here only appends
 * plain data, so it is as cheap as the frame it writes into.
 */
namespace MGCollisionDebug
{
	MONTAGEGRAPH_API FLinearColor GetToneColor(EMGCollisionTone Tone);

	/** Tone colour with Intensity riding in alpha — the form every painter call takes. */
	inline FLinearColor Tone(EMGCollisionTone InTone, float Intensity = 1.f)
	{
		FLinearColor Color = GetToneColor(InTone);
		Color.A = FMath::Clamp(Intensity, 0.f, 1.f);
		return Color;
	}

	/** A body where it is now: a shaded volume under a crisp outline. */
	MONTAGEGRAPH_API void AddVolume(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape, const FVector& Location,
		const FQuat& Rotation, const FLinearColor& Color, const FMGCollisionDebugStyle& Style);

	/** A body's outline only — ghosts, and a shape that is selected but not live. */
	MONTAGEGRAPH_API void AddOutline(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape, const FVector& Location,
		const FQuat& Rotation, const FLinearColor& Color, float Thickness);

	/**
	 * The surface a body swept between two consecutive samples: a ribbon along the body's long axis, edged
	 * by the paths its two ends took.  A sphere has no long axis and gets its centre's path instead.
	 */
	MONTAGEGRAPH_API void AddSweep(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape,
		const FVector& LocationA, const FQuat& RotationA, const FVector& LocationB, const FQuat& RotationB,
		const FLinearColor& Color, const FMGCollisionDebugStyle& Style);

	/** Where the rest of a window goes: a dotted path for each end of the body. */
	MONTAGEGRAPH_API void AddForecast(FMGCollisionDebugFrame& Out, const FCollisionShape& Shape,
		TConstArrayView<FVector> Locations, TConstArrayView<FQuat> Rotations, const FLinearColor& Color,
		const FMGCollisionDebugStyle& Style);

	/** Where a sweep struck and which way the struck surface faced. */
	MONTAGEGRAPH_API void AddHit(FMGCollisionDebugFrame& Out, const FVector& ImpactPoint, const FVector& ImpactNormal,
		const FLinearColor& Color, const FMGCollisionDebugStyle& Style);

	MONTAGEGRAPH_API void AddLabel(FMGCollisionDebugFrame& Out, const FVector& Location, FString Text, const FLinearColor& Color);

	/**
	 * A body's name for a label: its tag's leaf ("Head"), or "own shape" for a window that sweeps the shape
	 * it authored itself.  A tagged window that fell back says both, because that is the case to notice.
	 */
	MONTAGEGRAPH_API FString DescribeBody(const FGameplayTag& BodyTag, bool bIsFallback);

	/**
	 * Two strikes that met: both bodies at the moment they met, the swept spheres the contact test used,
	 * and the impact point.  The consumer picks the colours — what a contact MEANS is its business.
	 */
	MONTAGEGRAPH_API void AddStrikeContact(FMGCollisionDebugFrame& Out, const FMGStrikeContact& Contact,
		const FLinearColor& OursColor, const FLinearColor& TheirsColor, const FMGCollisionDebugStyle& Style);

	/**
	 * The end points of a shape's long axis in its own frame.  False for a sphere (and anything with no
	 * dominant axis worth a ribbon).
	 */
	MONTAGEGRAPH_API bool GetSpine(const FCollisionShape& Shape, FVector& OutLocalA, FVector& OutLocalB);

	// ── Game switches (cvars) ─────────────────────────────────────────────────

	/**
	 * MontageGraph.ShowCollisionTracers: 0 off; 1 live volumes, swept trails, hits and contacts; 2 also
	 * labels and what the solver tested without sweeping (prefilter regions).
	 */
	MONTAGEGRAPH_API int32 GetLevel();

	/** World seconds a swept step stays on screen (MontageGraph.Debug.TrailSeconds). */
	MONTAGEGRAPH_API float GetTrailSeconds();

	/** World seconds a hit stays on screen (MontageGraph.IntersectionDebugHitTime). */
	MONTAGEGRAPH_API float GetHitSeconds();

	/** The style the cvars describe. */
	MONTAGEGRAPH_API FMGCollisionDebugStyle GetGameStyle();
}
