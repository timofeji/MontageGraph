// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once



#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "MGEdNode.h"
#include "DopeSheet/Tracks/IDopeSheetTrackContainer.h"
#include "MontageGraph/MontageGraphNodeConfig.h"
#include "StructUtils/InstancedStruct.h"
#include "MGEdNode_Montage.generated.h"

class UDopeSheetTrackBase;
class FDopeSheetTrackModel;

/** Editor Graph Node for Selector nodes in Montage Graphs. Based off UAnimStateMontageNode for state machine graphs in Anim BP. */
UCLASS(MinimalAPI)
class UMGEdNode_Montage : public UMGEdNode , public IDopeSheetTrackContainer
{
	GENERATED_BODY()

public:
	UMGEdNode_Montage();
	

	
	UPROPERTY()
	TArray<UDopeSheetTrackBase*> MontageTracks;

	/**
	 * Per-node designer tuning.  Add one entry per config type this node needs — the picker lists
	 * every FMGNodeConfig subclass in the project, game-module ones included.
	 *
	 * Baked through UMGNode_Montage::BakedData into FMGCompiledNode::Configs, where the runtime reads
	 * it with GetNodeConfig<T>().  A node with none behaves exactly as it did before configs existed.
	 */
	UPROPERTY(EditAnywhere, Category = "NodeConfig", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<FMGNodeConfig>> NodeConfigs;

	UPROPERTY(AssetRegistrySearchable)
	FString MontageDisplayName;

	FName SlotName;


	void MarkStale();

	DECLARE_MULTICAST_DELEGATE(FOnMontageTracksChanged);

	/**
	 * This node's track lists changed shape -- a track or sub-track added, removed, reordered, or
	 * restored by an undo.  A per-track OnTrackPropertiesChanged cannot carry this: a listener only
	 * hears the tracks it bound, and a new track is by definition not one of them.
	 */
	FOnMontageTracksChanged OnTracksChanged;

	/**
	 * Queue the bake a track-list change needs, dirty the node, and broadcast OnTracksChanged.
	 *
	 * @param AddedTrack A track that was just added and is the only change.  Its own TrackPayload
	 *                   bake is all it can contribute, so the node's other payloads are left alone.
	 *                   Null for anything else -- a removal, a reorder, an undo -- which re-bakes the
	 *                   whole node, because only a full bake takes a removed track's output back out.
	 */
	void NotifyTracksChanged(UDopeSheetTrackBase* AddedTrack = nullptr);

	/**
	 * Add or update one exact node-config type using Unreal property import text.
	 *
	 * This is intentionally generic so editor scripts can author any FMGNodeConfig subclass without
	 * needing Python to reach through FInstancedStruct's opaque storage. Existing config values are
	 * preserved unless named in PropertyValues. Returns an empty string on success, otherwise a
	 * diagnostic and leaves NodeConfigs unchanged.
	 */
	UFUNCTION(BlueprintCallable, Category = "NodeConfig")
	FString UpsertNodeConfigProperties(UScriptStruct* ConfigType,
		const TMap<FName, FString>& PropertyValues, bool bRemoveInvalidConfigs = false);

	/** Human-readable config types and values, suitable for migration verification. */
	UFUNCTION(BlueprintPure, Category = "NodeConfig")
	FString DescribeNodeConfigs() const;

	/** Name every payload object of this node is derived from: the display name, or its stable id. */
	FString GetPayloadBaseName(const class UMGNode_Montage* MontageNode) const;

	/**
	 * The package this node's payloads bake into, created on demand.
	 *
	 * Null for a transient graph, which makes the bake fall back to outering the montage to the graph
	 * — the pre-split layout, still correct, just not streamable.
	 */
	UObject* ResolvePayloadOuter(class UMontageGraph* OwnerGraph, class UMGNode_Montage* MontageNode) const;

	void RegenerateMontage(class UMontageGraph* Graph, class UMGNode_Montage* NewNode);
	void BakeMontageToNode(class UMontageGraph* OwnerGraph, class UMGNode_Montage* MontageNode);

	/**
	 * Re-bake only the given tracks, leaving the rest of the node's baked data alone.
	 *
	 * Each track is unbaked and re-baked in the node's own track order, not in the order they were
	 * handed in — bake order is part of the contract between tracks (sections and notifies are
	 * placed against the montage the sequences track produced) and a caller's set has no order.
	 *
	 * The set is widened to every track of the same class first, because a payload can be shared:
	 * several collision tracks accumulate into one bank, so re-baking one of them without the others
	 * would drop their sweeps.
	 *
	 * @return false if it had to widen to a full BakeMontageToNode — a structural track was named,
	 *         or the node had nothing baked yet.  The node is correctly baked either way.
	 */
	bool BakeTracks(class UMontageGraph* OwnerGraph, class UMGNode_Montage* MontageNode,
	                TArrayView<UDopeSheetTrackBase* const> Tracks);

	virtual UDopeSheetTrackBase* CreateNewTrack(UClass* Class) override;
	virtual void RemoveExistingTrack(UDopeSheetTrackBase* Track) override;
	virtual TArray<UDopeSheetTrackBase*>* GetMutableTracks() override { return &MontageTracks; }


	//~ Begin UEdGraphNode Interface
	virtual void AutowireNewNode(UEdGraphPin* FromPin) override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FText GetTooltipText() const override;
	virtual bool CanDuplicateNode() const override { return true; }
	virtual void ValidateNodeDuringCompilation(class FCompilerResultsLog& MessageLog) const override;
	virtual void OnRenameNode(const FString& NewName) override;
	virtual void PostPlacedNewNode() override;
	FLinearColor GetNodeTitleColor() const override;
	FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
	//~ End UEdGraphNode Interface
	
	virtual void PostInitProperties() override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PreEditUndo() override;

	/**
	 * Re-queue the bake an undo or redo invalidated.  A node is in every transaction that merely MOVED
	 * it, so only a change to what the bake reads -- the track list, the display name its payloads are
	 * named from, the node configs -- queues anything.
	 */
	virtual void PostEditUndo() override;

	static const FName DefaultSlotName;

protected:
	/** Node configs queue a Node-scope bake (PostEditChangeProperty); nothing else here is compiled. */
	virtual bool DoesEditAffectTopology(const FPropertyChangedEvent& PropertyChangedEvent) const override { return false; }

private:
	/** What PostEditUndo diffs against: the authored state as it stood before the undo in flight. */
	TArray<const UDopeSheetTrackBase*>      TracksBeforeUndo;
	FString                                 DisplayNameBeforeUndo;
	TArray<TInstancedStruct<FMGNodeConfig>> ConfigsBeforeUndo;
};
