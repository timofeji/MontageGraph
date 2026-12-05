// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
// The pure compile stage of UMontageEdGraph: authored object graph in, UMontageGraph's compiled table
// out.  The lifecycle, the incremental rebuild scheduler and undo stay in MontageEdGraph.cpp.

#include "MontageGraphCompiler.h"
#include "MontageEdGraph.h"

#include "MontageGraphEditorLog.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Collision/MontageGameplayEffectBank.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "MontageGraph/Nodes/MontageGraphNode_Entry.h"
#include "MontageGraph/Nodes/MGNode_Selector.h"
#include "Animation/AnimMontage.h"
#include "GameplayTagContainer.h"

namespace MontageGraphCompiler
{

/**
 * Report compiled nodes that ended up pointing at the same montage.
 *
 * This is the name collision WarnDuplicateMontageNames (MontageEdGraph.cpp) warns about actually
 * happening: two reachable nodes claimed one name, so the second bake refilled what the first had
 * just written and both records now name one montage.  Both attacks play the same animation and
 * sweep the same collision windows, with nothing in the log to say so.  Checked on the compiled table rather than on the authored names because that is where the
 * condition is observable.
 */
void ReportSharedMontages(const UMontageGraph* Graph, UMontageEdGraph* Reporter)
{
	// Keyed on the PATH rather than the object: payloads are soft now, so two records can name one
	// montage while neither of them is resident, and comparing resolved pointers would miss exactly
	// the case this exists to catch.
	TMap<FSoftObjectPath, int32> FirstUser;
	for (int32 i = 0; i < Graph->CompiledNodes.Num(); ++i)
	{
		const FMGCompiledNode& Node = Graph->CompiledNodes[i];
		if (Node.Montage.IsNull())
		{
			continue;
		}

		const FSoftObjectPath Path = Node.Montage.ToSoftObjectPath();

		if (const int32* Existing = FirstUser.Find(Path))
		{
			const FString Message = FString::Printf(
				TEXT("Nodes '%s' and '%s' both compiled to montage '%s'. They share a display name, so one "
				     "overwrote the other's bake — rename one of them."),
				*Graph->CompiledNodes[*Existing].DebugName.ToString(), *Node.DebugName.ToString(), *Path.ToString());
			UE_LOG(LogMontageGraphEditor, Error, TEXT("[%s]: %s"), *GetNameSafe(Graph), *Message);
			if (Reporter)
			{
				Reporter->AddCompileMessage(EMessageSeverity::Error, Message);
			}
		}
		else
		{
			FirstUser.Add(Path, i);
		}
	}
}

/**
 * Copy a node's baked extended payloads into its compiled record, hard pointers to soft.
 *
 * The bake works in resident objects; the compiled table stores paths so a payload can stream.  A
 * payload that is not itself a top-level asset -- an inner object of the montage, which is what
 * every one of these is today -- still gets a valid path, and resolving it loads the montage's
 * package, which is exactly the package the branch request already asked for.
 */
void CopyExtendedPayloads(const TMap<FName, TObjectPtr<UObject>>& From,
                          TMap<FName, TSoftObjectPtr<UObject>>&   To)
{
	To.Reset();
	To.Reserve(From.Num());
	for (const TPair<FName, TObjectPtr<UObject>>& Pair : From)
	{
		To.Add(Pair.Key, TSoftObjectPtr<UObject>(Pair.Value.Get()));
	}
}

} // namespace MontageGraphCompiler

void UMontageEdGraph::MapGraphAggregateTags(const TMap<FGameplayTag, UMGNode*>& EntryMap)
{
	// Sorted so two bakes of an unchanged graph aggregate in the same order (see CompileRuntimeTable).
	TArray<FGameplayTag> SortedEntryTags;
	EntryMap.GetKeys(SortedEntryTags);
	SortedEntryTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	for (const FGameplayTag& EntryTag : SortedEntryTags)
	{
		FGameplayTagContainer BindTags;
		BindTags.AddTag(EntryTag);

		// Visited set is per-entry: the same node reached from two entries should aggregate each
		// entry's tags.  Within one entry it stops an authored cycle from recursing forever.
		TSet<UMGNode*> Visited;
		MapSubGraph(EntryMap[EntryTag], BindTags, Visited);
	}
}

