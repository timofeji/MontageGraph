// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphDelegates.h"

FMontageGraphDelegates::FOnMontageGraphProcessed FMontageGraphDelegates::OnGraphNodeLinked;
FMontageGraphDelegates::FOnMontageGraphProcessed FMontageGraphDelegates::OnGraphNodeSelected;

FMontageGraphDelegates::FOnMontageGraphReset FMontageGraphDelegates::OnGraphReset;
FMontageGraphDelegates::FOnMontageGraphInitialized  FMontageGraphDelegates::OnGraphInitialized;
FMontageGraphDelegates::FOnMontageGraphNodeEvaluated FMontageGraphDelegates::OnNodeEvaluated;


#if WITH_EDITOR
FMontageGraphDelegates::FOnMontageGraphNodeBaked FMontageGraphDelegates::OnNodeBaked;
FMontageGraphDelegates::FOnMontageGraphRecompiled FMontageGraphDelegates::OnGraphRecompiled;
#endif

