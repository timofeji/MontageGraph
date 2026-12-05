// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "CoreMinimal.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "MontageTrack_GameplayEffect.generated.h"

class UMontageGraph;
class UGameplayEffect;

#if WITH_EDITOR
UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrackSection_GameplayEffect : public UDopeSheetTrackSegment
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameplay")
	TArray<TSoftClassPtr<UGameplayEffect>> AppliedEffects;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameplay")
	bool bDynamicDuration = false;

};


UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageTrack_GameplayEffect : public UDopeSheetTrackBase
{
public:
	GENERATED_BODY()
	UMontageTrack_GameplayEffect(const FObjectInitializer& ObjectInitializer);

	virtual UObject* GenerateNewDataAsset(UObject* Outer, FName Name) override;
	virtual UDopeSheetTrackSegment* MakeSegment() override;

	virtual void BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
	                        UMontageGraph* OwnerGraph, const FString& DisplayName) override;
	virtual void UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData) override;

	virtual const FText        GetTrackName() const override;
	virtual const FLinearColor GetTrackColor() const override;
	virtual FSlateIcon         GetTrackIcon() const override;
};
#endif
