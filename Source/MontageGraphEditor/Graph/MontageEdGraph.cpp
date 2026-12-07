// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageEdGraph.h"
#include "MontageGraphPayloadPackages.h"
#include "MontageGraphCompiler.h"


#include "MontageGraphEditorLog.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MontageGameplayEffectBank.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "MontageGraph/Nodes/MontageGraphNode_Entry.h"
#include "MontageGraph/Nodes/MGNode_Selector.h"
#include "EdNodes/MGEdNode.h"

#include "EdNodes/MGEdNode_Selector.h"
#include "EdNodes/MGEdNode_Edge.h"
#include "EdNodes/MGEdNode_Entry.h"
#include "EdNodes/MGEdNode_Montage.h"
#include "Containers/Ticker.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "MontageGraph/MontageGraphDelegates.h"
#include "CoreGlobals.h"
#include "Animation/AnimMontage.h"
#include "HAL/PlatformTime.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Logging/MessageLog.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "Misc/UObjectToken.h"
#include "Misc/ScopedSlowTask.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "UMontageGraphEdGraph"

UMontageGraph* UMontageEdGraph::GetMontageGraphModel() const
{
	return CastChecked<UMontageGraph>(GetOuter());
}



/**
 * Warn about montage nodes that share a display name.
 *
 * Payload objects are named from the display name, in one shared outer, so two nodes with the same
 * one claim the same montage.  This is a latent hazard rather than a present bug: only nodes
 * reachable from an entry are baked, so an unconnected twin costs nothing until it is connected --
 * at which point the two silently share one montage and one of the attacks plays the other's
 * animation.  ReportSharedMontages catches the case where it has actually happened.
 */
static void WarnDuplicateMontageNames(UMontageEdGraph& EdGraph, const TArray<UEdGraphNode*>& Nodes,
                                      const UObject* OwningGraph)
{
	TMap<FString, int32> NameCounts;
	for (UEdGraphNode* Node : Nodes)
	{
		if (const UMGEdNode_Montage* MontageEdNode = Cast<UMGEdNode_Montage>(Node))
		{
			if (!MontageEdNode->MontageDisplayName.IsEmpty())
			{
				++NameCounts.FindOrAdd(MontageEdNode->MontageDisplayName);
			}
		}
	}

	for (const TPair<FString, int32>& Pair : NameCounts)
	{
		if (Pair.Value > 1)
		{
			const FString Message = FString::Printf(
				TEXT("%d montage nodes share the display name '%s'. Only the ones connected to an entry "
				     "bake, so this is harmless while at most one of them is connected — but connecting a "
				     "second makes them overwrite each other's montage. Rename them."),
				Pair.Value, *Pair.Key);
			UE_LOG(LogMontageGraphEditor, Warning, TEXT("[%s]: %s"), *GetNameSafe(OwningGraph), *Message);
			EdGraph.AddCompileMessage(EMessageSeverity::Warning, Message);
		}
	}
}


void UMontageEdGraph::RebuildRuntimeGraph()
{
	// Derived data only -- see FlushPendingRebuilds.
	TGuardValue<ITransaction*> SuspendUndo(GUndo, nullptr);
	RebuildRuntimeGraphInternal(/*bBakeAllNodes=*/true, {});

	UMontageGraph* OwningGraph = GetMontageGraphModel();

	// The full bake covered the topology and every reachable node, so their queued work is done.  A
	// queued unreachable node is kept: the full bake skips it, and its own re-bake is its preview.
	bTopologyDirty = false;
	for (auto It = PendingRebuilds.CreateIterator(); It; ++It)
	{
		const UMGEdNode_Montage* Node = It->Key.Get();
		const UMGNode* RuntimeNode = Node ? Node->RuntimeNode : nullptr;
		if (!RuntimeNode || OwningGraph->CompiledNodes.IsValidIndex(OwningGraph->FindNode(RuntimeNode->NodeId).Index))
		{
			It.RemoveCurrent();
		}
	}
	if (PendingRebuilds.IsEmpty() && StaleNodeTicket.IsValid())
	{
		FTSTicker::RemoveTicker(StaleNodeTicket);
		StaleNodeTicket.Reset();
	}

	// Explicit full rebuilds and saves sweep unclaimed payload packages; the edit-driven drain does not,
	// so an undo can still find the package a deleted or renamed node baked into.
	FMontageGraphPayloadPackages::DeleteOrphanedPayloadPackages(OwningGraph);
}

