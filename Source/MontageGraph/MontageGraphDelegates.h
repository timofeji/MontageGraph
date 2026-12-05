// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"

class APawn;
class UMontageGraph;
class UMGNode;
class UMGNode_Montage;
class UMontageGraphComponent;

struct MONTAGEGRAPH_API FMontageGraphDelegates
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMontageGraphProcessed,
	                                     const UMontageGraphComponent* Component,
	                                     const UMGNode& Node);
	
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMontageGraphInitialized,
	                                     const UMontageGraphComponent* Component);
	
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMontageGraphReset,
	                                     const UMontageGraphComponent& Component);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMontageGraphNodeEvaluated,
	                                     const UMGNode *Node);

	/** Called when the Graph activates a node*/
	static FOnMontageGraphProcessed OnGraphNodeLinked;

	
	/** Called when the Graph tries to find a node. */
	static FOnMontageGraphProcessed OnGraphNodeSelected;
	
	/** Called when the current node is first initialized. */
	static FOnMontageGraphInitialized OnGraphInitialized;

	/** Called when the current node is reset. */
	static FOnMontageGraphReset OnGraphReset;



	static FOnMontageGraphNodeEvaluated OnNodeEvaluated;

#if WITH_EDITOR

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMontageGraphNodeBaked,
	                                     UMontageGraph*   /* OwnerGraph */,
	                                     UMGNode_Montage* /* Node */);

	/**
	 * A montage node has just finished baking every track into its FMGBakedNodeData.
	 *
	 * THE hook for post-processing that the graph must not itself perform.  A listener may write into
	 * Node->BakedData.ExtendedPayloads and it will be carried into the compiled table — both the full
	 * compile and the single-node rebake copy the map after this fires.
	 *
	 * Fires once per node per bake, from UMGEdNode_Montage::BakeMontageToNode, which is the one place
	 * both rebuild paths funnel through.  A full graph rebuild fires it for every node before the
	 * compiled table is emitted; a single-node rebake fires it for that node before its record is
	 * patched.
	 *
	 * Listeners run synchronously inside the bake, so keep them proportionate — a slow listener is
	 * felt as a slow graph save.
	 */
	static FOnMontageGraphNodeBaked OnNodeBaked;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMontageGraphRecompiled, UMontageGraph* /* Graph */);

	/**
	 * A graph's compiled table has just been re-emitted or patched.
	 *
	 * Fires for a full recompile AND for a single-node or single-track re-bake, because a listener
	 * cannot tell the difference from the outside: both can move a payload out from under a handle
	 * it is holding.  Only the full recompile can renumber nodes, which is exactly why anything
	 * caching an FMGNodeHandle has to re-resolve through FMGCompiledNode::NodeId rather than assume
	 * its index survived.
	 *
	 * Editor only.  A cooked build's table is emitted at bake time and never changes.
	 */
	static FOnMontageGraphRecompiled OnGraphRecompiled;

#endif
};
