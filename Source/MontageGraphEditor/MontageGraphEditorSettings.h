// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "MontageGraphEditorSettings.generated.h"

/**
 * Editor defaults, shown under Project Settings > Plugins > Montage Graph and saved to DefaultGame.ini under
 * [/Script/MontageGraphEditor.MontageGraphEditorSettings].  Projects define their own skeleton and collision
 * conventions here.
 */
UCLASS(Config = Game,
	defaultconfig,
	meta = (DisplayName = "Montage Graph"))
class MONTAGEGRAPHEDITOR_API UMontageGraphEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UMontageGraphEditorSettings();

	//~ UDeveloperSettings
	virtual FName GetContainerName() const override { return TEXT("Project"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	virtual FName GetSectionName() const override { return TEXT("MontageGraph"); }
#if WITH_EDITOR
	virtual FText GetSectionText() const override { return NSLOCTEXT("MontageGraphEditorSettings", "SectionText", "Montage Graph"); }
	virtual FText GetSectionDescription() const override
	{
		return NSLOCTEXT("MontageGraphEditorSettings", "SectionDescription",
			"Skeleton, collision and bake conventions for MontageGraph authoring.");
	}
#endif

	/** Initial authoring values for new collision windows. */
	UPROPERTY(config, EditAnywhere, Category = "Collision", meta = (DisplayName = "Default Collision Mount"))
	FName DefaultCollisionSocket = NAME_None;

	/**
	 * Trace channel new collision windows sweep on.  It must be a channel the things you want to hit BLOCK:
	 * the engine's Pawn and CharacterMesh profiles ignore Visibility, so with the default a stock character
	 * is never hit.  Pick (or add) a channel your hit targets block.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Collision")
	TEnumAsByte<ECollisionChannel> DefaultCollisionTraceChannel = ECC_Visibility;

	// ── Bake ─────────────────────────────────────────────────────────────────
	// What a collision window records besides its mount.  The runtime applies a character's aim turn about the
	// recorded pivot and its crouch as a shift of the recorded chain root (see MGStrikeKinematics.h), so both
	// must name bones on the skeleton the montages play on.

	/** The bone an aim turn rotates the upper body about.  The default matches the UE Mannequin skeleton. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake")
	FName StrikePivotBone = TEXT("pelvis");

	/** The first bone of the upper body: a crouch shifts everything from here up.  The default matches the UE
	 *  Mannequin skeleton. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake")
	FName StrikeChainRootBone = TEXT("spine_01");

	/**
	 * The top of the aim chain: the bake records each joint from StrikePivotBone up to the last one something
	 * else hangs off (the arms), which the runtime bends the way an aim solver ending here bends the spine
	 * (MGStrike::AimChainMotion).  The default matches the UE Mannequin skeleton.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake")
	FName StrikeAimEndBone = TEXT("head");

	/** Seed spacing of the adaptive sampler.  Bisection only ever adds samples. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake", meta = (ClampMin = "0.001", ForceUnits = "s"))
	float StrikeBaseStep = 1.f / 60.f;

	/** The adaptive sampler never bisects below this. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake", meta = (ClampMin = "0.0001", ForceUnits = "s"))
	float StrikeMinStep = 1.f / 960.f;

	/** Largest distance a straight step may stray from the animation, measured StrikeProbeReach out. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake", meta = (ClampMin = "0.05", ForceUnits = "cm"))
	float StrikeMaxChordError = 1.f;

	/** Largest turn of the mount between two samples.  Bounds what a non-rotating scene sweep misses. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake", meta = (ClampMin = "0.5", ClampMax = "45", ForceUnits = "deg"))
	float StrikeMaxStepAngle = 4.f;

	/** How far out from the mount the chord error is measured: the longest reach any weapon in the project has. */
	UPROPERTY(config, EditAnywhere, Category = "Collision|Bake", meta = (ClampMin = "1", ForceUnits = "cm"))
	float StrikeProbeReach = 150.f;

	/** Background color of the node the debugged instance is on, and of the wires leading to it. */
	UPROPERTY(config, EditAnywhere, Category = "Colors")
	FLinearColor DebugSelectedColor;

	/** The padding around the main node box. */
	UPROPERTY(config,
		EditAnywhere,
		Category = "Size & Paddings")
	FMargin ContentMargin;

	/** The padding within the main node box. */
	UPROPERTY(config,
		EditAnywhere,
		Category = "Size & Paddings")
	FMargin ContentInternalPadding;

	/** The minimum desired sizes for pin connections. */
	UPROPERTY(config,
		EditAnywhere,
		Category = "Size & Paddings",
		meta = (ClampMin = "20.0"))
	float PinSize = 20.f;

	/** The minimum amount of padding to draw around pin connections. */
	UPROPERTY(config,
		EditAnywhere,
		Category = "Size & Paddings",
		meta = (ClampMin = "0.0"))
	float PinPadding = 20.f;
};
