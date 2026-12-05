// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "Animation/MontageGraphAnimationModifiers.h"

#include "Animation/AnimSequence.h"
#include "AnimationModifier.h"
#include "AnimationModifiersAssetUserData.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "MontageGraphEditorLog.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopedSlowTask.h"
#include "ScopedTransaction.h"
#include "Tracks/MontageTrack_Sequences.h"

#define LOCTEXT_NAMESPACE "MontageGraphAnimationModifiers"

namespace
{
	void CollectTrackSequences(UDopeSheetTrackBase* Track, TSet<UDopeSheetTrackBase*>& Visited, TArray<UAnimSequence*>& Sequences)
	{
		if (!Track || Visited.Contains(Track))
		{
			return;
		}
		Visited.Add(Track);
		for (UDopeSheetTrackSegment* Segment : Track->Segments)
		{
			if (const UMontageTrackAnimSegment* AnimSegment = Cast<UMontageTrackAnimSegment>(Segment))
			{
				if (AnimSegment->AnimSequence)
				{
					Sequences.AddUnique(AnimSegment->AnimSequence);
				}
			}
		}
		for (UDopeSheetTrackBase* Child : Track->SubTracks)
		{
			CollectTrackSequences(Child, Visited, Sequences);
		}
	}

	// The native apply API returns void. Capture its errors rather than claiming every invocation succeeded.
	class FModifierErrors : public FOutputDevice
	{
	public:
		FModifierErrors() { GLog->AddOutputDevice(this); }
		~FModifierErrors() { GLog->RemoveOutputDevice(this); }
		int32 Count = 0;
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Verbosity == ELogVerbosity::Error)
			{
				++Count;
			}
		}
	};
}

TArray<UAnimSequence*> UMontageGraphAnimationModifiers::CollectSequences(const TArray<UObject*>& Nodes)
{
	TArray<UAnimSequence*> Sequences;
	TSet<UDopeSheetTrackBase*> Visited;
	for (UObject* Object : Nodes)
	{
		if (const UMGEdNode_Montage* Node = Cast<UMGEdNode_Montage>(Object))
		{
			for (UDopeSheetTrackBase* Track : Node->MontageTracks)
			{
				CollectTrackSequences(Track, Visited, Sequences);
			}
		}
	}
	Sequences.Sort([](const UAnimSequence& A, const UAnimSequence& B) { return A.GetPathName() < B.GetPathName(); });
	return Sequences;
}

TArray<UAnimationModifier*> UMontageGraphAnimationModifiers::GetModifiers(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass)
{
	TArray<UAnimationModifier*> Modifiers;
	if (!ModifierClass)
	{
		return Modifiers;
	}
	for (UAnimSequence* Sequence : Sequences)
	{
		if (Sequence)
		{
			if (const UAnimationModifiersAssetUserData* Data = Sequence->GetAssetUserData<UAnimationModifiersAssetUserData>())
			{
				for (UAnimationModifier* Modifier : Data->GetAnimationModifierInstances())
				{
					if (Modifier && Modifier->GetClass() == ModifierClass)
					{
						Modifiers.AddUnique(Modifier);
					}
				}
			}
		}
	}
	return Modifiers;
}

bool UMontageGraphAnimationModifiers::IsUsableModifierClass(const UClass* Class)
{
	return Class && Class != UAnimationModifier::StaticClass()
		&& Class->IsChildOf(UAnimationModifier::StaticClass())
		&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists);
}

TArray<UAnimationModifier*> UMontageGraphAnimationModifiers::AddModifier(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass)
{
	if (!IsUsableModifierClass(ModifierClass.Get()))
	{
		return {};
	}
	const FScopedTransaction Transaction(LOCTEXT("AddModifiers", "Add Animation Modifiers to Graph Sequences"));
	TSet<UAnimSequence*> Visited;
	for (UAnimSequence* Sequence : Sequences)
	{
		if (!Sequence || Visited.Contains(Sequence))
		{
			continue;
		}
		Visited.Add(Sequence);
		if (!GetModifiers({Sequence}, ModifierClass).IsEmpty())
		{
			continue;
		}
		// Record the owner before native creation adds asset user data, and the array before it grows.
		Sequence->Modify();
		if (UAnimationModifiersAssetUserData* Data = Sequence->GetAssetUserData<UAnimationModifiersAssetUserData>())
		{
			Data->Modify();
		}
		if (UAnimationModifiersAssetUserData::AddAnimationModifierOfClass(Sequence, ModifierClass))
		{
			UE_LOG(LogMontageGraphEditor, Log, TEXT("Added %s modifier to %s"), *ModifierClass->GetName(), *Sequence->GetPathName());
		}
	}
	return GetModifiers(Sequences, ModifierClass);
}

int32 UMontageGraphAnimationModifiers::ApplyModifiers(const TArray<UAnimSequence*>& Sequences, TSubclassOf<UAnimationModifier> ModifierClass, FString& Report)
{
	const TArray<UAnimationModifier*> Modifiers = GetModifiers(Sequences, ModifierClass);
	if (Modifiers.IsEmpty())
	{
		Report = TEXT("No matching modifiers on the selected sequences.");
		return 0;
	}
	const FScopedTransaction Transaction(LOCTEXT("ApplyModifiers", "Apply Animation Modifiers to Graph Sequences"));
	UE::Anim::FApplyModifiersScope Scope(UE::Anim::FApplyModifiersScope::SuppressWarningAndError);
	FScopedSlowTask Progress(Modifiers.Num(), LOCTEXT("Applying", "Applying animation modifiers"));
	FModifierErrors Errors;
	int32 Applied = 0;
	for (UAnimationModifier* Modifier : Modifiers)
	{
		UAnimSequence* Sequence = Modifier->GetTypedOuter<UAnimSequence>();
		Progress.EnterProgressFrame(1);
		// Native ApplyToAnimationSequence asserts if a sequence has no skeleton.
		if (!Sequence || !Sequence->GetSkeleton())
		{
			continue;
		}
		Sequence->Modify();
		Modifier->GetOuter()->Modify();
		const int32 ErrorsBefore = Errors.Count;
		Modifier->ApplyToAnimationSequence(Sequence);
		if (Errors.Count == ErrorsBefore)
		{
			++Applied;
			UE_LOG(LogMontageGraphEditor, Log, TEXT("Applied %s to %s"), *Modifier->GetClass()->GetName(), *Sequence->GetPathName());
		}
	}
	Report = FString::Printf(TEXT("Applied %d of %d modifier instances.%s"), Applied, Modifiers.Num(),
		Applied == Modifiers.Num() ? TEXT("") : TEXT(" Check the Output Log for errors or sequences without a skeleton."));
	return Applied;
}

#undef LOCTEXT_NAMESPACE
