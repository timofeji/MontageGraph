// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include  "MGNode_Montage.h"


#define LOCTEXT_NAMESPACE "MGNode_Montage"

#if WITH_EDITOR
FText UMGNode_Montage::GetNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Sequence");
}


FLinearColor UMGNode_Montage::GetBackgroundColor() const
{
	return  FLinearColor::Blue.Desaturate(0.24f);
}
#endif

#undef LOCTEXT_NAMESPACE