void UMontageEdGraph::RebuildRuntimeGraphInternal(const bool bBakeAllNodes,
                                                  const TSet<UMGEdNode_Montage*>& NodesToBake)
{
	// Renaming runtime nodes and rewiring edges below makes the graph editor call NotifyGraphChanged,
	// which schedules a topology rebuild.  Without this guard a rebuild would queue its own successor
	// and the graph would re-bake forever on a 0.25s cadence.
	if (bRebuildInProgress)
	{
		return;
	}
	TGuardValue<bool> RebuildGuard(bRebuildInProgress, true);

	MG_LOG("GraphRebuild has been called. Nodes Num: %d", Nodes.Num());

	UMontageGraph* OwningGraph = GetMontageGraphModel();
	check(OwningGraph)

	// Every exit, the cycle error's early return included, ends in the report.
	CompileMessages.Reset();
	ON_SCOPE_EXIT
	{
		ReportCompileResults();
	};

	WarnDuplicateMontageNames(*this, Nodes, OwningGraph);

	Clear();


	// Entries live in a local map for the duration of the rebuild.  They used to be stored on the
	// asset as RootNodes, but the compiled EntryNodes table is what the runtime reads, so keeping a
	// second copy of the same mapping on the asset only created something to fall out of sync.
	TMap<FGameplayTag, UMGNode*> EntryMap;

	// Shared across entries: each node is expanded once, so a subgraph two entries reach does not get
	// its edges added twice, and a loop through a conduit or selector cannot recurse forever.
	TSet<UMGEdNode*> Visited;

	for (UEdGraphNode* CurrentNode : Nodes)
	{
		if (UMGEdNode_Entry* EntryEdNode = Cast<UMGEdNode_Entry>(CurrentNode))
		{
			if (auto EntryNode{Cast<UMontageGraphNode_Entry>(EntryEdNode->RuntimeNode)})
			{
				RebuildMontageTreeForEntryBind(EntryEdNode, OwningGraph, bBakeAllNodes, NodesToBake, Visited);

				if (EntryMap.Contains(EntryNode->EntryTag))
				{
					const FString Message = FString::Printf(
						TEXT("More than one entry node uses tag '%s'; only the last one is compiled."),
						*EntryNode->EntryTag.ToString());
					UE_LOG(LogMontageGraphEditor, Warning, TEXT("[%s]: %s"), *GetNameSafe(OwningGraph), *Message);
					AddCompileMessage(EMessageSeverity::Warning, Message);
				}
				EntryMap.Add(EntryNode->EntryTag, EntryNode);
			}
		}
	}

	// Cycle check before anything walks the graph recursively — a cycle is a compile error, and
	// every pass below (and the runtime walk) assumes it is absent.
	FString CycleDescription;
	if (FindEdgeCycle(EntryMap, CycleDescription))
	{
		const FString Message = FString::Printf(
			TEXT("The graph contains an edge cycle and cannot be compiled: %s"), *CycleDescription);
		UE_LOG(LogMontageGraphEditor, Error, TEXT("[%s]: %s"), *GetNameSafe(OwningGraph), *Message);
		AddCompileMessage(EMessageSeverity::Error, Message);
		return;
	}

	MapGraphAggregateTags(EntryMap);

	// Flatten to the compiled table the runtime reads.  Must run after tag aggregation — it copies
	// UMGNode_Montage::AggregatedTags across.
	CompileRuntimeTable(OwningGraph, EntryMap);

	MontageGraphCompiler::ReportSharedMontages(OwningGraph, this);


	// Release montages still living INSIDE the graph package that no compiled node points at.
	//
	// Post-split this is the migration path as much as the rename path: once a node bakes into its
	// own generated package, the montage it used to have as an inner object of the graph is an
	// orphan, and RF_Standalone would otherwise keep it — and its whole AnimSequence chain — in the
	// graph package forever, which is precisely the ~31 MB the split exists to remove.
	//
	// Compared by resolved pointer: these are by definition resident (we are iterating them), and a
	// path comparison would need the soft pointer to have been built from the same object anyway.
	//
	// The explicit CollectGarbage() that used to follow is gone.  A full GC on every Ctrl+S is a
	// multi-second stall for no benefit: clearing the flags is what actually releases these, and the
	// next incremental collection reclaims them.
	TSet<const UObject*> ReferencedMontages;
	ReferencedMontages.Reserve(OwningGraph->CompiledNodes.Num());
	for (const FMGCompiledNode& N : OwningGraph->CompiledNodes)
	{
		if (const UAnimMontage* Montage = N.Montage.Get())
		{
			ReferencedMontages.Add(Montage);
		}
	}

	ForEachObjectWithOuter(OwningGraph, [&](UObject* Obj)
	{
		if (Obj->IsA(UAnimMontage::StaticClass()) && !ReferencedMontages.Contains(Obj))
		{
			Obj->ClearFlags(RF_Public | RF_Standalone);
			Obj->MarkAsGarbage();
		}
		return true; // continue iteration
	}, EGetObjectsFlags::IncludeNestedObjects);

	// Orphaned payload PACKAGES are swept by RebuildRuntimeGraph and on save, not here: this also runs
	// from the edit-driven drain, and deleting a file mid-edit is something no undo can bring back.

	// Announce the new table.  A full recompile is the one path that can RENUMBER nodes, so anything
	// holding an FMGNodeHandle has to re-resolve here or it silently starts pointing at a different
	// action -- see UMontageGraphComponent::OnGraphRecompiled.
	FMontageGraphDelegates::OnGraphRecompiled.Broadcast(OwningGraph);
}


