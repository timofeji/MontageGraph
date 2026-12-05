// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/WeakObjectPtr.h"

class UAnimSequence;
class UMGEdNode_Montage;
class UMontageEdGraph;
class UMontageGraph;

/**
 * Keeps baked montages in step with the AnimSequences they were baked from.
 *
 * A montage graph bakes its montages out of AnimSequence assets, so re-importing a sequence leaves
 * every montage built on it stale — a changed length, changed root motion, changed curves, none of
 * it reflected until someone opened the graph and pressed save.  That was the whole reported
 * workflow, and nothing in the project listened for a reimport at all.
 *
 * This closes the loop: on a reimport it finds every graph that references the sequence, works out
 * which of their nodes actually use it, and schedules a node-scoped re-bake on each.
 *
 * **It never saves.**  A watcher that wrote .uasset files would turn an art import into an
 * unreviewable content diff, and would fight source control on a read-only checkout.  Affected
 * graphs are marked dirty and appear in File > Save All, which is the editor's own convention for
 * "a derived asset changed under you".
 *
 * Owned by FMontageGraphEditorModule; one instance for the process.
 */
class FMontageGraphAssetWatcher
{
public:
	void Register();
	void Unregister();

	/**
	 * Re-bake every graph node built on this sequence, in memory.
	 *
	 * The entry point for the commandlet as well as for the reimport hooks, so CI runs exactly the
	 * pass the editor runs.
	 *
	 * @param bLoadClosedGraphs  Load graphs that are not currently in memory.  On by default; the
	 *                           interactive path wants it, a narrow tool may not.
	 * @return the number of nodes scheduled.
	 */
	static int32 InvalidateGraphsReferencing(const UAnimSequence* Sequence, bool bLoadClosedGraphs = true);

private:
	void OnAssetPostImport(class UFactory* Factory, UObject* CreatedObject);
	void OnAssetReimport(UObject* ReimportedObject);
	void OnObjectPropertyChanged(UObject* Object, struct FPropertyChangedEvent& Event);
	void OnAssetRenamed(const struct FAssetData& AssetData, const FString& OldObjectPath);
	void OnInMemoryAssetCreated(UObject* Object);

	/**
	 * A graph that was renamed, moved or duplicated still points at payloads in the generated folder it
	 * had before (FMontageGraphPayloadPackages::GetGeneratedFolder follows the graph's package).  Re-bake
	 * every node into the graph's own folder and say what is left behind.  Never deletes anything: the old
	 * folder may still be the original's, and the saved graph package names it until the graph is saved.
	 *
	 * @param OldPackageName  The graph's package before a rename; empty for a duplicate.
	 */
	static void RelocatePayloads(UMontageGraph* Graph, const FString& OldPackageName);

	/**
	 * Common tail for all three hooks.  A reimport fires more than one of them for the same sequence,
	 * so changes are collected and drained once on the next core tick.  A commandlet never ticks it
	 * and so handles each change at once.
	 */
	void QueueSequenceChange(UObject* ChangedObject);

	/** FTSTicker callback: re-bake for every sequence queued since the last drain. One shot. */
	bool FlushQueuedSequences(float DeltaTime);

	/** Re-bake for one changed sequence and tell the user. */
	static void HandleSequenceChanged(UObject* ChangedObject);

	/**
	 * Every graph whose package references the sequence's package.
	 *
	 * Resolved through the asset registry rather than a index this had to maintain: the registry
	 * already knows, is correct for graphs that have never been loaded this session, and cannot go
	 * stale behind a rename.
	 */
	static void FindReferencingGraphs(const UAnimSequence* Sequence, bool bLoadClosedGraphs,
	                                  TArray<UMontageGraph*>& OutGraphs);

	/** The montage nodes of one graph whose sequence chain contains this sequence. */
	static void FindNodesUsingSequence(UMontageEdGraph* EdGraph, const UAnimSequence* Sequence,
	                                   TArray<UMGEdNode_Montage*>& OutNodes);

	FDelegateHandle PostImportHandle;
	FDelegateHandle ReimportHandle;
	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle AssetRenamedHandle;
	FDelegateHandle InMemoryAssetCreatedHandle;

	TSet<TWeakObjectPtr<UAnimSequence>> QueuedSequences;
	FTSTicker::FDelegateHandle FlushTickerHandle;
};
