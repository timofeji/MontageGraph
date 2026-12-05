// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "GameplayEffectTypes.h"
#include "MontageGameplayEffectBank.generated.h"

class UGameplayEffect;

USTRUCT()
struct MONTAGEGRAPH_API FGameplayEffectSegment
{
	GENERATED_BODY()

	/** Normalised range [0,1] of this segment within the owning montage. */
	UPROPERTY()
	float StartAlpha = 0.f;

	UPROPERTY()
	float EndAlpha = 0.f;

	/** Gameplay effect class to apply while this segment is active. */
	UPROPERTY()
	TSoftClassPtr<UGameplayEffect> EffectClass;

	/**
	 * If > 0, the applied effect's duration is overwritten with the remaining
	 * segment time (computed from the montage position).  The effect is added
	 * with a SetByCaller magnitude so gameplay logic can read the dynamic duration.
	 * Zero = use the GE's own duration (if any).
	 */
	UPROPERTY()
	bool bDynamicDuration = false;
};

/**
 * Runtime data asset baked from the editor's gameplay effect track.
 * Each montage node gets one bank; the component queries active segments
 * during tick and applies/removes effects accordingly.
 */
UCLASS()
class MONTAGEGRAPH_API UGameplayEffectBank : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FGameplayEffectSegment> Segments;

	/**
	 * Segments[i].EffectClass, loaded.  Parallel to Segments; entries may be null if a soft
	 * reference failed to resolve.
	 *
	 * Transient — the soft pointers are the serialized truth.  Exists so the collision tick never
	 * calls LoadSynchronous: a synchronous package load in the middle of a swing is a frame hitch
	 * at exactly the worst moment.
	 */
	UPROPERTY(Transient)
	TArray<TSubclassOf<UGameplayEffect>> ResolvedClasses;

	/**
	 * Load every segment's effect class into ResolvedClasses.  Idempotent and cheap to re-call.
	 *
	 * Called when a link is armed — a bank freshly created by the editor bake never gets a PostLoad,
	 * so arming is the only point that covers both paths.  Loads synchronously whatever PostLoad's
	 * prefetch has not brought in yet.
	 */
	void ResolveEffectClasses();

	/** Forget the resolved classes so the next arm re-reads Segments.  For a re-bake that changed them. */
	void InvalidateResolvedClasses() { ResolvedClasses.Reset(); }

	FORCEINLINE TSubclassOf<UGameplayEffect> GetResolvedClass(int32 Index) const
	{
		return ResolvedClasses.IsValidIndex(Index) ? ResolvedClasses[Index] : nullptr;
	}

	FORCEINLINE bool IsResolved() const { return ResolvedClasses.Num() == Segments.Num(); }

	virtual void PostLoad() override;

private:
	/** Fill ResolvedClasses if every authored class is already in memory.  Never loads. */
	bool ResolveLoadedEffectClasses();
};