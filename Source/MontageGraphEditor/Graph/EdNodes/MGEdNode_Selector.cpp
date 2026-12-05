// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGEdNode_Selector.h"

#include "MontageGraphEditorStyle.h"
#include "MontageGraphEditorTypes.h"
#include "MontageGraph/Nodes/MGNode_Selector.h"

#define LOCTEXT_NAMESPACE "MGEdNode_Selector"

UMGEdNode_Selector::UMGEdNode_Selector()
{
	bCanRenameNode = false;
}

FLinearColor UMGEdNode_Selector::GetNodeTitleColor() const
{
	return FLinearColor(FColor::FromHex(TEXT("#252525FF")));
}

FSlateIcon UMGEdNode_Selector::GetIconAndTint(FLinearColor& OutColor) const
{
	return FSlateIcon(FMontageGraphEditorStyle::Get().GetStyleSetName(), "MontageGraph.Node.Icon.Selector");
}

FText UMGEdNode_Selector::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("SelectorNodeTitle", "Selector");
}

FText UMGEdNode_Selector::GetTooltipText() const
{
	return LOCTEXT("SelectorNodeTooltip",
	               "This is a Selector, which allows branching out beginning of Montage Graph based on an initial Transition Input");
}

void UMGEdNode_Selector::ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const
{
	Super::ValidateNodeDuringCompilation(MessageLog);
}

FString UMGEdNode_Selector::GetDocumentationExcerptName() const
{
	return TEXT("UAnimStateNode");
}

FString UMGEdNode_Selector::GetDocumentationLink() const
{
	return TEXT("Shared/GraphNodes/AnimationStateMachine");
}

void UMGEdNode_Selector::NodeConnectionListChanged()
{
	Super::NodeConnectionListChanged();
}

#undef LOCTEXT_NAMESPACE
