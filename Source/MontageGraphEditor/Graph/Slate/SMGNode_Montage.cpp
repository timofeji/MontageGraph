// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "SMGNode_Montage.h"

#include "SGraphPin.h"
#include "Graph/EdNodes/MGEdNode.h"


#include "MontageGraph/Nodes/MGNode.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "ThumbnailRendering/ThumbnailManager.h"

#define LOCTEXT_NAMESPACE "SMGNode"
void SMGNode_Montage::Construct(const FArguments& InArgs, UMGEdNode* InNode)
{
	check(InNode)
	GraphNode = InNode;
	SetCursor(EMouseCursor::CardinalCross);
	UpdateGraphNode();

	for (auto InputPin : InputPins)
	{
		InputPin->SetShowLabel(false);
	}
	for (auto OutputPin : OutputPins)
	{
		OutputPin->SetShowLabel(false);
	}
}


const bool SMGNode_Montage::IsTitleVisible() const
{
	return false;
}
#undef LOCTEXT_NAMESPACE