// ─────────────────────────────────────────────────────────────────────────────
//  Dirty-scope queue
//
//  Every edit source — a dope-sheet track or segment, a track added or removed,
//  a node config, a link, an undo, an AnimSequence reimport — funnels into
//  ScheduleRebuild, and a throttled ticker drains it.  Scopes accumulate, so a
//  burst costs one rebuild sized to the largest scope in it rather than one
//  rebuild per edit, and only the nodes and tracks that were named are baked.
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Minimum spacing between two drains.
 *
 * This was a 0.25s trailing debounce that restarted on every edit, so a collision window being
 * dragged baked nothing until the mouse was released, plus a quarter second -- and a running PIE
 * session swept the old window for the whole drag.  A throttle drains on the next tick when idle and
 * at most this often under a continuous stream: PIE follows a drag at ~10 Hz and the final value
 * lands within one interval of the last edit.  A track-scoped collision bake is a few milliseconds,
 * so this keeps even a mid-drag bake to a small slice of a frame.
 */
static constexpr double MGRebuildMinIntervalSeconds = 0.1;

void UMontageEdGraph::ScheduleRebuild(const EMGRebuildScope Scope, UMGEdNode_Montage* Node,
                                      UDopeSheetTrackBase* Track)
{
	// Edits a rebuild makes itself are not edits.
	if (bRebuildInProgress)
	{
		return;
	}

	switch (Scope)
	{
	case EMGRebuildScope::Topology:
		bTopologyDirty = true;
		break;

	case EMGRebuildScope::Node:
		if (!Node)
		{
			return;
		}
		PendingRebuilds.FindOrAdd(Node).bWholeNode = true;
		break;

	case EMGRebuildScope::TrackPayload:
		if (!Node)
		{
			return;
		}
		if (!Track)
		{
			// No track named, so nothing narrower than the node can be claimed to be safe.
			PendingRebuilds.FindOrAdd(Node).bWholeNode = true;
		}
		else
		{
			FMGPendingRebuild& Pending = PendingRebuilds.FindOrAdd(Node);
			Pending.Tracks.Add(Track);
		}
		break;
	}

	RequestDrain();
}

void UMontageEdGraph::RequestDrain()
{
	// Already armed: this edit rides on the drain that is coming.  Pushing it back instead -- the old
	// debounce -- starved it for as long as edits kept arriving, which during a drag is the whole drag.
	if (StaleNodeTicket.IsValid())
	{
		return;
	}

	const double SinceLastDrain = FPlatformTime::Seconds() - LastDrainTime;
	const float  Delay          = static_cast<float>(FMath::Max(0.0, MGRebuildMinIntervalSeconds - SinceLastDrain));

	StaleNodeTicket = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UMontageEdGraph::ProcessPendingStaleRebuild), Delay);
}

int32 UMontageEdGraph::RebakeAllNodes()
{
	int32 Count = 0;
	for (UEdGraphNode* Node : Nodes)
	{
		UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Node);
		if (MontageNode && MontageNode->RuntimeNode)
		{
			ScheduleRebuild(EMGRebuildScope::Node, MontageNode);
			++Count;
		}
	}
	FlushPendingRebuilds();
	return Count;
}

