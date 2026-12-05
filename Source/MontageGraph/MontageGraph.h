// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"          // FGameplayEffectQuery, for the compiled StackCount payloads
#include "MontageGraphCompiled.h"
#include "Nodes/MGNode.h"
#include "GameplayTagContainer.h"
#include "Interfaces/Interface_PreviewMeshProvider.h"
#include "UObject/Object.h"
#include "MontageGraph.generated.h"

class UMGNode_Montage;
class UEdGraph;
class UCollisionTracerBank;
class UGameplayEffectBank;
class UAbilitySystemComponent;
class USkeletalMesh;

/**
 * Per-walk inputs for UMontageGraph::Walk (and UMontageGraphComponent::WalkGraph, which forwards to it).
 *
 * Deliberately not a USTRUCT: it holds borrowed pointers and lives for the duration of one call.
 */
struct FMGWalkContext
{
	/** The complete tag context to match edges against.  Null means "no tags". */
	const FGameplayTagContainer* Tags = nullptr;

	/** Only consulted by EMGEdgeKind::StackCount edges.  Null makes every such edge fail. */
	const UAbilitySystemComponent* ASC = nullptr;

	/**
	 * Hard stop on descent length.  Cycles are a bake error (the editor refuses to compile one),
	 * so this is a backstop against a graph that predates that check, not the primary defence.
	 */
	int32 MaxDepth = 64;

	FMGWalkContext() = default;
	FMGWalkContext(const FGameplayTagContainer& InTags, const UAbilitySystemComponent* InASC)
		: Tags(&InTags), ASC(InASC) {}
};

/**
 * 
 */
UCLASS()
class MONTAGEGRAPH_API UMontageGraph : public UObject, public IInterface_PreviewMeshProvider
{
	GENERATED_BODY()


public:
	// ── Compiled runtime table ────────────────────────────────────────────────
	//
	// Emitted by UMontageEdGraph::CompileRuntimeTable at bake time.  This is what the runtime reads:
	// flat, contiguous, and self-consistent by construction — a node's montage, collision bank,
	// effect bank and tags all live at one index in one array.
	//
	// The UMGNode / UMGEdge object graph above remains the AUTHORING representation (the ed-graph
	// holds hard references to it and undo/redo needs it transactional).  It is not read at runtime.

	UPROPERTY(VisibleAnywhere, Category = "Montage Graph|Compiled")
	TArray<FMGCompiledNode> CompiledNodes;

	/** All nodes' edges, concatenated.  Each node owns the span [EdgeOffset, EdgeOffset+EdgeCount). */
	UPROPERTY(VisibleAnywhere, Category = "Montage Graph|Compiled")
	TArray<FMGCompiledEdge> CompiledEdges;

	/** All nodes' raw children, concatenated.  Span addressed by ChildOffset/ChildCount. */
	UPROPERTY(VisibleAnywhere, Category = "Montage Graph|Compiled")
	TArray<int32> CompiledChildren;

	/** Payloads for EMGEdgeKind::TagQuery, addressed by FMGCompiledEdge::QueryIndex.  ::Tag edges
	 *  need no entry here — their one tag is stored inline on the edge. */
	UPROPERTY()
	TArray<FGameplayTagQuery> EdgeTagQueries;

	/** Payloads for EMGEdgeKind::StackCount, addressed by FMGCompiledEdge::QueryIndex. */
	UPROPERTY()
	TArray<FGameplayEffectQuery> EdgeEffectQueries;

	/** Entry tag -> index into CompiledNodes.  The compiled form of RootNodes. */
	UPROPERTY(VisibleAnywhere, Category = "Montage Graph|Compiled")
	TMap<FGameplayTag, int32> EntryNodes;

	/**
	 * Streaming units, one per entry tag.  See FMGBranch.
	 *
	 * This is derived from the tables above and is not itself read by the walk — nothing about
	 * residency may change which node a walk resolves to, or two machines with different weapons
	 * equipped would disagree about the same replicated input.
	 */
	UPROPERTY()
	TMap<FGameplayTag, FMGBranch> Branches;

