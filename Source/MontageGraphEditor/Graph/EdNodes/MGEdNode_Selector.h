// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "MGEdNode.h"
#include "MGEdNode_Selector.generated.h"



/** Editor Graph Node for Selector nodes in Montage Graphs. Based off UAnimStateSelectorNode for state machine graphs in Anim BP. */
UCLASS(MinimalAPI)
class UMGEdNode_Selector : public UMGEdNode
{
	GENERATED_BODY()

public:
	UMGEdNode_Selector();

	//~ Begin UEdGraphNode Interface
	virtual FText   GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FText   GetTooltipText() const override;
	virtual bool    CanDuplicateNode() const override { return true; }
	virtual void    ValidateNodeDuringCompilation(class FCompilerResultsLog& MessageLog) const override;
	virtual FString GetDocumentationExcerptName() const override;
	virtual FString GetDocumentationLink() const override;
	virtual void    NodeConnectionListChanged() override;
	FLinearColor GetNodeTitleColor() const override;
	FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
	//~ End UEdGraphNode Interface
};
