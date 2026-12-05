// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "MontageGraphGlobals.h"

#include "Engine/AssetManager.h"
#include "MontageGraph.h"
#include "MontageGraphTypes.h"


/**
 * The streamable manager everything here goes through.
 *
 * The asset manager's own, not a local FStreamableManager: a local one would ref-count packages
 * independently of the rest of the game, so a branch and a consumer asset asking for the same montage
 * would hold two unrelated claims and the package would only actually be freed when both happened to
 * let go.
 */
static FStreamableManager& GetStreamable()
{
	return UAssetManager::Get().GetStreamableManager();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Graphs
// ─────────────────────────────────────────────────────────────────────────────

const UMontageGraph* UMontageGraphGlobals::FindLoadedGraph(const TSoftObjectPtr<UMontageGraph>& GraphPath) const
{
	const TObjectPtr<UMontageGraph>* Found = LoadedGraphs.Find(GraphPath.ToSoftObjectPath());
	return Found ? Found->Get() : nullptr;
}

void UMontageGraphGlobals::RequestGraphAsync(const TSoftObjectPtr<UMontageGraph>& GraphPath,
                                             FSimpleDelegate OnLoaded)
{
	if (GraphPath.IsNull())
	{
		OnLoaded.ExecuteIfBound();
		return;
	}

	const FSoftObjectPath Path = GraphPath.ToSoftObjectPath();

	// Already here.  Fires synchronously on purpose: every consumer after the first takes this path, and
	// deferring them a frame would mean an actor could exist for a frame with no graph for no reason.
	if (const TObjectPtr<UMontageGraph>* Found = LoadedGraphs.Find(Path); Found && *Found)
	{
		OnLoaded.ExecuteIfBound();
		return;
	}

	PendingGraphCallbacks.FindOrAdd(Path).Add(OnLoaded);

	// A load is already in flight for this graph -- join it rather than starting a second.
	if (PendingGraphHandles.Contains(Path))
	{
		return;
	}

	TSharedPtr<FStreamableHandle> Handle = GetStreamable().RequestAsyncLoad(
		Path,
		FStreamableDelegate::CreateWeakLambda(this, [this, Path]()
		{
			if (UMontageGraph* Loaded = Cast<UMontageGraph>(Path.ResolveObject()))
			{
				LoadedGraphs.Add(Path, Loaded);
			}
			else
			{
				UE_LOG(LogMontageGraph, Error,
					TEXT("RequestGraphAsync: '%s' finished loading but is not a UMontageGraph."),
					*Path.ToString());
			}

			PendingGraphHandles.Remove(Path);

			// Moved out before firing: a callback is free to request another graph, and draining a
			// map a callee may be adding to is how a queue loses entries.
			TArray<FSimpleDelegate> Callbacks;
			PendingGraphCallbacks.RemoveAndCopyValue(Path, Callbacks);
			for (const FSimpleDelegate& Callback : Callbacks)
			{
				Callback.ExecuteIfBound();
			}
		}));

	if (Handle.IsValid())
	{
		PendingGraphHandles.Add(Path, Handle);
	}
	else
	{
		// RequestAsyncLoad returns null when everything asked for is already resident, in which case
		// the delegate never fires and the callers would wait forever.
		if (UMontageGraph* Resident = Cast<UMontageGraph>(Path.ResolveObject()))
		{
			LoadedGraphs.Add(Path, Resident);
		}

		TArray<FSimpleDelegate> Callbacks;
		PendingGraphCallbacks.RemoveAndCopyValue(Path, Callbacks);
		for (const FSimpleDelegate& Callback : Callbacks)
		{
			Callback.ExecuteIfBound();
		}
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  Branches
// ─────────────────────────────────────────────────────────────────────────────

FMGBranchHandle UMontageGraphGlobals::RequestBranch(const UMontageGraph* Graph, const FGameplayTag& EntryTag,
                                                    FSimpleDelegate OnLoaded)
{
	FMGBranchHandle Result;

	if (!Graph || !EntryTag.IsValid())
	{
		OnLoaded.ExecuteIfBound();
		return Result;
	}

	const FSoftObjectPath GraphPath(Graph);
	const FBranchKey      Key(GraphPath, EntryTag);

	Result.Graph    = TSoftObjectPtr<UMontageGraph>(GraphPath);
	Result.EntryTag = EntryTag;

	// Registering the graph here as well as in the load paths, because a graph can arrive by routes
	// this class never saw -- a hard reference from a consumer asset, or the editor simply having it open.
	LoadedGraphs.FindOrAdd(GraphPath, const_cast<UMontageGraph*>(Graph));

	if (TUniquePtr<FBranchState>* Existing = BranchStates.Find(Key))
	{
		FBranchState& State = **Existing;
		++State.RefCount;

		if (State.bResident)
		{
			OnLoaded.ExecuteIfBound();
		}
		else
		{
			State.PendingCallbacks.Add(OnLoaded);
		}

		return Result;
	}

	TUniquePtr<FBranchState> State = MakeUnique<FBranchState>();
	State->RefCount = 1;

	// Every payload, not just the montages.  The streamable handle holds exactly what it was asked for,
	// and nothing else keeps a tracer bank or an arc alive once the montage package has loaded.
	TArray<FSoftObjectPath> ToLoad;
	Graph->GetBranchPayloadPaths(EntryTag, ToLoad);

	if (ToLoad.IsEmpty())
	{
		// Either an unknown tag or a branch of nodes that bake no payload (a pure selector chain).
		// Both are legitimately resident with nothing to load.
		State->bResident = true;
		BranchStates.Add(Key, MoveTemp(State));
		OnLoaded.ExecuteIfBound();
		return Result;
	}

	State->PendingCallbacks.Add(OnLoaded);

	TSharedPtr<FStreamableHandle> Handle = GetStreamable().RequestAsyncLoad(
		ToLoad,
		FStreamableDelegate::CreateWeakLambda(this, [this, Key]() { OnBranchLoaded(Key); }));

	State->Handle = Handle;
	BranchStates.Add(Key, MoveTemp(State));

	UE_LOG(LogMontageGraph, Verbose,
		TEXT("RequestBranch: '%s' %s -- %d asset(s)%s."),
		*Graph->GetName(), *EntryTag.ToString(), ToLoad.Num(),
		Handle.IsValid() ? TEXT("") : TEXT(" (already resident)"));

	if (!Handle.IsValid())
	{
		// Everything was already loaded, so the delegate will never fire.
		OnBranchLoaded(Key);
	}

	return Result;
}

void UMontageGraphGlobals::OnBranchLoaded(FBranchKey Key)
{
	TUniquePtr<FBranchState>* Found = BranchStates.Find(Key);
	if (!Found || !Found->IsValid())
	{
		// Released while the load was in flight. The handle went with it; nothing to announce.
		return;
	}

	FBranchState& State = **Found;
	State.bResident = true;

	TArray<FSimpleDelegate> Callbacks = MoveTemp(State.PendingCallbacks);
	State.PendingCallbacks.Reset();

	for (const FSimpleDelegate& Callback : Callbacks)
	{
		Callback.ExecuteIfBound();
	}
}

void UMontageGraphGlobals::ReleaseBranch(FMGBranchHandle& Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}

	const FBranchKey Key(Handle.Graph.ToSoftObjectPath(), Handle.EntryTag);

	// Cleared before the early returns below, so a caller that releases twice cannot decrement a
	// ref-count it no longer owns.
	Handle.Reset();

	TUniquePtr<FBranchState>* Found = BranchStates.Find(Key);
	if (!Found || !Found->IsValid())
	{
		return;
	}

	if (--(*Found)->RefCount > 0)
	{
		return;
	}

	if ((*Found)->Handle.IsValid())
	{
		(*Found)->Handle->ReleaseHandle();
	}

	BranchStates.Remove(Key);

	UE_LOG(LogMontageGraph, Verbose, TEXT("ReleaseBranch: freed %s of '%s'."),
		*Key.Get<1>().ToString(), *Key.Get<0>().ToString());
}

bool UMontageGraphGlobals::IsBranchResident(const UMontageGraph* Graph, const FGameplayTag& EntryTag) const
{
	if (!Graph || !EntryTag.IsValid())
	{
		return false;
	}

	const FBranchKey Key(FSoftObjectPath(Graph), EntryTag);
	const TUniquePtr<FBranchState>* Found = BranchStates.Find(Key);
	return Found && Found->IsValid() && (*Found)->bResident;
}

FString UMontageGraphGlobals::DescribeState() const
{
	TStringBuilder<2048> Out;
	Out.Appendf(TEXT("MontageGraphGlobals: %d graph(s) loaded, %d branch claim(s)\n"),
		LoadedGraphs.Num(), BranchStates.Num());

	for (const TPair<FSoftObjectPath, TObjectPtr<UMontageGraph>>& Pair : LoadedGraphs)
	{
		const UMontageGraph* Graph = Pair.Value.Get();
		Out.Appendf(TEXT("  %s%s\n"), *Pair.Key.ToString(), Graph ? TEXT("") : TEXT("  <GONE>"));

		if (!Graph)
		{
			continue;
		}

		TArray<FGameplayTag> SortedTags;
		Graph->Branches.GetKeys(SortedTags);
		SortedTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

		for (const FGameplayTag& Tag : SortedTags)
		{
			const FBranchKey Key(Pair.Key, Tag);
			const TUniquePtr<FBranchState>* State = BranchStates.Find(Key);

			Out.Appendf(TEXT("      %-48s assets=%-3d refs=%-2d %s\n"),
				*Tag.ToString(),
				Graph->GetBranchAssets(Tag).Num(),
				(State && State->IsValid()) ? (*State)->RefCount : 0,
				(State && State->IsValid() && (*State)->bResident) ? TEXT("RESIDENT")
					: (State && State->IsValid() ? TEXT("loading") : TEXT("-")));
		}
	}

	return Out.ToString();
}
