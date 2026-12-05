// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateColor.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "SNodePanel.h"
#include "SMGNode.h"


class UMGEdNode_Entry;

class SMGNode_Entry : public SMGNode
{
public:
	SLATE_BEGIN_ARGS(SMGNode_Entry){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMGEdNode_Entry* InNode);

	// SNodePanel::SNode interface
	// End of SNodePanel::SNode interface


	virtual const bool IsTitleVisible() const override;

protected:
	FSlateColor GetBorderBackgroundColor() const;
};