void UMontageEdGraph::MapSubGraph(UMGNode* CurNode, FGameplayTagContainer TraversedTags, TSet<UMGNode*>& Visited)
{
	if (!CurNode)
	{
		return;
	}

	bool bAlreadyVisited = false;
	Visited.Add(CurNode, &bAlreadyVisited);
	if (bAlreadyVisited)
	{
		return;
	}

	if (UMGNode_Montage* AnimNode = Cast<UMGNode_Montage>(CurNode))
	{
		// Appended, so a node two entries reach carries both entries' tags.  Clear() resets them.
		AnimNode->AggregatedTags.AppendTags(TraversedTags);
	}


	for (auto NodeEdge : CurNode->Edges)
	{
		if (!NodeEdge || !NodeEdge->EndNode)
		{
			continue;
		}

		FGameplayTagContainer EdgeTags = FGameplayTagContainer(TraversedTags);

		if (const UMGEdge_Tag* TagEdge = Cast<UMGEdge_Tag>(NodeEdge))
		{
			// Exact, with nothing to reconstruct: the edge tests one tag, so one tag is what reaching
			// the node through it required.  This is the whole reason UMGEdge_Tag is worth having —
			// Consumer queries use these tags to describe reachable nodes, and
			// the query branch below can only approximate them.
			EdgeTags.AddTag(TagEdge->Tag);
		}
		else if (const UMGEdge_TagQuery* TagQueryEdge = Cast<UMGEdge_TagQuery>(NodeEdge))
		{
			// APPROXIMATE.  GetGameplayTagArray returns every tag the query mentions regardless of
			// operator or nesting, so ANY(A,B) comes out claiming the node required BOTH.  Only the
			// top-level negations are subtracted back out.  Author a UMGEdge_Tag where you can, and
			// treat a node's aggregated tags as a hint rather than a contract where you cannot.
			FGameplayTagQueryExpression Expr;
			TagQueryEdge->Query.GetQueryExpr(Expr);

			EdgeTags.AppendTags(FGameplayTagContainer::CreateFromArray(TagQueryEdge->Query.GetGameplayTagArray()));
			for (auto ExprSet : Expr.ExprSet)
			{
				if (ExprSet.ExprType == EGameplayTagQueryExprType::NoTagsMatch || ExprSet.ExprType == EGameplayTagQueryExprType::NoExprMatch)
				{
					EdgeTags.RemoveTags(FGameplayTagContainer::CreateFromArray(ExprSet.TagSet));
				}
			}
		}

		// A stack-count edge contributes no tags — it tests effect stacks, not the tag context.
		// Neither does an unconditional edge: it is combo topology, not a condition.

		MapSubGraph(NodeEdge->EndNode, EdgeTags, Visited);
	}
}

