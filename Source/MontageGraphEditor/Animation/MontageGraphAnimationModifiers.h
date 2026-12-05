// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MontageGraphAnimationModifiers.generated.h"

class UAnimSequence;
class UAnimationModifier;

/** Sequence-level modifier operations shared by the graph editor and editor scripts. */
UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageGraphAnimationModifiers : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Collect authored sequence segments recursively, without using potentially stale baked montages. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Animation Modifiers")
	static TArray<UAnimSequence*> CollectSequences(const TArray<UObject*>& Nodes);

	/** All sequence-owned instances of this exact class. Skeleton modifiers are intentionally excluded. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Animation Modifiers")
	static TArray<UAnimationModifier*> GetModifiers(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass);

	/** Add only where missing; retain existing instances and their settings. Does not apply animation changes. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Animation Modifiers")
	static TArray<UAnimationModifier*> AddModifier(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass);

	/** Apply matching sequence-owned instances once each. Report errors without opening modal dialogs. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Animation Modifiers")
	static int32 ApplyModifiers(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass, FString& Report);

	/** A concrete, current subclass of UAnimationModifier. The base class itself is never offered. */
	static bool IsUsableModifierClass(const UClass* Class);
};
