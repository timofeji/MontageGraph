// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MGNode.generated.h"

class UMGEdge;
/**
 * 
 */
UCLASS()
class MONTAGEGRAPH_API UMGNode : public UObject
{
	GENERATED_BODY()

public:
	
	// NOTE: `int ID` lived here.  It indexed the graph's old parallel arrays, and the bake could hand
	// out an ID that did not match what it appended — a node's identity is now its index in the
	// compiled table, derived from the graph's shape rather than from bake order.

	/**
	 * Identity that survives a re-bake.
	 *
	 * FMGNodeHandle is an index into CompiledNodes, so any change to the graph's shape renumbers
	 * every node: a handle held across a recompile silently starts naming a different action.  This
	 * GUID is what a holder re-resolves through (UMontageGraph::FindNode), and what a single-node
	 * rebake finds its compiled record by.
	 *
	 * Assigned lazily by CompileRuntimeTable, which also re-guids duplicates — a pasted ed-node
	 * duplicates its Instanced RuntimeNode and would otherwise carry its source's GUID.
	 */
	UPROPERTY()
	FGuid NodeId;

	// Authoring topology.  Read at BAKE time to build the compiled table; never at runtime.
	UPROPERTY(BlueprintReadOnly, Category = "Montage Graph")
	TArray<UMGNode*> ChildrenNodes;

	UPROPERTY(BlueprintReadOnly, Category = "Montage Graph")
	TArray<UMGEdge*> Edges;

	
	virtual FText GetNodeTitle() const;
	/** When set, replaces the node's default title. */
	FText NodeTitle;

#if WITH_EDITORONLY_DATA
	
	TArray<UMGNode*> ParentNodes;
#endif

#if WITH_EDITOR

	virtual bool IsNameEditable() const;

	/** Simply returns the value of NodeTitle, and is overridden in child classes to fallback to animation asset name if NodeTitle is empty. */
	virtual void SetNodeTitle(const FText& NewTitle);

	virtual FLinearColor GetBackgroundColor() const { return FLinearColor::White; };

	virtual bool CanCreateConnection(UMGNode* Other, FText& ErrorMessage);
	virtual bool CanCreateConnectionTo(UMGNode* Other, int32 NumberOfChildrenNodes, FText& ErrorMessage);
	virtual bool CanCreateConnectionFrom(UMGNode* Other, int32 NumberOfParentNodes, FText& ErrorMessage);
#endif
};
