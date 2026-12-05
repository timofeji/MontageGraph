// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

class UMontageGraph;
class UMontageEdGraph;

/**
 * Free helpers of the compile stage (MontageGraphCompiler.cpp) that the incremental rebuild in
 * MontageEdGraph.cpp also calls.  The compile passes themselves are UMontageEdGraph members.
 */
namespace MontageGraphCompiler
{
	/** The Message Log listing compile problems are published to (registered by the editor module). */
	inline FName GetMessageLogName() { return TEXT("MontageGraph"); }

	/** Error on compiled nodes that ended up pointing at the same montage, in the log and in Reporter's report. */
	void ReportSharedMontages(const UMontageGraph* Graph, UMontageEdGraph* Reporter = nullptr);

	/** Copy a node's baked extended payloads into its compiled record, hard pointers to soft. */
	void CopyExtendedPayloads(const TMap<FName, TObjectPtr<UObject>>& From,
	                          TMap<FName, TSoftObjectPtr<UObject>>&   To);
}
