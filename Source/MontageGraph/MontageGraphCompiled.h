// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MontageGraphNodeConfig.h"
#include "StructUtils/InstancedStruct.h"
#include "MontageGraphCompiled.generated.h"

class UAnimMontage;
class UCollisionTracerBank;
class UGameplayEffectBank;
class UMGNode;

/**
 * Runtime identity of a graph node: an index into UMontageGraph::CompiledNodes.
 *
 * Replaces the old `UMGNode*` + `uint16 ID` pair.  The pointer form could not be trusted across a
 * rebake and could not be used as a stable container key; the raw ID form silently indexed four
 * parallel arrays that nothing kept in sync.  One index into one table is both.
 */
USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FMGNodeHandle
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Montage Graph")
	int32 Index = INDEX_NONE;

	FMGNodeHandle() = default;
	explicit FMGNodeHandle(int32 InIndex) : Index(InIndex) {}

	FORCEINLINE bool IsValid() const { return Index >= 0; }
	FORCEINLINE void Reset() { Index = INDEX_NONE; }

	FORCEINLINE bool operator==(const FMGNodeHandle& Other) const { return Index == Other.Index; }
	FORCEINLINE bool operator!=(const FMGNodeHandle& Other) const { return Index != Other.Index; }

	friend FORCEINLINE uint32 GetTypeHash(const FMGNodeHandle& Handle) { return ::GetTypeHash(Handle.Index); }

	FString ToString() const { return IsValid() ? FString::FromInt(Index) : TEXT("<none>"); }
};


/** What an edge tests.  Baked from the authoring UMGEdge_* subclass so the walk needs no Cast<>. */
UENUM()
enum class EMGEdgeKind : uint8
{
	/**
	 * Never taken by the walk.
	 *
	 * Where a plain UMGEdge (or any subclass carrying no condition) lands.  This is not a quirk of
	 * the compiler — it is what the graph has always done: the old walk tested only for the three
	 * conditional edge subclasses, so an unconditional edge matched none of them and was skipped.
	 *
	 * Such edges are still meaningful as TOPOLOGY: they are how combo chains are authored, and the
	 * game's own combo logic follows them positionally through the child spans rather than by walking.  Compiling
	 * them as unconditionally-taken would make a fresh press descend the whole chain and play the
	 * LAST montage in it.
	 */
	Never,
	/** Compound tag query against the caller's context (UMGEdge_TagQuery). */
	TagQuery,
	/** Aggregated gameplay effect stack count against a threshold (UMGEdge_StackCount). */
	StackCount,

	// NOTE: value 3 was `Combo` — UMGEdge_Combo, which evaluated identically to TagQuery and was
	// used by no asset.  Config/DefaultEngine.ini redirects it.  Do not reuse the slot: this enum is
	// serialized into every baked graph, so new kinds go on the END.

	/**
	 * One tag against the caller's context (UMGEdge_Tag).  The common case, and the only kind the
	 * bake can aggregate exactly — see UMGEdge_Tag.
	 */
	Tag = 4,
};


/** What a node is.  Only Montage nodes carry playable data; the rest are routing. */
UENUM()
enum class EMGNodeKind : uint8
{
	Entry,
	Montage,
	Selector,
	Conduit,
};


/**
 * One compiled edge.  POD: no UObject, no vtable, no virtual dispatch.
 *
 * Array order is the authored priority — the editor sorts UMGNode::Edges by UMGEdge::Priority
 * before compiling, and the compiler preserves that order into each node's edge span.  The walk
 * takes the first edge that passes.
 */
USTRUCT()
struct MONTAGEGRAPH_API FMGCompiledEdge
{
	GENERATED_BODY()

	/** Index into UMontageGraph::CompiledNodes. */
	UPROPERTY()
	int32 TargetNode = INDEX_NONE;

	/** Index into EdgeTagQueries (TagQuery) or EdgeEffectQueries (StackCount).  Unused by Tag. */
	UPROPERTY()
	int32 QueryIndex = INDEX_NONE;

	UPROPERTY()
	int32 RequiredStacks = 0;

	/**
	 * EMGEdgeKind::Tag only.  Stored INLINE rather than in a side table: the whole point of the Tag
	 * kind is that testing it costs one container lookup, and a QueryIndex would put a second cache
	 * miss in front of it.
	 */
	UPROPERTY()
	FGameplayTag MatchTag;

	UPROPERTY()
	EMGEdgeKind Kind = EMGEdgeKind::Never;

	/** EMGEdgeKind::Tag only.  HasTagExact rather than HasTag — see UMGEdge_Tag::bExactMatch. */
	UPROPERTY()
	bool bExactMatch = false;

	/** Diagnostics only.  The authority is this edge's position in its node's span. */
	UPROPERTY()
	uint8 Priority = 0;
};


/**
 * Everything reachable from one entry tag, as spans.
 *
 * A branch is the streaming unit. Nodes reachable from multiple entry tags appear in each
 * branch, and the registry reference-counts the overlap.
 *
 * Spans rather than per-branch arrays because this is serialized into every graph and read on the
 * hot equip path: two int32 pairs per entry.  A request reads the node span rather than walking the
 * graph -- see UMontageGraph::GetBranchPayloadPaths for why it cannot be the asset span alone.
 */
