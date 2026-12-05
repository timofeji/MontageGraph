// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "AnimationModifier.h"
#include "MontageGraphTestModifier.generated.h"

UENUM()
enum class EMontageGraphTestModifierMode : uint8
{
	World,
	Local,
};

/**
 * Stand-in for a project's animation modifier in the MontageGraph.AnimationModifiers automation tests: an
 * enum and an array to multi-edit, and a record of what it was applied to.  Hidden from the modifier
 * pickers; it exists so the tests need no project content.
 */
UCLASS(Hidden, Transient)
class UMontageGraphTestModifier : public UAnimationModifier
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	EMontageGraphTestModifierMode Mode = EMontageGraphTestModifierMode::World;

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<FName> Names;

	/**
	 * The sequence of every OnApply, one entry per run.  The engine applies a duplicate of the instance, so a
	 * counter on the instance would never move.
	 */
	inline static TArray<TWeakObjectPtr<const UAnimSequence>> Applied;

	virtual void OnApply_Implementation(UAnimSequence* AnimationSequence) override { Applied.Add(AnimationSequence); }
};
