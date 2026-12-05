// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGameplayEffectBank.h"
#include "GameplayEffect.h"
#include "UObject/Package.h"

void UGameplayEffectBank::ResolveEffectClasses()
{
	if (IsResolved())
	{
		return;
	}

	ResolvedClasses.Reset(Segments.Num());
	for (const FGameplayEffectSegment& Seg : Segments)
	{
		// Null entries are kept so the array stays index-parallel with Segments.
		ResolvedClasses.Add(Seg.EffectClass.LoadSynchronous());
	}
}

bool UGameplayEffectBank::ResolveLoadedEffectClasses()
{
	if (IsResolved())
	{
		return true;
	}

	for (const FGameplayEffectSegment& Seg : Segments)
	{
		if (!Seg.EffectClass.IsNull() && !Seg.EffectClass.Get())
		{
			return false;
		}
	}

	ResolvedClasses.Reset(Segments.Num());
	for (const FGameplayEffectSegment& Seg : Segments)
	{
		ResolvedClasses.Add(Seg.EffectClass.Get());
	}
	return true;
}

void UGameplayEffectBank::PostLoad()
{
	Super::PostLoad();

	// No synchronous load here: PostLoad runs inside the loader, and a blocking load from it recurses
	// into the loader.  Classes already in memory resolve now; the rest are requested asynchronously and
	// resolve when they land.  Arming resolves whatever is still missing.
	if (ResolveLoadedEffectClasses())
	{
		return;
	}

	TSet<FName> Requested;
	for (const FGameplayEffectSegment& Seg : Segments)
	{
		if (Seg.EffectClass.IsNull() || Seg.EffectClass.Get())
		{
			continue;
		}

		const FName PackageName = Seg.EffectClass.ToSoftObjectPath().GetLongPackageFName();
		bool bAlreadyRequested = false;
		Requested.Add(PackageName, &bAlreadyRequested);
		if (bAlreadyRequested)
		{
			continue;
		}

		LoadPackageAsync(PackageName.ToString(), FLoadPackageAsyncDelegate::CreateWeakLambda(this,
			[this](const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				ResolveLoadedEffectClasses();
			}));
	}
}