	/** Backing store for FMGBranch::NodeOffset/NodeCount — indices into CompiledNodes. */
	UPROPERTY()
	TArray<int32> BranchNodes;

	/** Backing store for FMGBranch::AssetOffset/AssetCount — one entry per payload package. */
	UPROPERTY()
	TArray<FSoftObjectPath> BranchAssets;

	/**
	 * Stable node id -> index into CompiledNodes.
	 *
	 * The one way to name a node across a re-bake.  Indices are positional and are reassigned by any
	 * topology change, so anything that outlives a compile — a component's active node, a
	 * single-node rebake locating its own record — round-trips through this.
	 */
	UPROPERTY()
	TMap<FGuid, int32> NodeIdToIndex;

	// ── Compiled table accessors ──────────────────────────────────────────────

	FORCEINLINE bool IsValidNode(const FMGNodeHandle Handle) const
	{
		return CompiledNodes.IsValidIndex(Handle.Index);
	}

	FORCEINLINE const FMGCompiledNode* GetNode(const FMGNodeHandle Handle) const
	{
		return CompiledNodes.IsValidIndex(Handle.Index) ? &CompiledNodes[Handle.Index] : nullptr;
	}

	UAnimMontage*                GetNodeMontage(FMGNodeHandle Handle) const;
	UCollisionTracerBank*        GetNodeTracerBank(FMGNodeHandle Handle) const;
	UGameplayEffectBank*         GetNodeEffectBank(FMGNodeHandle Handle) const;

	/** One montage path per payload package the branch touches.  Empty for an unknown tag. */
	TArrayView<const FSoftObjectPath> GetBranchAssets(const FGameplayTag& EntryTag) const;

	/** Every compiled node index in one branch.  Empty for an unknown tag. */
	TArrayView<const int32> GetBranchNodes(const FGameplayTag& EntryTag) const;

	/**
	 * Every payload object one branch needs HELD: each node's montage and every object outered to it
	 * (tracer bank, effect bank, extended payloads), deduplicated.  Empty for an unknown tag.
	 *
	 * This, not GetBranchAssets, is what a branch request has to name.  Loading a montage loads the
	 * rest of its package, but nothing keeps those objects: the montage does not reference its bank or
	 * arc, the compiled table only points at them softly, and outside the editor GC ignores
	 * RF_Standalone.  A request naming only montages watches the first GC after the load collect every
	 * bank in the branch, and a cooked package cannot recreate a collected export -- so the node
	 * animates with no collision from then on.  PIE never shows it: the authoring nodes hard-reference
	 * every payload.
	 */
	void GetBranchPayloadPaths(const FGameplayTag& EntryTag, TArray<FSoftObjectPath>& OutPaths) const;

	/** Human-readable branch table with per-branch residency.  Backs `montagegraph.branches`. */
	FString DescribeBranches() const;
	const FGameplayTagContainer& GetNodeTags(FMGNodeHandle Handle) const;

	/**
	 * A named payload another module baked onto this node, or null.
	 *
	 * Reads FMGCompiledNode::ExtendedPayloads, so it answers in cooked builds — unlike going through
	 * the authoring node, which does not survive a cook.
	 */
	UObject* GetNodeExtendedPayload(FMGNodeHandle Handle, FName Key) const;

	template <typename T>
	T* GetNodeExtended(const FMGNodeHandle Handle, const FName Key) const
	{
		return Cast<T>(GetNodeExtendedPayload(Handle, Key));
	}

	// ── Per-node designer config ──────────────────────────────────────────────
	//
	// Tuning data authored per node and baked into FMGCompiledNode::Configs.  Lookup walks that
	// node's handful of configs and returns the first one assignable to the requested type, so a
	// derived config answers a base-type query (a grapple that IS an attack answers attack
	// questions).  No allocation, no FName lookup, no UObject indirection.
	//
	// NEVER cache the returned pointer across frames: an in-editor re-bake reallocates CompiledNodes.

	/** Untyped form, for Blueprint and for callers that only have a UScriptStruct. */
	const FMGNodeConfig* FindNodeConfig(FMGNodeHandle Handle, const UScriptStruct* ConfigType) const;