USTRUCT()
struct MONTAGEGRAPH_API FMGBranch
{
	GENERATED_BODY()

	/** Span into UMontageGraph::BranchNodes (which holds indices into CompiledNodes). */
	UPROPERTY()
	int32 NodeOffset = 0;

	UPROPERTY()
	int32 NodeCount = 0;

	/**
	 * Span into UMontageGraph::BranchAssets -- one montage path per payload package the branch touches.
	 * Says which packages a branch loads, not what it has to hold: see GetBranchPayloadPaths.
	 */
	UPROPERTY()
	int32 AssetOffset = 0;

	UPROPERTY()
	int32 AssetCount = 0;
};

/**
 * One compiled node.  Everything the runtime needs to play and sweep a node lives here, addressed
 * by the same index — there are no parallel arrays left to fall out of step.
 */
USTRUCT()
struct MONTAGEGRAPH_API FMGCompiledNode
{
	GENERATED_BODY()

	/**
	 * PAYLOADS ARE SOFT.  The compiled TOPOLOGY is not, and the distinction is load-bearing.
	 *
	 * Consumers can replicate traversal inputs instead of node handles, then re-derive
	 * the live node by walking this table itself.  A walk that could reach a node on one machine and
	 * not another is a desync, not a hitch -- which is why the edge tables, the child spans, the
	 * entry map and every scalar on this struct stay hard and fully resident, and only the things a
	 * walk never reads are allowed to stream.
	 *
	 * Null when not resident.  Use UMontageGraph::GetNodeMontage and friends rather than .Get(),
	 * because those honour MontageGraph.BlockingLoadOnMiss: outside Shipping a missed pre-warm
	 * degrades to a hitch and a loud log instead of an attack that silently does nothing.
	 */
	UPROPERTY()
	TSoftObjectPtr<UAnimMontage> Montage;

	/** Null when the node authored no collision track. Soft -- see Montage. */
	UPROPERTY()
	TSoftObjectPtr<UCollisionTracerBank> TracerBank;

	/** Null when the node authored no gameplay effect track. Soft -- see Montage. */
	UPROPERTY()
	TSoftObjectPtr<UGameplayEffectBank> EffectBank;

	/**
	 * Designer tuning payloads, authored per node (damage scalars, knockback, whatever a use case
	 * needs).  Usually empty, rarely more than two entries.
	 *
	 * Read with UMontageGraph::GetNodeConfig<T>() — and never cache the returned pointer across
	 * frames, since an in-editor re-bake reallocates CompiledNodes out from under it.
	 */
	UPROPERTY()
	TArray<TInstancedStruct<FMGNodeConfig>> Configs;

	/**
	 * Named payloads produced by systems the graph itself knows nothing about — copied verbatim from
	 * FMGBakedNodeData::ExtendedPayloads at compile time.
	 *
	 * FMGBakedNodeData has always advertised an extension slot, but until now it dead-ended at the
	 * authoring object: the only way to read one back was ResolveAuthoringNode, which returns null in
	 * a cooked build.  Anything written there was therefore editor-only by accident.  Carrying the map
	 * across is what makes the slot mean what it says.
	 *
	 * Deliberately untyped.  The typed fields above are the payloads the graph itself acts on (it
	 * plays the montage, it sweeps the bank); a payload here is one some other module bakes and reads,
	 * and giving it a field would put that module's vocabulary into the plugin.
	 */
	UPROPERTY()
	TMap<FName, TSoftObjectPtr<UObject>> ExtendedPayloads;

	/** Span into UMontageGraph::CompiledEdges. */
	UPROPERTY()
	int32 EdgeOffset = 0;

	UPROPERTY()
	int32 EdgeCount = 0;

	/** Span into UMontageGraph::CompiledChildren (raw child node indices, edge conditions ignored). */
	UPROPERTY()
	int32 ChildOffset = 0;

	UPROPERTY()
	int32 ChildCount = 0;

	/** Union of every entry/edge tag on the path that reaches this node.  Used for stance queries. */
	UPROPERTY()
	FGameplayTagContainer AggregatedTags;

	UPROPERTY()
	EMGNodeKind Kind = EMGNodeKind::Montage;

	/** Display name, baked so the debugger and combat UI need no authoring object. */
	UPROPERTY()
	FName DebugName = NAME_None;

	/**
	 * Stable identity, copied from UMGNode::NodeId.
	 *
	 * The Index in FMGNodeHandle is positional and is invalidated by any topology change; this is
	 * not.  Anything that has to survive an in-editor recompile — a component's active node, a
	 * single-node rebake locating its own record — keys on this instead.
	 */
	UPROPERTY()
	FGuid NodeId;

#if WITH_EDITORONLY_DATA
	/**
	 * Back-pointer to the authoring UObject, for the graph debugger.
	 *
	 * Editor-only: the UMGNode*-returning compatibility shims that used to resolve through this on
	 * the cooked path are gone, so a cooked build now carries no UMGNode objects at all.  Reach it
	 * through UMontageGraphComponent::ResolveAuthoringNode rather than touching it directly.
	 */
	UPROPERTY()
	TObjectPtr<UMGNode> AuthoringNode = nullptr;
#endif
};