void UMontageEdGraph::FlushPendingRebuilds()
{
	if (StaleNodeTicket.IsValid())
	{
		FTSTicker::RemoveTicker(StaleNodeTicket);
		StaleNodeTicket.Reset();
	}

	if (!bTopologyDirty && PendingRebuilds.IsEmpty())
	{
		return;
	}

	LastDrainTime = FPlatformTime::Seconds();

	// Derived data only -- see the header.  Covers both the topology path and the per-node one.
	TGuardValue<ITransaction*> SuspendUndo(GUndo, nullptr);

	// Taken by value: a rebuild can re-enter this through a delegate, and draining from a member the
	// callee may also be writing to is how a queue loses entries.
	const TMap<TWeakObjectPtr<UMGEdNode_Montage>, FMGPendingRebuild> Pending = MoveTemp(PendingRebuilds);
	const bool bTopology = bTopologyDirty;

	PendingRebuilds.Reset();
	bTopologyDirty = false;

	if (bTopology)
	{
		// The table has to be re-emitted, which means the object graph has to be re-derived first.
		// Payloads are baked only for the nodes that asked — a link change does not make 27 montages
		// stale, and pretending it does is what made a save cost several seconds.
		TSet<UMGEdNode_Montage*> NodesToBake;
		NodesToBake.Reserve(Pending.Num());
		for (const TPair<TWeakObjectPtr<UMGEdNode_Montage>, FMGPendingRebuild>& Pair : Pending)
		{
			if (UMGEdNode_Montage* Node = Pair.Key.Get())
			{
				NodesToBake.Add(Node);
			}
		}

		MG_LOG("Rebuild scope=Topology, %d node payload(s) re-baked", NodesToBake.Num());
		RebuildRuntimeGraphInternal(/*bBakeAllNodes=*/false, NodesToBake);
		return;
	}

	for (const TPair<TWeakObjectPtr<UMGEdNode_Montage>, FMGPendingRebuild>& Pair : Pending)
	{
		UMGEdNode_Montage* Node = Pair.Key.Get();
		if (!Node)
		{
			continue;
		}

		if (Pair.Value.bWholeNode || Pair.Value.Tracks.IsEmpty())
		{
			MG_LOG("Rebuild scope=Node '%s'", *Node->MontageDisplayName);
			RebuildSingleNode(Node);
		}
		else
		{
			MG_LOG("Rebuild scope=TrackPayload '%s' (%d track(s))",
				*Node->MontageDisplayName, Pair.Value.Tracks.Num());
			RebuildNodeTracks(Node, Pair.Value.Tracks);
		}
	}
}

bool UMontageEdGraph::ProcessPendingStaleRebuild(float DeltaTime)
{
	StaleNodeTicket.Reset();
	FlushPendingRebuilds();
	return false; // one-shot ticker
}

void UMontageEdGraph::NotifyGraphChanged()
{
	Super::NotifyGraphChanged();
	ScheduleRebuild(EMGRebuildScope::Topology);
}

void UMontageEdGraph::NotifyGraphChanged(const FEdGraphEditAction& Action)
{
	Super::NotifyGraphChanged(Action);
	ScheduleRebuild(EMGRebuildScope::Topology);
}

/**
 * Would an incremental re-bake of this node write over a payload that belongs to another node?
 *
 * The full rebuild walks out from the entry tags, so it only ever bakes nodes the runtime can
 * actually reach.  An incremental re-bake is handed a node directly and has no such filter -- and a
 * node that is NOT in the compiled table but shares its display name with one that is will bake
 * straight into the live node's montage and collision bank, because payload objects are named from
 * the display name in a shared outer.  The result is a live attack silently sweeping an unconnected
 * node's windows, with the graph never having been rebuilt.
 *
 * Narrow on purpose.  An unreachable node with a UNIQUE name is still baked: it owns its own
 * payloads, nothing else can be harmed, and baking it is what lets a designer preview a node they
 * are still building before they connect it.
 */
static bool WouldClobberSharedPayload(const UMGEdNode_Montage* EdNode, const UMGNode_Montage* MontageNode,
                                      const UMontageGraph* OwningGraph, const UEdGraph* EdGraph)
{
	// In the compiled table: this node is reachable and owns whatever it names.  (Two REACHABLE
	// nodes sharing a name is a different problem, and ReportSharedMontages already errors on it.)
	if (OwningGraph->CompiledNodes.IsValidIndex(OwningGraph->FindNode(MontageNode->NodeId).Index))
	{
		return false;
	}

	if (EdNode->MontageDisplayName.IsEmpty())
	{
		return false;
	}

	for (const UEdGraphNode* Other : EdGraph->Nodes)
	{
		const UMGEdNode_Montage* OtherMontage = Cast<UMGEdNode_Montage>(Other);
		if (OtherMontage && OtherMontage != EdNode &&
			OtherMontage->MontageDisplayName == EdNode->MontageDisplayName)
		{
			return true;
		}
	}

	return false;
}

