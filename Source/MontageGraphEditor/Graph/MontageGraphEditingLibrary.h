// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MontageGraphEditingLibrary.generated.h"

class UAnimSequenceBase;
class UMontageGraph;

/**
 * Scripted edits to a montage graph's authoring graph, for tools that author attacks without the graph
 * editor open (the game's animation coverage tool, editor Python).
 *
 * Every edit is one undoable transaction, goes through the same node and edge classes the editor
 * creates, and ends with UMontageEdGraph::RebuildRuntimeGraph so the compiled table and the baked
 * montages are current before the call returns. Nodes are addressed by their stable NodeId (the id the
 * compiled table carries), never by index.
 */
UCLASS()
class MONTAGEGRAPHEDITOR_API UMontageGraphEditingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * In the montage node NodeId, points every sequence segment that plays From at To instead.
	 * Fails (with OutError) when there is no such node or no segment plays From.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static bool ReplaceNodeSequence(UMontageGraph* Graph, FGuid NodeId, UAnimSequenceBase* From, UAnimSequenceBase* To, FString& OutError);

	/**
	 * Adds a montage node under ParentNodeId, reached by an edge requiring every tag in RequiredTags that
	 * outranks every edge the parent already has, so a press carrying them now lands on the new node
	 * first. One tag becomes an exact Tag edge; several become an all-of TagQuery edge (a graph that
	 * branches on stance and direction in one edge needs both).
	 *
	 * The new node copies TemplateNodeId's tracks and node configs (timing, damage, collision), with
	 * every sequence segment playing Sequence instead. OutNodeId is the new node's NodeId.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static bool AddTagBranch(UMontageGraph* Graph, FGuid ParentNodeId, FGameplayTagContainer RequiredTags, FGuid TemplateNodeId,
		UAnimSequenceBase* Sequence, FGuid& OutNodeId, FString& OutError);

	/**
	 * Adds an entry bind for EntryTag and, under it, one montage node reached unconditionally. The node
	 * copies TemplateNodeId's tracks and node configs, with every sequence segment playing Sequence
	 * instead when one is given. Fails when the graph already has an entry for the tag. OutNodeId is the
	 * new node's NodeId.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static bool AddEntry(UMontageGraph* Graph, FGameplayTag EntryTag, FGuid TemplateNodeId, UAnimSequenceBase* Sequence,
		FGuid& OutNodeId, FString& OutError);

	/**
	 * Gives every collision window that follows Mount and names no body the body BodyTag.  A window with no tag
	 * sweeps the wielder's own bodies on its mount -- a fist or a foot, right for a punch -- so a window that
	 * swings a held weapon must name the weapon body it strikes with.  For example, with weapon bodies tagged
	 * Weapon.Body.Edge and Weapon.Body.Pommel, a window tagged Weapon.Body sweeps both and one tagged
	 * Weapon.Body.Edge only the blade.  Returns how many windows it tagged; the graph is rebuilt and rebaked when
	 * any changed.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static int32 TagUntaggedCollisionWindows(UMontageGraph* Graph, FName Mount, FGameplayTag BodyTag, FString& OutError);

	/** One line per compiled node, "Index|NodeId|DebugName|Montage|EntryTag|AggregatedTags": the ids the
	 *  edits above take, for a script that has no graph editor to read them from. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static TArray<FString> DescribeNodes(const UMontageGraph* Graph);

	/** Recompiles the runtime table and rebakes changed nodes, as the graph editor does on save. */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Editing")
	static bool RebuildGraph(UMontageGraph* Graph, FString& OutError);
};