void UMontageEdGraph::ValidateNodeConfigs(const FMGCompiledNode& Compiled)
{
	const int32 Num = Compiled.Configs.Num();
	for (int32 i = 0; i < Num; ++i)
	{
		const UScriptStruct* TypeA = Compiled.Configs[i].GetScriptStruct();
		if (!TypeA)
		{
			UE_LOG(LogMontageGraphEditor, Warning,
			       TEXT("[%s]: node config %d has no struct type set and will be ignored."),
			       *Compiled.DebugName.ToString(), i);
			continue;
		}

		for (int32 j = i + 1; j < Num; ++j)
		{
			const UScriptStruct* TypeB = Compiled.Configs[j].GetScriptStruct();
			if (!TypeB)
			{
				continue;
			}

			// Lookup returns the FIRST config assignable to the requested type, so two configs on one
			// node where either could answer the same query makes the winner depend on authoring
			// order.  Exact duplicates are the common case; a base/derived pair is the subtle one.
			if (TypeA->IsChildOf(TypeB) || TypeB->IsChildOf(TypeA))
			{
				UE_LOG(LogMontageGraphEditor, Warning,
				       TEXT("[%s]: node configs %d (%s) and %d (%s) can both answer the same lookup; "
					        "the earlier one always wins.  Keep one."),
				       *Compiled.DebugName.ToString(), i, *TypeA->GetName(), j, *TypeB->GetName());
			}
		}
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  CompileRuntimeTable
//
//  Flattens the authored object graph into UMontageGraph's compiled table.
//
//  Three passes, because edges cannot be emitted until every node they might
//  target has an index:
//    1. Number every node reachable from an entry (BFS, deterministic order).
//    2. Emit each node's edge and child spans, moving query payloads into the
//       side tables and reducing the edge subclass to an EMGEdgeKind.
//    3. Copy the playable payloads across from BakedData.
//
//  Entries are walked in sorted tag order so two bakes of an unchanged graph
//  produce byte-identical tables — otherwise `montagegraph.dump` is useless as
//  a regression oracle.
// ─────────────────────────────────────────────────────────────────────────────

void UMontageEdGraph::CompileRuntimeTable(UMontageGraph* OwningGraph, const TMap<FGameplayTag, UMGNode*>& EntryMap)
{
	if (!OwningGraph)
	{
		return;
	}

	OwningGraph->CompiledNodes.Reset();
	OwningGraph->CompiledEdges.Reset();
	OwningGraph->CompiledChildren.Reset();
	OwningGraph->EdgeTagQueries.Reset();
	OwningGraph->EdgeEffectQueries.Reset();
	OwningGraph->EntryNodes.Reset();
	OwningGraph->NodeIdToIndex.Reset();
	OwningGraph->Branches.Reset();
	OwningGraph->BranchNodes.Reset();
	OwningGraph->BranchAssets.Reset();

	// ── Pass 1: number every reachable node ───────────────────────────────────

	TArray<FGameplayTag> SortedEntryTags;
	EntryMap.GetKeys(SortedEntryTags);
	SortedEntryTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	TMap<UMGNode*, int32> NodeToIndex;
	TArray<UMGNode*>      Ordered;   // parallel to CompiledNodes; index == compiled index
	TArray<UMGNode*>      Queue;

	auto Enqueue = [&NodeToIndex, &Ordered, &Queue](UMGNode* Node) -> int32
	{
		if (!Node)
		{
			return INDEX_NONE;
		}
		if (const int32* Existing = NodeToIndex.Find(Node))
		{
			return *Existing;
		}

		const int32 NewIndex = Ordered.Add(Node);
		NodeToIndex.Add(Node, NewIndex);
		Queue.Add(Node);
		return NewIndex;
	};

	for (const FGameplayTag& EntryTag : SortedEntryTags)
	{
		UMGNode* EntryNode = EntryMap[EntryTag];
		const int32 EntryIndex = Enqueue(EntryNode);
		if (EntryIndex != INDEX_NONE)
		{
			OwningGraph->EntryNodes.Add(EntryTag, EntryIndex);
		}
	}

	// Breadth-first from the entries.  Both edge targets and raw children are
	// followed: the runtime addresses children directly for graph-shape queries
	// (UI, AI scoring) even where no edge condition reaches them.
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		UMGNode* Node = Queue[Head];

		for (const UMGEdge* Edge : Node->Edges)
		{
			if (Edge)
			{
				Enqueue(Edge->EndNode);
			}
		}
		for (UMGNode* Child : Node->ChildrenNodes)
		{
			Enqueue(Child);
		}
	}

	// ── Passes 2 & 3: emit spans and payloads ─────────────────────────────────

	OwningGraph->CompiledNodes.SetNum(Ordered.Num());

	TSet<FGuid> UsedNodeIds;
	UsedNodeIds.Reserve(Ordered.Num());

	for (int32 i = 0; i < Ordered.Num(); ++i)
	{
		UMGNode*         Source   = Ordered[i];
		FMGCompiledNode& Compiled = OwningGraph->CompiledNodes[i];

		Compiled.DebugName     = FName(*Source->GetNodeTitle().ToString());
		Compiled.AuthoringNode = Source;

		// Stable identity.  Assigned here rather than at node creation so that graphs authored before
		// NodeId existed acquire one on their next bake, and so that a pasted node — which duplicates
		// its Instanced RuntimeNode, GUID and all — is caught and re-guided rather than silently
		// sharing its source's identity.  Order is deterministic (BFS from sorted entry tags), so
		// which of a duplicated pair keeps the original id is deterministic too.
		if (!Source->NodeId.IsValid() || UsedNodeIds.Contains(Source->NodeId))
		{
			Source->NodeId = FGuid::NewGuid();
		}
		UsedNodeIds.Add(Source->NodeId);

		Compiled.NodeId = Source->NodeId;
		OwningGraph->NodeIdToIndex.Add(Source->NodeId, i);

		// Kind, and the playable payload for the one kind that has any.
		if (UMGNode_Montage* MontageNode = Cast<UMGNode_Montage>(Source))
		{
			Compiled.Kind           = EMGNodeKind::Montage;
			Compiled.Montage        = MontageNode->BakedData.Montage;
			Compiled.TracerBank     = MontageNode->BakedData.CollisionTracer;
			Compiled.AggregatedTags = MontageNode->AggregatedTags;

			// The FName payload lookup happens here, once at bake, instead of on every arm.
			Compiled.EffectBank = MontageNode->BakedData.GetExtended<UGameplayEffectBank>(TEXT("GameplayEffectBank"));

			Compiled.Configs = MontageNode->BakedData.NodeConfigs;

			// Everything a system outside the graph baked onto this node.  Copied wholesale rather
			// than looked up by key, because the graph does not know — and must not need to know —
			// what keys exist.  See FMGCompiledNode::ExtendedPayloads.
			MontageGraphCompiler::CopyExtendedPayloads(MontageNode->BakedData.ExtendedPayloads, Compiled.ExtendedPayloads);

			ValidateNodeConfigs(Compiled);
		}
		else if (Source->IsA<UMontageGraphNode_Entry>())
		{
			Compiled.Kind = EMGNodeKind::Entry;
		}
		else if (Source->IsA<UMGNode_Selector>())
		{
			Compiled.Kind = EMGNodeKind::Selector;
		}
		else
		{
			Compiled.Kind = EMGNodeKind::Conduit;
		}

		// Edges.  RebuildNodeTree already sorted Source->Edges by Priority — that order IS the
		// runtime priority, so it is preserved verbatim into the span.
		Compiled.EdgeOffset = OwningGraph->CompiledEdges.Num();
		for (const UMGEdge* Edge : Source->Edges)
		{
			if (!Edge || !Edge->EndNode)
			{
				continue;
			}

			const int32* Target = NodeToIndex.Find(Edge->EndNode);
			if (!Target)
			{
				// Unreachable from any entry — the node was never numbered, so the edge has
				// nowhere to point.  Dropping it matches the old walk, which could not have
				// reached it either.
				continue;
			}

			FMGCompiledEdge& CompiledEdge = OwningGraph->CompiledEdges.AddDefaulted_GetRef();
			CompiledEdge.TargetNode = *Target;
#if WITH_EDITORONLY_DATA
			CompiledEdge.Priority = Edge->Priority;
#endif

			// One Cast<> per edge, at bake time, instead of three per edge per node visit at runtime.
			// StackCount must be tested before its GameplayEffectQuery base.
			if (const UMGEdge_StackCount* StackEdge = Cast<UMGEdge_StackCount>(Edge))
			{
				CompiledEdge.Kind           = EMGEdgeKind::StackCount;
				CompiledEdge.RequiredStacks = StackEdge->RequiredNumOfStacks;
				CompiledEdge.QueryIndex     = OwningGraph->EdgeEffectQueries.Add(StackEdge->Query);
			}
			else if (const UMGEdge_Tag* SingleTagEdge = Cast<UMGEdge_Tag>(Edge))
			{
				CompiledEdge.Kind        = EMGEdgeKind::Tag;
				CompiledEdge.MatchTag    = SingleTagEdge->Tag;
				CompiledEdge.bExactMatch = SingleTagEdge->bExactMatch;

				if (!SingleTagEdge->Tag.IsValid())
				{
					// Compiles to a tag nothing can match, so the edge is dead.  Worth saying out
					// loud: a half-authored edge otherwise just quietly never fires.
					UE_LOG(LogMontageGraphEditor, Warning,
						TEXT("[%s]: tag edge '%s' -> '%s' has no tag set and can never be taken."),
						*GetNameSafe(OwningGraph),
						*Source->GetNodeTitle().ToString(),
						*Edge->EndNode->GetNodeTitle().ToString());
				}
			}
			else if (const UMGEdge_TagQuery* TagEdge = Cast<UMGEdge_TagQuery>(Edge))
			{
				CompiledEdge.Kind       = EMGEdgeKind::TagQuery;
				CompiledEdge.QueryIndex = OwningGraph->EdgeTagQueries.Add(TagEdge->Query);
			}
			else
			{
				// Base UMGEdge, or any subclass with no condition on it.  NOT walkable: the old walk
				// tested only the three conditional subclasses, so these were never taken, and
				// compiling them as unconditional would make a fresh press descend the entire chain
				// and play its last montage instead of its first.
				//
				// They still carry the chain's shape, which is how combos are authored — the combat
				// FSM steps along the child spans rather than walking these.
				CompiledEdge.Kind = EMGEdgeKind::Never;
			}
		}
		Compiled.EdgeCount = OwningGraph->CompiledEdges.Num() - Compiled.EdgeOffset;

		// Raw children, edge conditions ignored.
		Compiled.ChildOffset = OwningGraph->CompiledChildren.Num();
		for (UMGNode* Child : Source->ChildrenNodes)
		{
			if (const int32* ChildIndex = NodeToIndex.Find(Child))
			{
				OwningGraph->CompiledChildren.Add(*ChildIndex);
			}
		}
		Compiled.ChildCount = OwningGraph->CompiledChildren.Num() - Compiled.ChildOffset;
	}

	CompileBranches(OwningGraph);

	MG_LOG("CompileRuntimeTable: %d node(s), %d edge(s), %d entr(ies), %d branch(es)",
		OwningGraph->CompiledNodes.Num(), OwningGraph->CompiledEdges.Num(), OwningGraph->EntryNodes.Num(),
		OwningGraph->Branches.Num());
}


// ─────────────────────────────────────────────────────────────────────────────
//  CompileBranches
//
//  Emits the streaming units: for each entry tag, everything reachable from it
//  and the payload packages those nodes need.
//
//  Walked over the COMPILED table rather than over the authored UMGNode graph,
//  even though the authored walk is right there in pass 1.  Two reasons: the
//  compiled spans are what the runtime walk actually follows, so a branch
//  derived from them cannot disagree with what a walk can reach; and it makes
//  the pass independent of authoring state, which is what lets a migration
//  commandlet backfill branches on a graph it does not re-author.
// ─────────────────────────────────────────────────────────────────────────────

void UMontageEdGraph::CompileBranches(UMontageGraph* OwningGraph)
{
	OwningGraph->Branches.Reset();
	OwningGraph->BranchNodes.Reset();
	OwningGraph->BranchAssets.Reset();

	TArray<FGameplayTag> SortedEntryTags;
	OwningGraph->EntryNodes.GetKeys(SortedEntryTags);
	SortedEntryTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	for (const FGameplayTag& EntryTag : SortedEntryTags)
	{
		const int32 EntryIndex = OwningGraph->EntryNodes[EntryTag];

		// Per-entry visited set: a node reachable from two entries belongs to BOTH branches, and the
		// registry ref-counts the overlap.  Sharing one set across entries would give whichever
		// branch happened to be walked first sole ownership of the shared nodes, and releasing it
		// would strand the other branch's attacks with no montage.
		TSet<int32>   Visited;
		TArray<int32> Queue;

		auto Enqueue = [&Visited, &Queue](const int32 Index)
		{
			bool bAlready = false;
			Visited.Add(Index, &bAlready);
			if (!bAlready)
			{
				Queue.Add(Index);
			}
		};

		if (OwningGraph->CompiledNodes.IsValidIndex(EntryIndex))
		{
			Enqueue(EntryIndex);
		}

		FMGBranch Branch;
		Branch.NodeOffset  = OwningGraph->BranchNodes.Num();
		Branch.AssetOffset = OwningGraph->BranchAssets.Num();

		// Deduplicated per branch: several nodes can share one payload package when they share a
		// display name, and a duplicate in the request list is a duplicate ref-count to balance.
		TSet<FSoftObjectPath> BranchAssetSet;

		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 Index = Queue[Head];
			OwningGraph->BranchNodes.Add(Index);

			const FMGCompiledNode& Node = OwningGraph->CompiledNodes[Index];

			// Only the montage is listed: BranchAssets is the per-package list the residency dump
			// reports, and every other payload is an inner object of the montage in the same package.
			// It is NOT what a branch request names.  Loading the montage loads the tracer bank,
			// effect bank and arc too, but holds none of them -- see
			// UMontageGraph::GetBranchPayloadPaths.
			if (!Node.Montage.IsNull())
			{
				const FSoftObjectPath Path = Node.Montage.ToSoftObjectPath();
				bool bAlready = false;
				BranchAssetSet.Add(Path, &bAlready);
				if (!bAlready)
				{
					OwningGraph->BranchAssets.Add(Path);
				}
			}

			// Edge targets AND raw children, matching pass 1 -- the runtime addresses children
			// directly for graph-shape queries even where no edge condition reaches them, so a child
			// left out of the branch is an attack the combat UI can see and the game cannot play.
			for (int32 e = Node.EdgeOffset; e < Node.EdgeOffset + Node.EdgeCount; ++e)
			{
				if (OwningGraph->CompiledEdges.IsValidIndex(e))
				{
					const int32 Target = OwningGraph->CompiledEdges[e].TargetNode;
					if (OwningGraph->CompiledNodes.IsValidIndex(Target))
					{
						Enqueue(Target);
					}
				}
			}

			for (int32 c = Node.ChildOffset; c < Node.ChildOffset + Node.ChildCount; ++c)
			{
				if (OwningGraph->CompiledChildren.IsValidIndex(c))
				{
					const int32 Child = OwningGraph->CompiledChildren[c];
					if (OwningGraph->CompiledNodes.IsValidIndex(Child))
					{
						Enqueue(Child);
					}
				}
			}
		}

		Branch.NodeCount  = OwningGraph->BranchNodes.Num()  - Branch.NodeOffset;
		Branch.AssetCount = OwningGraph->BranchAssets.Num() - Branch.AssetOffset;

		OwningGraph->Branches.Add(EntryTag, Branch);
	}
}