void UMontageEdGraph::PatchCompiledRecord(UMGEdNode_Montage* EdNode, UMGNode_Montage* MontageNode,
                                          UMontageGraph* OwningGraph)
{
	// A rename re-bakes the node through here with no topology pass behind it, and the title is what
	// the compiled record, the dump and every log line name the node by.
	MontageNode->SetNodeTitle(FText::FromString(EdNode->MontageDisplayName));

	// Patch the compiled record in place.  A re-bake that did not move any node changes only this
	// node's payloads — the graph topology is untouched, so a full CompileRuntimeTable would be
	// wasted work and would renumber nothing.
	//
	// Located by NodeId rather than by scanning for the authoring pointer: the scan was linear, and
	// it read AuthoringNode, which is WITH_EDITORONLY_DATA and so cannot be the lookup any
	// non-editor caller uses.
	const FMGNodeHandle Handle = OwningGraph->FindNode(MontageNode->NodeId);
	if (!OwningGraph->CompiledNodes.IsValidIndex(Handle.Index))
	{
		// No compiled record: this node has never been through a full compile (it was just added),
		// so there is nothing to patch and the next full bake will pick it up.
		UE_LOG(LogMontageGraphEditor, Verbose,
			TEXT("[%s]: single-node rebake found no compiled record for '%s'; it will be picked up by "
			     "the next full compile."),
			*GetNameSafe(OwningGraph), *GetNameSafe(MontageNode));
		return;
	}

	FMGCompiledNode& Compiled = OwningGraph->CompiledNodes[Handle.Index];
	const FSoftObjectPath OldMontagePath = Compiled.Montage.ToSoftObjectPath();

	Compiled.DebugName      = FName(*MontageNode->GetNodeTitle().ToString());
	Compiled.Montage        = MontageNode->BakedData.Montage;
	Compiled.TracerBank     = MontageNode->BakedData.CollisionTracer;
	Compiled.EffectBank     = MontageNode->BakedData.GetExtended<UGameplayEffectBank>(TEXT("GameplayEffectBank"));
	Compiled.AggregatedTags = MontageNode->AggregatedTags;
	Compiled.Configs        = MontageNode->BakedData.NodeConfigs;

	// Must be refreshed here too, or a single-node rebake leaves the compiled record holding
	// payloads baked against the PREVIOUS version of this node — which is exactly the kind of
	// silent staleness the compiled table exists to rule out.
	MontageGraphCompiler::CopyExtendedPayloads(MontageNode->BakedData.ExtendedPayloads, Compiled.ExtendedPayloads);

	ValidateNodeConfigs(Compiled);

	// A rename bakes into a new package, and the branch asset lists name the montage paths.
	if (Compiled.Montage.ToSoftObjectPath() != OldMontagePath)
	{
		CompileBranches(OwningGraph);
	}
}

void UMontageEdGraph::RebuildNodeTracks(UMGEdNode_Montage* EdNode,
                                        const TSet<TWeakObjectPtr<UDopeSheetTrackBase>>& Tracks)
{
	if (!EdNode || Tracks.IsEmpty())
	{
		return;
	}

	UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(EdNode->RuntimeNode);
	UMontageGraph*   OwningGraph = GetMontageGraphModel();
	if (!MontageNode || !OwningGraph)
	{
		return;
	}

	if (WouldClobberSharedPayload(EdNode, MontageNode, OwningGraph, this))
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("[%s]: skipping re-bake of unconnected node '%s' -- another node shares that display "
			     "name and owns the payload it would write to. Rename one of them."),
			*GetNameSafe(OwningGraph), *EdNode->MontageDisplayName);
		return;
	}

	// Nothing baked yet, so there is no montage for a decorator track to decorate.
	if (!MontageNode->BakedData.Montage)
	{
		RebuildSingleNode(EdNode);
		return;
	}

	TArray<UDopeSheetTrackBase*> Resolved;
	Resolved.Reserve(Tracks.Num());
	for (const TWeakObjectPtr<UDopeSheetTrackBase>& Weak : Tracks)
	{
		if (UDopeSheetTrackBase* Track = Weak.Get())
		{
			Resolved.Add(Track);
		}
	}

	if (Resolved.IsEmpty())
	{
		return;
	}

	TGuardValue<bool> RebuildGuard(bRebuildInProgress, true);

	// Returns false when it had to widen to the whole node — a structural track was in the set, so
	// the montage itself was replaced and every other track's contribution had to be re-applied.
	EdNode->BakeTracks(OwningGraph, MontageNode, Resolved);

	PatchCompiledRecord(EdNode, MontageNode, OwningGraph);

	// Handles are still valid (nothing moved), but the payloads they resolve to are new objects'
	// contents -- a live component holding this node's tracer bank has to pick up the new sweeps.
	FMontageGraphDelegates::OnGraphRecompiled.Broadcast(OwningGraph);
}