	template <typename T>
	const T* GetNodeConfig(FMGNodeHandle Handle) const
	{
		static_assert(std::is_base_of_v<FMGNodeConfig, T>, "T must derive from FMGNodeConfig.");

		if (const FMGCompiledNode* Node = GetNode(Handle))
		{
			for (const TInstancedStruct<FMGNodeConfig>& Config : Node->Configs)
			{
				// GetPtr<T> routes through UE::StructUtils::GetStructPtr, which does the IsChildOf
				// test and returns null on a mismatch — hence no explicit type check here.
				if (const T* Typed = Config.GetPtr<T>())
				{
					return Typed;
				}
			}
		}
		return nullptr;
	}

	/** Handle for an entry tag, or an invalid handle if the graph has no such entry. */
	FMGNodeHandle FindEntry(const FGameplayTag& EntryTag) const;

	/**
	 * The single graph descent: from Start, follow the first passing edge at each node (edge order is
	 * the authored priority) until no edge passes.  Returns an invalid handle if the walk never left
	 * Start -- "no edge matched" and "nothing to play" are the same answer to every caller.
	 *
	 * Reads only the compiled table, so it needs no component and no live actor: gameplay walks it
	 * through UMontageGraphComponent::WalkGraph, and editor tools ask the same question offline.
	 * Ctx.Tags is the COMPLETE match context; nothing is folded back in from an ASC.
	 *
	 * OutPath, when given, receives every node the walk stood on, Start first -- what editor tools need
	 * to know where a press left the authored branches.
	 */
	FMGNodeHandle Walk(FMGNodeHandle Start, const FMGWalkContext& Ctx, TArray<FMGNodeHandle>* OutPath = nullptr) const;

	/**
	 * Handle for a stable node id, or an invalid handle if this graph has no such node.
	 *
	 * Use this to re-resolve a handle after an in-editor recompile: the node's index will very
	 * probably have moved, and following the old index would silently arm a different action.
	 */
	FMGNodeHandle FindNode(const FGuid& NodeId) const;

	/** Human-readable dump of the compiled table.  Backs the `montagegraph.dump` command. */
	UFUNCTION(BlueprintPure, Category = "Montage Graph|Debug")
	FString DescribeCompiledTable() const;


	/** IPreviewMeshProviderInterface interface */
	virtual void SetPreviewMesh(USkeletalMesh* PreviewMesh, bool bMarkAsDirty = true) override;
	virtual USkeletalMesh* GetPreviewMesh() const override;

	/** The default skeletal mesh to use when previewing this asset */
	UPROPERTY(duplicatetransient, AssetRegistrySearchable)
	TSoftObjectPtr<class USkeletalMesh> PreviewSkeletalMesh;

#if WITH_EDITORONLY_DATA
	/**
	 * What the editor previews this graph's collision windows swinging — a weapon archetype, or anything
	 * else implementing IMGCollisionBodyProvider.
	 *
	 * Each window draws the bodies it would actually sweep with this equipped, resolved by the same rule
	 * the game uses; windows that would fall back to their own authored shape draw that instead, in the
	 * window's colour.  Edits to the provider's bodies show up live.  Empty previews every window's own
	 * shape, which is what an unarmed fighter sweeps.
	 *
	 * Editor-only and never read at runtime; `montagegraph.bodies` checks the same pairing as text.
	 */
	UPROPERTY(EditAnywhere, Category = "Preview", meta = (AllowedClasses = "/Script/Engine.DataAsset"))
	TSoftObjectPtr<UObject> PreviewBodyProvider;

	/**
	 * The mesh whose proportions collision windows are baked at.  Empty bakes on the preview mesh, so
	 * changing the viewport's preview mesh changes the next bake; set this to pin the bake to one
	 * character.  Editor-only: the bake reads it, the runtime never does.
	 */
	UPROPERTY(EditAnywhere, Category = "Collision")
	TSoftObjectPtr<USkeletalMesh> BakeReferenceMesh;
#endif

#if WITH_EDITORONLY_DATA
	/** Internal Node Class type used to know which classes to consider when drawing out context menu in graphs */
	TSubclassOf<UMGNode> NodeType;

	UPROPERTY()
	UEdGraph* EditorGraph;
#endif

};