// ─────────────────────────────────────────────────────────────────────────────
//  FindEdgeCycle
//
//  Three-colour DFS over the authored edges.  White = unvisited, grey = on the
//  current stack, black = fully explored.  An edge into a grey node closes a
//  cycle, which would make the runtime walk spin until its depth cap and would
//  hang the editor's own recursive passes outright.
// ─────────────────────────────────────────────────────────────────────────────

bool UMontageEdGraph::FindEdgeCycle(const TMap<FGameplayTag, UMGNode*>& EntryMap, FString& OutDescription) const
{
	enum class EColour : uint8 { White, Grey, Black };
	TMap<UMGNode*, EColour> Colours;
	TArray<UMGNode*>        Stack;

	// Explicit stack rather than recursion: the whole point is to survive a graph deep or cyclic
	// enough that recursion would not.
	struct FFrame { UMGNode* Node; int32 NextEdge; };

	TArray<FGameplayTag> SortedEntryTags;
	EntryMap.GetKeys(SortedEntryTags);
	SortedEntryTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	for (const FGameplayTag& EntryTag : SortedEntryTags)
	{
		UMGNode* Root = EntryMap[EntryTag];
		if (!Root || Colours.FindRef(Root) == EColour::Black)
		{
			continue;
		}

		TArray<FFrame> Frames;
		Frames.Push({Root, 0});
		Colours.Add(Root, EColour::Grey);

		while (Frames.Num() > 0)
		{
			FFrame& Frame = Frames.Last();

			if (Frame.NextEdge >= Frame.Node->Edges.Num())
			{
				Colours.Add(Frame.Node, EColour::Black);
				Frames.Pop();
				continue;
			}

			const UMGEdge* Edge = Frame.Node->Edges[Frame.NextEdge++];
			if (!Edge || !Edge->EndNode)
			{
				continue;
			}

			UMGNode* Next = Edge->EndNode;
			const EColour NextColour = Colours.FindRef(Next);

			if (NextColour == EColour::Grey)
			{
				// Found it — report the whole loop, not just the closing edge.
				TArray<FString> Names;
				bool bOnCycle = false;
				for (const FFrame& F : Frames)
				{
					bOnCycle |= (F.Node == Next);
					if (bOnCycle)
					{
						Names.Add(F.Node->GetNodeTitle().ToString());
					}
				}
				Names.Add(Next->GetNodeTitle().ToString());
				OutDescription = FString::Join(Names, TEXT(" -> "));
				return true;
			}

			if (NextColour == EColour::White)
			{
				Colours.Add(Next, EColour::Grey);
				Frames.Push({Next, 0});
			}
		}
	}

	return false;
}