void UMontageEdGraph::RebuildSingleNode(UMGEdNode_Montage* EdNode)
{
	if (!EdNode || !EdNode->RuntimeNode)
	{
		return;
	}

	UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(EdNode->RuntimeNode);
	if (!MontageNode)
	{
		return;
	}

	UMontageGraph* OwningGraph = GetMontageGraphModel();
	if (!OwningGraph)
	{
		return;
	}

	if (WouldClobberSharedPayload(EdNode, MontageNode, OwningGraph, this))
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("[%s]: skipping re-bake of unconnected node '%s' -- another node shares that display "
			     "name and owns the payload it would write to. Rename one of them."),
			*GetNameSafe(OwningGraph), *EdNode->MontageDisplayName);
		return;
	}

	TGuardValue<bool> RebuildGuard(bRebuildInProgress, true);

	// Preserve old assets for deferred GC
	TObjectPtr<UAnimMontage>        OldMontage = MontageNode->BakedData.Montage;
	TObjectPtr<UCollisionTracerBank> OldTracer = MontageNode->BakedData.CollisionTracer;

	EdNode->BakeMontageToNode(OwningGraph, MontageNode);

	PatchCompiledRecord(EdNode, MontageNode, OwningGraph);

	// GC old assets that were replaced
	if (OldMontage && OldMontage != MontageNode->BakedData.Montage)
	{
		OldMontage->ClearFlags(RF_Public | RF_Standalone);
		OldMontage->MarkAsGarbage();
	}
	if (OldTracer && OldTracer != MontageNode->BakedData.CollisionTracer)
	{
		OldTracer->ClearFlags(RF_Public | RF_Standalone);
		OldTracer->MarkAsGarbage();
	}

	// Indices did not move, but this node's montage, tracer bank and effect bank are all new
	// contents -- a live component holding them has to re-resolve or it keeps sweeping the old
	// windows for the rest of the session.
	FMontageGraphDelegates::OnGraphRecompiled.Broadcast(OwningGraph);
}

void UMontageEdGraph::RebuildGraphForEdge(UMontageGraph* OwningGraph, UMGEdNode_Edge* EdGraphEdge)
{
	if (!EdGraphEdge)
	{
		return;
	}

	UMGEdNode* StartEdNode = EdGraphEdge->GetStartNode();
	UMGEdNode* EndEdNode   = EdGraphEdge->GetEndNode();
	UMGEdge*   Edge        = EdGraphEdge->RuntimeEdge;
	if (!StartEdNode || !EndEdNode || !Edge)
	{
		return;
	}

	UMGNode* StartNode = StartEdNode->GetRuntimeNode();
	UMGNode* EndNode   = EndEdNode->GetRuntimeNode();
	if (!StartNode || !EndNode)
	{
		return;
	}

	Edge->Rename(nullptr, OwningGraph, REN_DontCreateRedirectors | REN_DoNotDirty);

	Edge->StartNode = StartNode;
	StartNode->Rename(nullptr, OwningGraph, REN_DontCreateRedirectors | REN_DoNotDirty);
	
	Edge->EndNode = EndNode;
	EndNode->Rename(nullptr, OwningGraph, REN_DontCreateRedirectors | REN_DoNotDirty);
	
	StartNode->Edges.Add(Edge);
	StartNode->ChildrenNodes.Add(EndNode);
	EndNode->ParentNodes.Add(StartNode);
	

	
	EdGraphEdge->UpdateCachedIcon();
}

