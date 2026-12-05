// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "MontageGraph/MontageGraphComponent.h"
#include "UObject/Object.h"
#include "MGEdge.generated.h"
class UMGNode;
struct FGameplayTag;
/**
 * 
 */
UCLASS(Blueprintable)
class MONTAGEGRAPH_API UMGEdge : public UObject
{
	GENERATED_BODY()

public:
	/** Start or parent node for this edge */
	UPROPERTY(BlueprintReadOnly, Category = "MontageGraph")
	TObjectPtr<UMGNode> StartNode;

	/** End or child node for this edge */
	UPROPERTY(BlueprintReadOnly, Category = "MontageGraph")
	TObjectPtr<UMGNode> EndNode;

	// Authoring only.  The condition on this edge is compiled into an FMGCompiledEdge at bake time
	// and evaluated there; nothing calls into these objects at runtime.

#if WITH_EDITORONLY_DATA
	FText NodeTitle;

	/* An edge with a higher priority value will be selected over edges with lower that also had their rules evaluated to true*/
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	uint8 Priority = 0;

#endif

#if WITH_EDITOR
	virtual FText GetNodeTitle() const { return NodeTitle; }
	virtual void  SetNodeTitle(const FText& InTitle);
#endif

	/**
	 * Does this edge carry a condition the walk can test?
	 *
	 * False on the base class, and that is not an oversight — an unconditional edge is how a combo
	 * chain is authored.  It is TOPOLOGY: game code steps along it positionally, while the walk
	 * deliberately never takes it (compiling it as always-taken would make a fresh press descend the
	 * whole chain and play its last montage).  See EMGEdgeKind::Never.
	 *
	 * Exists so that "unconditional means combo link" is stated once, rather than being implied by
	 * the `else` arm of a Cast<> chain in the compiler and re-derived by every other reader.
	 */
	virtual bool IsConditional() const { return false; }
};


/**
 * The common case: this edge is taken when one tag is present in the walk context.
 *
 * Prefer this over UMGEdge_TagQuery for anything a single tag can say — which, in practice, is
 * nearly everything a graph branches on: a stance, a combat style, a combo step, an attack
 * direction.  It is not merely cheaper to evaluate (one FGameplayTagContainer lookup against an
 * inline tag, instead of a byte-code walk over a query in a side table); it is the only form the
 * bake can aggregate EXACTLY.  UMontageEdGraph::MapSubGraph has to approximate a query by unioning
 * every tag it mentions and subtracting the negated ones, and consumer reachability queries
 * reads the result.
 */
UCLASS(Blueprintable)
class MONTAGEGRAPH_API UMGEdge_Tag : public UMGEdge
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	FGameplayTag Tag;

	/**
	 * false — HasTag: a more specific tag in the context matches this one.  Context
	 *   Mode.Group.Variant takes an edge authored as Mode.Group, which is how related modes
	 *   shares one branch.
	 * true — HasTagExact: only this tag, nothing beneath it.  What an exclusive
	 *   Direction.* edge wants, so that Direction.Forward.Right does not also satisfy Direction.Forward.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	bool bExactMatch = false;

	virtual bool IsConditional() const override { return true; }
};


/**
 * A compound condition, for the cases one tag genuinely cannot express (a negation, an either/or).
 *
 * Reach for UMGEdge_Tag first.  A query authored as ALL(X), ANY(X) or ALL(ALL(X)) all mean "X" and
 * only differ in how they read — that ambiguity is the cost of this class, and the bake cannot
 * recover the node's tags from it exactly.
 */
UCLASS(Blueprintable)
class MONTAGEGRAPH_API UMGEdge_TagQuery : public UMGEdge
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	FGameplayTagQuery Query;

	virtual bool IsConditional() const override { return true; }
};


/**
 * Base for effect-driven edges.  Abstract: a bare gameplay-effect query names no threshold, so the
 * bake has nothing to compile it into and it would silently become a non-walkable edge.  Use
 * UMGEdge_StackCount.
 */
UCLASS(Abstract)
class MONTAGEGRAPH_API UMGEdge_GameplayEffectQuery : public UMGEdge
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	FGameplayEffectQuery Query;
};


UCLASS(Blueprintable)
class MONTAGEGRAPH_API UMGEdge_StackCount : public UMGEdge_GameplayEffectQuery
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Transition Rules")
	int32 RequiredNumOfStacks = 0;

	virtual bool IsConditional() const override { return true; }
};

// NOTE: UMGEdge_Combo is gone.  It was byte-for-byte UMGEdge_TagQuery — same FGameplayTagQuery,
// evaluated identically by the walk — and no asset ever used it.  Its only real distinction was an
// accident: MapSubGraph casts to UMGEdge_TagQuery, which UMGEdge_Combo did not derive from, so a
// combo edge silently contributed nothing to a node's aggregated tags.  Redirected to
// UMGEdge_TagQuery in Config/DefaultEngine.ini.