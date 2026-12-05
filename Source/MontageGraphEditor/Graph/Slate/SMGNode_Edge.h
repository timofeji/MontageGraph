// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "SGraphNode.h"

class UMGEdNode_Edge;

class MONTAGEGRAPHEDITOR_API SMGNode_Edge : public SGraphNode
{
public:
	SLATE_BEGIN_ARGS(SMGNode_Edge) {}
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, UMGEdNode_Edge* InNode);

	//~ Begin SGraphNode interface
	virtual bool RequiresSecondPassLayout() const override;
	virtual void PerformSecondPassLayout(const TMap<UObject*, TSharedRef<SNode>>& InNodeToWidgetLookup) const override;
	virtual void UpdateGraphNode() override;
	//~ End SGraphNode interface

	// Calculate position for multiple nodes to be placed between a start and end point, by providing this nodes index and max expected nodes
	void PositionBetweenTwoNodesWithOffset(const FGeometry& StartGeom, const FGeometry& EndGeom, int32 NodeIndex, int32 MaxNodes) const;

	void OnNameTextCommited(const FText& InText, ETextCommit::Type CommitInfo);

protected:
	FSlateColor GetEdgeColor() const;

	const FSlateBrush* GetEdgeImage() const;

	EVisibility GetEdgeImageVisibility() const;
private:

	/** Cached version of GraphNode being observed by this widget with correct type */
	UMGEdNode_Edge* CachedGraphEdge = nullptr;

	/** The edge's own icon, when it has one.  Reused every paint; GetEdgeImage only swaps its texture. */
	mutable FSlateBrush EdgeIconBrush;
};