void UMontageEdGraph::RebuildMontageTreeForEntryBind(UMGEdNode* RootNode, UMontageGraph* OwningGraph,
                                                     const bool bBakeAllNodes,
                                                     const TSet<UMGEdNode_Montage*>& NodesToBake,
                                                     TSet<UMGEdNode*>& Visited)
{
	//First, find the nodes that are actually connected to the entry bind
	TArray<UMGEdNode_Montage*> MontageEdNodes;
	RebuildNodeTree(RootNode, OwningGraph, MontageEdNodes, Visited);

	// Which of them actually need their payloads re-baked.
	//
	// The object graph above is re-derived unconditionally — it is cheap, and the compiled table is
	// emitted from it.  Baking is the expensive half (a montage refill, a collision sweep and a
	// tracer arc per node), so a topology-only edit skips it for every node that did not change.
	// A node that has never baked is always included: it has no montage yet, and compiling it as-is
	// would put an empty record in the table.
	TArray<UMGEdNode_Montage*> NodesBaking;
	NodesBaking.Reserve(MontageEdNodes.Num());
	for (UMGEdNode_Montage* MontageEdNode : MontageEdNodes)
	{
		const UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(MontageEdNode->RuntimeNode);
		const bool bNeverBaked = !MontageNode || !MontageNode->BakedData.Montage;

		if (bBakeAllNodes || bNeverBaked || NodesToBake.Contains(MontageEdNode))
		{
			NodesBaking.Add(MontageEdNode);
		}
	}

	// Only put a modal progress dialog up for a bake big enough to be worth one.  An incremental
	// re-bake of one or two nodes finishes inside a frame, and flashing a dialog at the designer on
	// every link change is worse than showing nothing at all.
	static constexpr int32 ProgressDialogThreshold = 4;

	FScopedSlowTask RebuildGraphSlowTask(NodesBaking.Num(),
	                                     LOCTEXT("RebuildGraphSlowTask", "Rebuilding MontageGraph..."), true);
	if (NodesBaking.Num() > ProgressDialogThreshold)
	{
		const bool bShowCancelButton = false;
		const bool bAllowInPIE       = true;
		RebuildGraphSlowTask.MakeDialog(bShowCancelButton, bAllowInPIE);
	}

	for (UMGEdNode_Montage* MontageEdNode : NodesBaking)
	{
		RebuildGraphSlowTask.EnterProgressFrame(1.f, LOCTEXT("Rebuilding Montage", "Rebuilding Montage"));

		UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(MontageEdNode->RuntimeNode);
		if (!MontageNode)
		{
			continue;
		}

		MontageNode->SetNodeTitle(FText::FromString(MontageEdNode->MontageDisplayName));

		// No node ID is handed out any more.  Identity is the node's index in the compiled table,
		// assigned by CompileRuntimeTable from the graph's actual shape rather than from the order
		// these happen to be baked in.
		MontageEdNode->RegenerateMontage(OwningGraph, MontageNode);
	}

	// Titles are read by the compile pass and by the dump, so they must be current even on a node
	// that skipped its bake — a rename is a title change and nothing else.
	for (UMGEdNode_Montage* MontageEdNode : MontageEdNodes)
	{
		if (UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(MontageEdNode->RuntimeNode))
		{
			MontageNode->SetNodeTitle(FText::FromString(MontageEdNode->MontageDisplayName));
		}
	}
}

void UMontageEdGraph::RebuildNodeTree(
	UMGEdNode*                  RootNode,
	UMontageGraph*              OwningGraph,
	TArray<UMGEdNode_Montage*>& MontageEdNodes,
	TSet<UMGEdNode*>&           Visited)
{
	UMGEdNode* CurEdNode = RootNode;
	UMGNode*   CurNode   = CurEdNode ? CurEdNode->RuntimeNode : nullptr;
	if (!CurNode)
	{
		return;
	}

	bool bAlreadyVisited = false;
	Visited.Add(CurEdNode, &bAlreadyVisited);
	if (bAlreadyVisited)
	{
		return;
	}

	if (auto MontageEdNode = Cast<UMGEdNode_Montage>(CurEdNode))
	{
		MontageEdNodes.Add(MontageEdNode);
	}

	for (UEdGraphPin* Pin : CurEdNode->Pins)
	{
		if (!Pin || Pin->Direction != EGPD_Output)
		{
			continue;
		}

		for (const UEdGraphPin* LinkedToPin : Pin->LinkedTo)
		{
			if (!LinkedToPin)
			{
				continue;
			}

			if (auto EdgeEdNode = Cast<UMGEdNode_Edge>(LinkedToPin->GetOwningNode()))
			{
				RebuildGraphForEdge(OwningGraph, EdgeEdNode);
				if (UMGEdNode* EndEdNode = EdgeEdNode->GetEndNode())
				{
					RebuildNodeTree(EndEdNode, OwningGraph, MontageEdNodes, Visited);
				}
			}
			else if (auto ChildEdNode = Cast<UMGEdNode>(LinkedToPin->GetOwningNode()))
			{
				UMGNode* ChildNode = ChildEdNode->RuntimeNode;
				if (ChildNode)
				{
					CurNode->ChildrenNodes.Add(ChildNode);
					ChildNode->ParentNodes.Add(CurNode);
					RebuildNodeTree(ChildEdNode, OwningGraph, MontageEdNodes, Visited);
				}
			}
		}
	}

	CurNode->Edges.Sort([](const UMGEdge& A, const UMGEdge& B) {
		return A.Priority > B.Priority;
	});
}

void UMontageEdGraph::ValidateNodes(FCompilerResultsLog* LogResults)
{
	for (const UEdGraphNode* Node : Nodes)
	{
		if (const UMGEdNode* GraphNode = Cast<UMGEdNode>(Node))
		{
			Node->ValidateNodeDuringCompilation(*LogResults);
		}
	}
}

