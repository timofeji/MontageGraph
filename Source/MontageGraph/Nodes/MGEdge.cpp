// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "MGEdge.h"

#if WITH_EDITOR
void UMGEdge::SetNodeTitle(const FText& InTitle)
{
	NodeTitle = InTitle;
}
#endif

// NOTE: ShouldTransitionTo and its three overrides used to live here.  Edge evaluation now happens
// against the compiled table in UMontageGraphComponent::WalkGraph, which reads the query payload
// directly — no virtual call, no Cast<>, and one consistent tag context for every edge kind.
//
// The old overrides disagreed with each other: the walk called ShouldTransitionTo for StackCount and
// Combo edges (which appended the ASC's owned tags) but evaluated TagQuery edges directly (which did
// not), so two edge types on the same node matched against different tag sets.
