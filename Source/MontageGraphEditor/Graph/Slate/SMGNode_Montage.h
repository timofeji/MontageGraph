// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "SMGNode.h"

class UMGNode_Montage;
class UMontageGraphNodeBase;
class UMGEdNode;

class MONTAGEGRAPHEDITOR_API SMGNode_Montage : public SMGNode
{
public:
	SLATE_BEGIN_ARGS(SMGNode_Montage) {}
	SLATE_ARGUMENT(FMargin, ContentPadding)
	SLATE_ARGUMENT(FMargin, ContentInternalPadding)
	SLATE_ARGUMENT(float, PinSize)
	SLATE_ARGUMENT(float, PinPadding)
	SLATE_ARGUMENT(bool, DrawVerticalPins)
	SLATE_ARGUMENT(bool, DrawHorizontalPins)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs, UMGEdNode* InNode);


	virtual const bool IsTitleVisible() const override;

};