void UMontageEdGraph::AddCompileMessage(const EMessageSeverity::Type Severity, const FString& Message)
{
	const TSharedRef<FTokenizedMessage> Line = FTokenizedMessage::Create(Severity);
	Line->AddToken(FUObjectToken::Create(GetMontageGraphModel()));
	Line->AddToken(FTextToken::Create(FText::FromString(Message)));
	CompileMessages.Add(Line);
}

void UMontageEdGraph::ReportCompileResults()
{
	// Badges: clear the last report's, then let ValidateNodes annotate the nodes its messages name.
	TMap<const UEdGraphNode*, FString> PreviousBadges;
	for (UEdGraphNode* Node : Nodes)
	{
		if (Node && Node->bHasCompilerMessage)
		{
			PreviousBadges.Add(Node, Node->ErrorMsg);
			Node->bHasCompilerMessage = false;
			Node->ErrorType           = EMessageSeverity::Info;
			Node->ErrorMsg.Empty();
		}
	}

	FCompilerResultsLog Results;
	Results.bAnnotateMentionedNodes = true;
	Results.bSilentMode             = true; // published to the Message Log below, not LogBlueprint
	Results.SetSourcePath(GetMontageGraphModel()->GetPathName());
	ValidateNodes(&Results);

	TArray<TSharedRef<FTokenizedMessage>> Messages = MoveTemp(CompileMessages);
	CompileMessages.Reset();
	Messages.Append(Results.Messages);

	// Node widgets read the badge when they are built, so rebuild them when one changed.  The rebuild
	// guard is still held, so this does not schedule another compile.
	bool bBadgesChanged = false;
	for (const UEdGraphNode* Node : Nodes)
	{
		const FString* Previous = Node ? PreviousBadges.Find(Node) : nullptr;
		if (Node && (Node->bHasCompilerMessage != (Previous != nullptr) || (Previous && *Previous != Node->ErrorMsg)))
		{
			bBadgesChanged = true;
			break;
		}
	}
	if (bBadgesChanged)
	{
		Super::NotifyGraphChanged();
	}

	uint32 Hash = 0;
	for (const TSharedRef<FTokenizedMessage>& Message : Messages)
	{
		Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(Message->ToText().ToString()),
		                                             GetTypeHash(static_cast<int32>(Message->GetSeverity()))));
	}
	if (Hash == LastReportedMessagesHash)
	{
		return;
	}
	LastReportedMessagesHash = Hash;
	if (Messages.IsEmpty())
	{
		return;
	}

	FMessageLog Log(MontageGraphCompiler::GetMessageLogName());
	Log.NewPage(FText::FromString(GetNameSafe(GetMontageGraphModel())));
	Log.AddMessages(Messages);
	Log.Notify(FText::Format(LOCTEXT("CompileProblems", "{0} compiled with problems"),
	                         FText::FromString(GetNameSafe(GetMontageGraphModel()))),
	           EMessageSeverity::Warning);
}

bool UMontageEdGraph::Modify(const bool bAlwaysMarkDirty)
{
	const bool bWasSaved = Super::Modify(bAlwaysMarkDirty);

	UMontageGraph* MontageGraphModel = GetMontageGraphModel();
	if (MontageGraphModel)
	{
		MontageGraphModel->Modify();
	}

	// Nodes are not Modify()'d here: every edit that changes one records it itself, and snapshotting
	// the whole graph on each structural edit made every transaction the size of the graph.
	return bWasSaved;
}

void UMontageEdGraph::PostEditUndo()
{
	Super::PostEditUndo();

	NotifyGraphChanged();
}

void UMontageEdGraph::Clear()
{
	// Deliberately does NOT clear the compiled table.  CompileRuntimeTable resets every array it
	// writes before it writes them, so clearing here was redundant on the success path — and on the
	// failure path it was destructive: a compile that aborts (an edge cycle) returns before
	// CompileRuntimeTable runs, which left the graph holding an EMPTY table rather than its previous
	// compilation, and every attack silently stopped resolving until the cycle was fixed.
	//
	// What this does clear is the derived authoring topology, which RebuildNodeTree immediately
	// rebuilds from the ed-graph.  The ed-graph is the source of truth and is never touched.
	NodeMap.Reset();
	EntryNodes.Reset();

	for (UEdGraphNode* Node : Nodes)
	{
		if (const UMGEdNode* EdGraphNode = Cast<UMGEdNode>(Node))
		{
			UMGNode* GraphNode = EdGraphNode->RuntimeNode;
			if (GraphNode)
			{
				GraphNode->ParentNodes.Reset();
				GraphNode->ChildrenNodes.Reset();
				GraphNode->Edges.Reset();

				if (UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(GraphNode))
				{
					MontageNode->AggregatedTags.Reset();
				}
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
