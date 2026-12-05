// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UMGEdNode;
class FMontageGraphEditor;
class UMontageGraphComponent;
class UMontageGraph;
class UMGNode;

/**
 * Follows a PIE instance of the graph being edited: which node it selected, and the path back to the
 * entry that led there.  Owned by FMontageGraphEditor; the ed-graph only holds a weak pointer to it.
 */
class MONTAGEGRAPHEDITOR_API FMontageGraphDebugger
{
public:
	FMontageGraphDebugger();
	~FMontageGraphDebugger();

	void Setup(UMontageGraph* InMontageGraphAsset, TSharedRef<class FMontageGraphEditor, ESPMode::ThreadSafe> InEditorOwner);

	bool IsDebuggerReady() const;

	void OnBeginPIE(const bool bIsSimulating);
	void OnEndPIE(const bool bIsSimulating);

	void OnObjectSelected(UObject* Object);

	void OnGraphInitialized(const UMontageGraphComponent* InitializedGraphComponent);
	void OnGraphNodeSelected(const UMontageGraphComponent* EvaluatedGraphComponent, const UMGNode& EvaluatedNode);

	static bool IsPIESimulating();

	FString GetDebuggedInstanceDesc() const;
	FString GetActorLabel(const AActor* InActor, const bool bIncludeNetModeSuffix = true, const bool bIncludeSpawnedContext = true) const;
	FString DescribeInstance(const AActor& ActorToDescribe) const;
	void OnInstanceSelectedInDropdown(AActor* SelectedActor);
	void GetMatchingInstances(TArray<UMontageGraphComponent*>& MatchingInstances);

	TWeakObjectPtr<UMGNode> SelectedNode;
	TArray<TWeakObjectPtr<const UMGEdNode>> SelectedNodes;

private:
	/** Stop listening to every play-session delegate this subscribed to. */
	void UnbindPlayDelegates();

	/** Rebuild the editor toolbar, unless Setup is still running (the editor rebuilds it after). */
	void RegenerateEditorToolbar() const;

	/** Is this component running the graph this editor has open? */
	bool IsDebuggingGraphOf(const UMontageGraphComponent* Component) const;

	/** The ed node whose runtime node is Node, in the graph this editor has open. */
	UMGEdNode* FindEdNode(const UMGNode& Node) const;

	/** Node, then every node on the way back to its entry, following first input links. */
	static void CollectPathToEntry(UMGEdNode* Node, TArray<TWeakObjectPtr<const UMGEdNode>>& OutPath);

	/** owning editor */
	TWeakPtr<FMontageGraphEditor> EditorOwner;

	/** Graph currently loaded in editor*/
	TWeakObjectPtr<UMontageGraph> MontageGraphAsset;

	/** instance for debugging */
	TWeakObjectPtr<AActor> CurrentlyDebuggedActor;

	/** all known MontageGraphComponent instances, cached for debugging*/
	TArray<TWeakObjectPtr<UMontageGraphComponent>> KnownInstances;

	/** cached PIE state */
	bool bIsPIEActive = false;

	/** Set while Setup runs, so it does not rebuild a toolbar the editor is about to build. */
	bool bInSetup = false;
};
