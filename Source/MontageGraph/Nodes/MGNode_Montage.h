// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimMontage.h"
#include "GameplayTagContainer.h"
#include "MGNode.h"
#include "MontageGraph/MontageGraphNodeConfig.h"
#include "StructUtils/InstancedStruct.h"
#include "MGNode_Montage.generated.h"


class UGameplayEffect;
class UCollisionTracerBank;
class UAnimMontage;


/**
 * Per-node container for all data baked from editor tracks at compile time.
 *
 * Core gameplay assets (Montage, CollisionTracer) live as direct typed fields for zero-overhead
 * access on the hot path.  Future track types write into ExtendedPayloads keyed by FName so new
 * data can be added without touching this struct or RegenerateMontage.
 */
USTRUCT(Blueprintable)
struct MONTAGEGRAPH_API FMGBakedNodeData
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Baked")
	TObjectPtr<UAnimMontage> Montage;

	UPROPERTY(VisibleAnywhere, Category = "Baked")
	TObjectPtr<UCollisionTracerBank> CollisionTracer;

	/** Extension slot: future track types write named payloads here without modifying this struct. */
	UPROPERTY(VisibleAnywhere, Category = "Baked")
	TMap<FName, TObjectPtr<UObject>> ExtendedPayloads;

	/**
	 * Per-node designer tuning, copied verbatim from the ed-node's authored NodeConfigs.
	 *
	 * Unlike everything else here this is not produced by a track — it is authored directly on the
	 * node and passes through the bake so the compile pass has one place to read a node's data from.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Baked")
	TArray<TInstancedStruct<FMGNodeConfig>> NodeConfigs;

#if WITH_EDITORONLY_DATA
	/**
	 * Package this node's payloads are baked into, resolved once per bake by UMGEdNode_Montage.
	 *
	 * Only the montage reads it — every other payload is outered to the montage and follows it. It
	 * is here rather than a BakeToNode parameter so that adding a track type that needs its own
	 * top-level asset does not change a signature every track implements.
	 *
	 * Transient and not a UPROPERTY: it is scaffolding for the duration of one bake, and serializing
	 * it would put a hard reference to the payload package back on the graph — which is the exact
	 * thing splitting the packages was meant to remove.
	 */
	UObject* PayloadOuter = nullptr;
#endif

	template <typename T>
	T* GetExtended(FName Key) const
	{
		if (const TObjectPtr<UObject>* Found = ExtendedPayloads.Find(Key))
		{
			return Cast<T>(Found->Get());
		}
		return nullptr;
	}
};

/**
 *  Base Class for MG Animation nodes acting based on an Anim Montage or Sequence asset.
 *
 *  Holds runtime properties for animation and effects / cues containers.
 */
UCLASS(Blueprintable)
class MONTAGEGRAPH_API UMGNode_Montage : public UMGNode
{
	GENERATED_BODY()

public:
	/** All data baked from editor tracks. Authoritative source; graph arrays are derived caches. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Baked")
	FMGBakedNodeData BakedData;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay")
	FGameplayTagContainer AggregatedTags;
	

#if WITH_EDITOR
	virtual FText GetNodeTitle() const override;
	virtual FLinearColor GetBackgroundColor() const override;
#endif
};
