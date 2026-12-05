// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Engine/StreamableManager.h"
#include "GameplayTagContainer.h"
#include "MontageGraphModule.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"
#include "MontageGraphGlobals.generated.h"

class UMontageGraph;

/**
 * A claim on one branch's payloads.
 *
 * Opaque and move-only-ish by convention: hold it for as long as you need the branch resident and
 * hand it back to ReleaseBranch.  Losing one leaks a ref-count, which is why UMontageGraphComponent
 * releases every claim it holds in EndPlay rather than relying on any single teardown path.
 */
USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FMGBranchHandle
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<UMontageGraph> Graph;

	UPROPERTY()
	FGameplayTag EntryTag;

	bool IsValid() const { return !Graph.IsNull() && EntryTag.IsValid(); }
	void Reset() { Graph.Reset(); EntryTag = FGameplayTag(); }

	bool operator==(const FMGBranchHandle& Other) const
	{
		return Graph == Other.Graph && EntryTag == Other.EntryTag;
	}
};

/**
 * The one place a montage graph is loaded, and the one place its branches are kept resident.
 *
 * Graphs are read-only at runtime. Consumers share the graph instance while requesting only
 * the payload branches they need. Each entry tag identifies the reachable per-node packages.
 *
 * Topology remains resident so every consumer can resolve the same node regardless of streaming
 * state. Only montage and extension payloads are conditional; a walk never consults a payload.
 *
 * Module-owned and rooted (see FMontageGraphModule::GetMontageGraphGlobals), so it outlives world
 * travel — a ref-count reset by a level load would drop every branch a still-living actor is holding.
 */
UCLASS()
class MONTAGEGRAPH_API UMontageGraphGlobals : public UObject
{
	GENERATED_BODY()

public:
	/** Gets the single instance of the globals object, will create it as necessary */
	static UMontageGraphGlobals& Get()
	{
		return *IMontageGraphModule::Get().GetMontageGraphGlobals();
	}

	// ── Graphs ───────────────────────────────────────────────────────────────

	/**
	 * Load a graph if needed and call back when it is available.
	 *
	 * OnLoaded fires immediately and synchronously when the graph is already resident, which is the
	 * common case from the second consumer onwards.
	 */
	void RequestGraphAsync(const TSoftObjectPtr<UMontageGraph>& GraphPath, FSimpleDelegate OnLoaded);

	/** Already-loaded graph, or null. Never loads. */
	const UMontageGraph* FindLoadedGraph(const TSoftObjectPtr<UMontageGraph>& GraphPath) const;

	// ── Branches ─────────────────────────────────────────────────────────────

	/**
	 * Ref-count one branch's payloads up, starting the load if this is the first claim.
	 *
	 * Returns immediately with a handle that is valid even while the load is in flight.  OnLoaded
	 * fires when the branch is fully resident, or synchronously if it already was.
	 *
	 * A node reachable from two entry tags belongs to both branches; the ref-count is per BRANCH, and
	 * the streamable handles overlap harmlessly because the underlying packages are ref-counted by
	 * the streamable manager itself.
	 */
	FMGBranchHandle RequestBranch(const UMontageGraph* Graph, const FGameplayTag& EntryTag,
	                              FSimpleDelegate OnLoaded = FSimpleDelegate());

	/** Ref-count down. The payloads are released when the last holder lets go. Clears the handle. */
	void ReleaseBranch(FMGBranchHandle& Handle);

	/** True when every payload of this branch is loaded. False while a request is still in flight. */
	bool IsBranchResident(const UMontageGraph* Graph, const FGameplayTag& EntryTag) const;

	/** Console-facing dump of every loaded graph and the residency of its branches. */
	FString DescribeState() const;

private:
	/** One branch's streaming state. Heap-allocated so a rehash cannot move it under a caller. */
	struct FBranchState
	{
		TSharedPtr<FStreamableHandle> Handle;
		int32 RefCount = 0;

		/** Set once the request completes. A branch with no assets is resident immediately. */
		bool bResident = false;

		/** Callers waiting on the in-flight load. Fired and cleared on completion. */
		TArray<FSimpleDelegate> PendingCallbacks;
	};

	using FBranchKey = TTuple<FSoftObjectPath, FGameplayTag>;

	void OnBranchLoaded(FBranchKey Key);

	/** Strong: a graph stays resident for the session once anything has asked for it. */
	UPROPERTY(Transient)
	TMap<FSoftObjectPath, TObjectPtr<UMontageGraph>> LoadedGraphs;

	/** Kept alive while a graph's own package is in flight; dropped once it lands. */
	TMap<FSoftObjectPath, TSharedPtr<FStreamableHandle>> PendingGraphHandles;

	/** Callers waiting on an in-flight graph load. */
	TMap<FSoftObjectPath, TArray<FSimpleDelegate>> PendingGraphCallbacks;

	TMap<FBranchKey, TUniquePtr<FBranchState>> BranchStates;
};
