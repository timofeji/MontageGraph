// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EdGraph/EdGraph.h"
#include "Logging/TokenizedMessage.h"
#include "MontageGraph/Collision/MotionCollisionBank.h"
#include "MontageEdGraph.generated.h"

struct FGameplayTagContainer;
struct FGameplayTag;

class UMGNode_Montage;
class UMGEdNode_Montage;
class UMontageGraph;
class FMontageGraphDebugger;
class UMGEdNode;
class UMGEdNode_Selector;
class UMGNode;
class UMontageGraphNodeAnim;
class UMGEdge;
class UMGEdNode_Edge;
class UMGEdNode;
class UMGEdNode_Entry;
class UDopeSheetTrackBase;

/**
 * How much of the bake an edit invalidated.
 *
 * Ordered by cost, and a larger scope subsumes a smaller one: queueing Topology after a
 * TrackPayload on the same node still re-bakes that node's tracks, it just also recompiles the
 * table.  This is the whole point of having a scope at all — a collision window drag must not cost
 * what a link change costs, and a link change must not cost 27 montage re-bakes.
 */
UENUM()
enum class EMGRebuildScope : uint8
{
	/** One or more tracks on one node. Unbake + re-bake just those, then patch the compiled record. */
	TrackPayload,
	/** Every track on one node. */
	Node,
	/** The graph's shape changed: re-derive the object graph and re-emit the compiled table. */
	Topology,
};

/** One node's queued work between two drains. */
struct FMGPendingRebuild
{
	/** Tracks explicitly asked for. Ignored when bWholeNode is set. */
	TSet<TWeakObjectPtr<UDopeSheetTrackBase>> Tracks;

	/** Something asked for the whole node — a structural track, or an edit that is not track-scoped. */
	bool bWholeNode = false;
};

UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageEdGraph : public UEdGraph
{
	GENERATED_BODY()

public:
	/** Entry node within the state machine */
	UPROPERTY()
	TArray<UMGEdNode*> EntryNodes;

	UPROPERTY(Transient)
	TMap<UMGNode*, UMGEdNode*> NodeMap;


	/** The open editor's debugger, if any.  Owned by FMontageGraphEditor; empty with no editor open. */
	TWeakPtr<FMontageGraphDebugger> Debugger;

	void MapGraphAggregateTags(const TMap<FGameplayTag, UMGNode*>& EntryMap);
	void MapSubGraph(UMGNode* Root, FGameplayTagContainer TraversedTags, TSet<UMGNode*>& Visited);

	/**
	 * Flatten the authored UMGNode / UMGEdge object graph into UMontageGraph's compiled table.
	 *
	 * Runs after the object graph has been rebuilt and tags aggregated.  Every node reachable from
	 * an entry gets an index; every edge is reduced to a POD condition with its query payload moved
	 * into a side table.  This is the only writer of CompiledNodes/CompiledEdges/EntryNodes.
	 */
	void CompileRuntimeTable(UMontageGraph* OwningGraph, const TMap<FGameplayTag, UMGNode*>& EntryMap);

	/**
	 * Emit the streaming units — one FMGBranch per entry tag, plus its node and asset spans.
	 *
	 * Runs at the end of CompileRuntimeTable and walks the COMPILED spans rather than the authored
	 * object graph, so a branch can never claim to reach something the runtime walk cannot.
	 */
	static void CompileBranches(UMontageGraph* OwningGraph);

	/**
	 * Warn about node configs that can both answer the same GetNodeConfig<T> lookup — duplicates, or
	 * a base/derived pair.  Lookup takes the first match, so the winner would otherwise depend on the
	 * order a designer happened to add them in.
	 */
	static void ValidateNodeConfigs(const struct FMGCompiledNode& Compiled);

	/**
	 * Depth-first cycle search over the authored edges.  A cycle makes the runtime walk loop, so it
	 * is a compile error, not something to detect at play time.
	 *
	 * @return true if a cycle was found; OutDescription names the nodes on it.
	 */
	bool FindEdgeCycle(const TMap<FGameplayTag, UMGNode*>& EntryMap, FString& OutDescription) const;

	/**
	 * Re-derive the authored object graph from the ed-graph and re-bake the compiled table.
	 *
	 * Callable so that a script editing edges can commit its work: the runtime reads only the
	 * compiled table, so an edit that does not run this leaves the graph playing its previous
	 * compilation with no sign that anything is stale.
	 *
	 * Bakes every montage.  A topology-only change should go through ScheduleRebuild instead, which
	 * re-emits the table but re-bakes only the payloads that actually went stale.  Like the queue,
	 * it keeps what it derives out of the undo buffer (see FlushPendingRebuilds).  Unlike the queue,
	 * it also deletes generated payload packages no node claims any more.
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Montage Graph")
	virtual void RebuildRuntimeGraph();

	/**
	 * Queue work for the next drain.
	 *
	 * THE one entry point for "authored data changed".  Every edit source funnels through here — a
	 * track or segment edit (UDopeSheetTrackBase::NotifyTrackPropertiesChanged), a track added or
	 * removed (UMGEdNode_Montage::NotifyTracksChanged), a node config edit, a link or unlink, an undo,
	 * an AnimSequence reimport.  An edit that does not end up here is never baked: a save only drains
	 * what is already queued.
	 *
	 * Scopes accumulate rather than replace, so a burst of edits between two drains costs one
	 * rebuild sized to the largest of them.  The drain is throttled, not debounced -- see
	 * MGRebuildMinIntervalSeconds -- so a long drag reaches PIE while it is still going.
	 *
	 * @param Scope What went stale.  Topology ignores Node/Track.
	 * @param Node  The node the edit landed on; required for Node and TrackPayload.
	 * @param Track The track the edit landed on; TrackPayload with no track is treated as Node.
	 */
	void ScheduleRebuild(EMGRebuildScope Scope, UMGEdNode_Montage* Node = nullptr,
	                     UDopeSheetTrackBase* Track = nullptr);

	/**
	 * Run everything queued right now, cancelling the pending drain.
	 *
	 * Called before a save so the asset never goes to disk holding a bake that a pending tick was
	 * about to replace, and by the reimport watcher so a closed graph is brought up to date in one
	 * pass rather than left waiting on a ticker.
	 *
	 * Runs with the undo buffer suspended.  A bake writes DERIVED data -- montages, banks, the
	 * compiled table -- and it can land while an interactive edit still holds its transaction open (a
	 * marquee drag, a gizmo drag).  Recording that into the user's transaction would make Ctrl+Z
	 * restore a stale bake over the one the undo itself queues.  Only authored data is transacted;
	 * derived data is always re-derived through this queue, after an undo as after any other edit.
	 */
	void FlushPendingRebuilds();

	/**
	 * Re-bake every connected montage node whole, node by node (EMGRebuildScope::Node), and drain at once.  Every
	 * node's payloads and compiled record come out fresh, extension payloads included; the topology, and the payload
	 * packages of nodes no longer in the graph, are left as they are (RebuildRuntimeGraph re-derives and sweeps
	 * those).  Returns how many nodes were re-baked.
	 */
	int32 RebakeAllNodes();

	UMontageGraph* GetMontageGraphModel() const;
	void            RebuildGraphForEdge(UMontageGraph* OwningGraph, UMGEdNode_Edge* EdGraphEdge);

	/**
	 * Maps nodes for a specific root node.
	 *
	 * @param Visited Graph-wide, shared across entries: a node reachable from two entries is expanded
	 *                once, and a loop through a conduit or selector terminates.
	 */
	void RebuildMontageTreeForEntryBind(UMGEdNode* RootNode, UMontageGraph* OwningGraph,
	                                    bool bBakeAllNodes,
	                                    const TSet<UMGEdNode_Montage*>& NodesToBake,
	                                    TSet<UMGEdNode*>& Visited);

	void RebuildNodeTree(UMGEdNode* RootNode, UMontageGraph* OwningGraph, TArray<UMGEdNode_Montage*>& MontageEdNodes,
	                     TSet<UMGEdNode*>& Visited);


	/** Goes through each nodes and run a validation pass */
	void ValidateNodes(FCompilerResultsLog* LogResults);

	/**
	 * Add a problem to the current compile's report, published to the "Montage Graph" Message Log when
	 * the rebuild ends (see ReportCompileResults).  Callers still UE_LOG it themselves.
	 */
	void AddCompileMessage(EMessageSeverity::Type Severity, const FString& Message);

	//~ UObject interface
	virtual bool Modify(bool bAlwaysMarkDirty) override;
	virtual void PostEditUndo() override;
	//~ End UObject interface

	//~ UEdGraph interface
	/**
	 * Every structural edit the graph editor makes — link, unlink, node add, node delete, paste,
	 * undo — lands here, which is why it is the single place topology invalidation is hooked rather
	 * than each schema call site.  Guarded against the edits a rebuild makes itself.
	 */
	virtual void NotifyGraphChanged() override;
	virtual void NotifyGraphChanged(const FEdGraphEditAction& Action) override;
	//~ End UEdGraph interface

protected:
	void Clear();

	/**
	 * Re-derive the object graph and re-emit the compiled table.
	 *
	 * @param bBakeAllNodes  Bake every montage node, ignoring NodesToBake.
	 * @param NodesToBake    When not baking all: the only nodes whose payloads are re-baked.  A node
	 *                       that has never baked (no montage yet) is always included regardless, or
	 *                       a freshly added node would compile to an empty record.
	 */
	void RebuildRuntimeGraphInternal(bool bBakeAllNodes, const TSet<UMGEdNode_Montage*>& NodesToBake);

	/**
	 * End of a topology rebuild: run ValidateNodes, badge the nodes it names, and publish this compile's
	 * messages to the "Montage Graph" Message Log.  A new page and a toast only when the set of
	 * problems differs from the last report, so a graph that stays broken across edits does not
	 * flood the log.
	 */
	void ReportCompileResults();

	/** Problems AddCompileMessage collected during the rebuild in progress. */
	TArray<TSharedRef<FTokenizedMessage>> CompileMessages;

	/** Hash of the messages last published; 0 while the graph compiled clean. */
	uint32 LastReportedMessagesHash = 0;

	/** Rebuild a single montage node in-place (replaces its BakedData and patches its compiled record). */
	void RebuildSingleNode(UMGEdNode_Montage* EdNode);

	/**
	 * Re-bake only the named tracks of one node, then patch its compiled record.
	 *
	 * Falls back to a whole-node re-bake when any of them is structural — a change to the sequence
	 * chain replaces the montage, so every other track's contribution has to be re-applied to the
	 * new one anyway.
	 */
	void RebuildNodeTracks(UMGEdNode_Montage* EdNode, const TSet<TWeakObjectPtr<UDopeSheetTrackBase>>& Tracks);

	/** Copy a freshly baked node's payloads into its compiled record. */
	void PatchCompiledRecord(UMGEdNode_Montage* EdNode, UMGNode_Montage* MontageNode, UMontageGraph* OwningGraph);

	/** FTSTicker callback: drains the queue. */
	bool ProcessPendingStaleRebuild(float DeltaTime);

	/**
	 * Arm the drain ticker if it is not armed already.
	 *
	 * Idle, it fires on the next tick.  Within MGRebuildMinIntervalSeconds of the previous drain it
	 * waits out the remainder instead, so a continuous edit stream bakes at a bounded rate rather
	 * than once per mouse move.  An armed ticker is never pushed back -- that is the difference from
	 * the old debounce, which restarted on every edit and so baked nothing until a drag was released.
	 */
	void RequestDrain();

	/** Handle for the pending drain ticker. */
	FTSTicker::FDelegateHandle StaleNodeTicket;

	/** FPlatformTime::Seconds() at the last drain; the throttle measures from it. */
	double LastDrainTime = 0.0;

	/** Work queued since the last drain, one entry per affected node. */
	TMap<TWeakObjectPtr<UMGEdNode_Montage>, FMGPendingRebuild> PendingRebuilds;

	/** Set when the graph's shape changed and the compiled table has to be re-emitted. */
	bool bTopologyDirty = false;

	/**
	 * Re-entrancy guard.  A rebuild renames runtime nodes and rewires edges, which makes the graph
	 * editor call NotifyGraphChanged — without this, every rebuild would queue the next one.
	 */
	bool bRebuildInProgress = false;
};
