// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SMGNode_Entry.h"

#include "MontageGraphEditorStyle.h"
#include "Widgets/SBoxPanel.h"
#include "SGraphPin.h"
#include "Graph/EdNodes/MGEdNode_Entry.h"

/////////////////////////////////////////////////////
// SMGNode_Entry

void SMGNode_Entry::Construct(const FArguments& InArgs, UMGEdNode_Entry* InNode)
{
	GraphNode = InNode;

	SetCursor(EMouseCursor::CardinalCross);

	UpdateGraphNode();
}

const bool SMGNode_Entry::IsTitleVisible() const
{
	return false;
}

FSlateColor SMGNode_Entry::GetBorderBackgroundColor() const
{
	constexpr FLinearColor InactiveStateColor(1.f, 1.f, 1.f, 0.07f);
	return InactiveStateColor;
}
