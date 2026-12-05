// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageTrack_GameplayEffect.h"

#include "MontageGraphEditorStyle.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MontageGameplayEffectBank.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"

UMontageTrack_GameplayEffect::UMontageTrack_GameplayEffect(const FObjectInitializer& ObjectInitializer)
{
}

UObject* UMontageTrack_GameplayEffect::GenerateNewDataAsset(UObject* Outer, FName Name)
{
	return nullptr;
}

UDopeSheetTrackSegment* UMontageTrack_GameplayEffect::MakeSegment()
{
	return NewObject<UMontageTrackSection_GameplayEffect>(this, NAME_None, RF_Transactional);
}

void UMontageTrack_GameplayEffect::UnbakeFromNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData)
{
	if (UGameplayEffectBank* Bank = BakedData.GetExtended<UGameplayEffectBank>(TEXT("GameplayEffectBank")))
	{
		Bank->Segments.Reset();
		Bank->InvalidateResolvedClasses();
	}
	BakedData.ExtendedPayloads.Remove(TEXT("GameplayEffectBank"));
}

void UMontageTrack_GameplayEffect::BakeToNode(UMGNode_Montage* RuntimeNode, FMGBakedNodeData& BakedData,
                                               UMontageGraph* OwnerGraph, const FString& DisplayName)
{
	if (Segments.IsEmpty())
	{
		return;
	}

	// Outered to the montage, matching the collision bank and the tracer arc.  It used to hang off
	// the runtime node instead, which meant a node's four payloads lived under three different
	// outers and none of the sweeps that tidy up after a rename understood all of them.
	UObject* PayloadOuter = BakedData.Montage ? static_cast<UObject*>(BakedData.Montage) : RuntimeNode;

	// Every effect track of a node accumulates into one bank: the first track to bake claims (and
	// clears) it, the rest append.
	UGameplayEffectBank* Bank = BakedData.GetExtended<UGameplayEffectBank>(TEXT("GameplayEffectBank"));
	if (!Bank)
	{
		Bank = FindObject<UGameplayEffectBank>(PayloadOuter, TEXT("GameplayEffectBank"));
		if (!Bank)
		{
			Bank = NewObject<UGameplayEffectBank>(PayloadOuter, TEXT("GameplayEffectBank"), RF_Public | RF_Standalone);
		}

		Bank->Segments.Reset();
		Bank->InvalidateResolvedClasses();
		BakedData.ExtendedPayloads.Add(TEXT("GameplayEffectBank"), Bank);
	}

	const float MontageLength = BakedData.Montage ? BakedData.Montage->GetPlayLength() : 1.f;
	if (MontageLength <= SMALL_NUMBER)
	{
		return;
	}

	for (UDopeSheetTrackSegment* Raw : Segments)
	{
		UMontageTrackSection_GameplayEffect* Section = Cast<UMontageTrackSection_GameplayEffect>(Raw);
		if (!Section)
		{
			continue;
		}

		FGameplayEffectSegment Seg;
		Seg.StartAlpha = static_cast<float>(Section->StartTime / MontageLength);
		Seg.EndAlpha   = static_cast<float>(Section->EndTime   / MontageLength);
		Seg.bDynamicDuration = Section->bDynamicDuration;

		for (const TSoftClassPtr<UGameplayEffect>& EffectPtr : Section->AppliedEffects)
		{
			if (!EffectPtr.IsNull())
			{
				Seg.EffectClass = EffectPtr;
				Bank->Segments.Add(Seg);
			}
		}
	}
}

const FText UMontageTrack_GameplayEffect::GetTrackName() const
{
	return FText::FromString("GameplayEffect");
}

const FLinearColor UMontageTrack_GameplayEffect::GetTrackColor() const
{
	return FColor(190, 82, 0, 255);
}

FSlateIcon UMontageTrack_GameplayEffect::GetTrackIcon() const
{
	return FSlateIcon(FMontageGraphEditorStyle::Get().GetStyleSetName(), "MontageGraph.Icon.Tracers");
}