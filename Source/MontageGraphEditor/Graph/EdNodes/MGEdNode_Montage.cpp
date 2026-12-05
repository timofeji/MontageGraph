// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGEdNode_Montage.h"

#include "MontageGraphEditorLog.h"
#include "MontageGraphEditorStyle.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/MontageGraphDelegates.h"
#include "Tracks/MontageTrack_CollisionCache.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/MontageGraphPayloadPackages.h"
#include "Tracks/MontageTrack_GameplayEvent.h"
#include "Tracks/MontageTrack_Sequences.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "Animation/AnimMontage.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "MGEdNode_Montage"

const FName UMGEdNode_Montage::DefaultSlotName("DefaultSlot");

/**
 * End of every bake: announce it, then dirty the package the node's payloads live in.
 *
 * Only the sequences track used to dirty it, so a bake that touched just the collision bank, the
 * tracer arc or the notifies -- a collision-window drag, a track-scoped rebuild -- left the payload
 * package clean.  A clean package is never offered by Save All or the save-on-close prompt, so the
 * edit lived in memory, looked right in PIE, and never reached disk or a cook.
 *
 * Dirtied after the broadcast so it covers what the listeners wrote too (extension payloads).
 */
static void FinishNodeBake(UMontageGraph* OwnerGraph, UMGNode_Montage* MontageNode)
{
	FMontageGraphDelegates::OnNodeBaked.Broadcast(OwnerGraph, MontageNode);

	const UAnimMontage* Montage = MontageNode->BakedData.Montage.Get();
	if (Montage && OwnerGraph && Montage->GetOutermost() != OwnerGraph->GetOutermost())
	{
		Montage->MarkPackageDirty();
	}
}

UMGEdNode_Montage::UMGEdNode_Montage()
{
	bCanRenameNode = true;
	
}

FLinearColor UMGEdNode_Montage::GetNodeTitleColor() const
{
	return FLinearColor(FColor::FromHex(TEXT("#000E8ED6")));
}

FSlateIcon UMGEdNode_Montage::GetIconAndTint(FLinearColor& OutColor) const
{
	
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimMontage");
}

void UMGEdNode_Montage::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// NodeConfigs is authored on this node rather than produced by a track, so a change to it is
	// invisible to the dope sheet's per-track notifications — this is the only place it can be
	// picked up.  Everything else on the node goes through a track, so this node never asks for a
	// topology rebuild from the details panel (DoesEditAffectTopology).
	static const FName NodeConfigsName = GET_MEMBER_NAME_CHECKED(UMGEdNode_Montage, NodeConfigs);

	const FName Changed = PropertyChangedEvent.GetMemberPropertyName();
	if (Changed == NodeConfigsName)
	{
		MarkStale();
	}
}

void UMGEdNode_Montage::OnRenameNode(const FString& NewName)
{
	if (NewName == MontageDisplayName)
	{
		return;
	}

	// Modify BEFORE the write: it snapshots what an undo restores, and snapshotting afterwards
	// recorded the new name as the old one.
	Modify();
	MontageDisplayName = NewName;

	// Payloads are named from the display name, so a rename moves them into a new package -- a node
	// re-bake, which also carries the new title into the compiled record (PatchCompiledRecord).  It
	// used to queue nothing, so the node kept its old name at runtime until the graph was reopened.
	// Deliberately not Topology: that pass sweeps unclaimed generated packages off disk, and a typo in
	// a rename should not cost a file.  The old package goes with the next real topology change.
	MarkStale();
}

void UMGEdNode_Montage::PostPlacedNewNode()
{
	Super::PostPlacedNewNode();
	
	//*MontageNodes always have a sequence track by default*//
	MontageTracks.Add(NewObject<UMontageTrack_Sequences>(this));
}

void UMGEdNode_Montage::MarkStale()
{
	// Queue rather than bake: MarkStale is called from property setters, and baking inside one puts
	// a montage refill (and a tracer arc re-bake) on every keystroke of a spin box.  The graph's
	// queue collapses the burst.
	//
	// Typed outer rather than GetGraph(), which ensures on a node not currently parented to a graph --
	// where a node sits during the undo of its own deletion, which is exactly when an undo lands here.
	if (UMontageEdGraph* Graph = GetTypedOuter<UMontageEdGraph>())
	{
		Graph->ScheduleRebuild(EMGRebuildScope::Node, this);
	}
}

void UMGEdNode_Montage::NotifyTracksChanged(UDopeSheetTrackBase* AddedTrack)
{
	if (UMontageEdGraph* Graph = GetTypedOuter<UMontageEdGraph>())
	{
		if (AddedTrack)
		{
			Graph->ScheduleRebuild(EMGRebuildScope::TrackPayload, this, AddedTrack);
		}
		else
		{
			Graph->ScheduleRebuild(EMGRebuildScope::Node, this);
		}
	}

	MarkPackageDirty();
	OnTracksChanged.Broadcast();
}

void UMGEdNode_Montage::PostInitProperties()
{
	Super::PostInitProperties();

	// Authored data, and the owner of the track list: CreateNewTrack and RemoveExistingTrack Modify()
	// it, which records nothing unless this is set -- and not every path that makes a node set it.
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		SetFlags(RF_Transactional);
	}
}

void UMGEdNode_Montage::PreEditUndo()
{
	Super::PreEditUndo();

	TracksBeforeUndo.Reset(MontageTracks.Num());
	for (const UDopeSheetTrackBase* Track : MontageTracks)
	{
		TracksBeforeUndo.Add(Track);
	}
	DisplayNameBeforeUndo = MontageDisplayName;
	ConfigsBeforeUndo     = NodeConfigs;
}

void UMGEdNode_Montage::PostEditUndo()
{
	Super::PostEditUndo();

	bool bTracksChanged = TracksBeforeUndo.Num() != MontageTracks.Num();
	for (int32 Index = 0; !bTracksChanged && Index < MontageTracks.Num(); ++Index)
	{
		bTracksChanged = TracksBeforeUndo[Index] != MontageTracks[Index];
	}

	const bool bBakeInputsChanged = bTracksChanged
		|| DisplayNameBeforeUndo != MontageDisplayName
		|| ConfigsBeforeUndo != NodeConfigs;

	TracksBeforeUndo.Reset();
	DisplayNameBeforeUndo.Reset();
	ConfigsBeforeUndo.Reset();

	if (bTracksChanged)
	{
		// Also tells the dope sheet to re-read the track lists it is showing.
		NotifyTracksChanged();
	}
	else if (bBakeInputsChanged)
	{
		MarkStale();
	}
}

FString UMGEdNode_Montage::UpsertNodeConfigProperties(
	UScriptStruct* ConfigType, const TMap<FName, FString>& PropertyValues,
	const bool bRemoveInvalidConfigs)
{
	if (!ConfigType || !ConfigType->IsChildOf(FMGNodeConfig::StaticStruct()))
	{
		return FString::Printf(TEXT("%s is not an FMGNodeConfig struct."), *GetNameSafe(ConfigType));
	}

	TArray<TInstancedStruct<FMGNodeConfig>> UpdatedConfigs = NodeConfigs;
	if (bRemoveInvalidConfigs)
	{
		UpdatedConfigs.RemoveAll([](const TInstancedStruct<FMGNodeConfig>& Config)
		{
			return Config.GetScriptStruct() == nullptr;
		});
	}

	TInstancedStruct<FMGNodeConfig>* Target = UpdatedConfigs.FindByPredicate(
		[ConfigType](const TInstancedStruct<FMGNodeConfig>& Config)
		{
			return Config.GetScriptStruct() == ConfigType;
		});

	if (!Target)
	{
		Target = &UpdatedConfigs.AddDefaulted_GetRef();
		Target->InitializeAsScriptStruct(ConfigType);
	}

	for (const TPair<FName, FString>& Pair : PropertyValues)
	{
		FProperty* Property = ConfigType->FindPropertyByName(Pair.Key);
		if (!Property)
		{
			return FString::Printf(TEXT("%s has no property named %s."),
				*ConfigType->GetName(), *Pair.Key.ToString());
		}

		void* ValueAddress = Property->ContainerPtrToValuePtr<void>(Target->GetMutableMemory());
		if (!Property->ImportText_Direct(*Pair.Value, ValueAddress, nullptr, PPF_None))
		{
			return FString::Printf(TEXT("Could not import '%s' into %s.%s."),
				*Pair.Value, *ConfigType->GetName(), *Pair.Key.ToString());
		}
	}

	Modify();
	NodeConfigs = MoveTemp(UpdatedConfigs);
	MarkStale();
	MarkPackageDirty();
	return FString();
}

FString UMGEdNode_Montage::DescribeNodeConfigs() const
{
	FString Description;
	for (int32 Index = 0; Index < NodeConfigs.Num(); ++Index)
	{
		const TInstancedStruct<FMGNodeConfig>& Config = NodeConfigs[Index];
		const UScriptStruct* Type = Config.GetScriptStruct();
		if (!Type)
		{
			Description.Appendf(TEXT("[%d] <invalid>\n"), Index);
			continue;
		}

		FString Value;
		Type->ExportText(Value, Config.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
		Description.Appendf(TEXT("[%d] %s %s\n"), Index, *Type->GetPathName(), *Value);
	}
	return Description;
}

/**
 * Depth-first flatten of a track list, parents before their children.
 *
 * Bake order is a contract: the sequences track produces the montage that every other track writes
 * into, and a sub-track is authored as a refinement of its parent.  Preserving the authored order
 * here is what lets BakeTracks re-run a subset without changing the result.
 */
static void AppendTracksRecursive(UDopeSheetTrackBase* Track, TArray<UDopeSheetTrackBase*>& Out)
{
	if (!Track || Out.Contains(Track))
	{
		return;
	}

	Out.Add(Track);
	for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
	{
		AppendTracksRecursive(SubTrack, Out);
	}
}

static TArray<UDopeSheetTrackBase*> FlattenTracks(const TArray<UDopeSheetTrackBase*>& Roots)
{
	TArray<UDopeSheetTrackBase*> Flat;
	Flat.Reserve(Roots.Num());
	for (UDopeSheetTrackBase* Track : Roots)
	{
		AppendTracksRecursive(Track, Flat);
	}
	return Flat;
}

void UMGEdNode_Montage::BakeMontageToNode(UMontageGraph* OwnerGraph, UMGNode_Montage* MontageNode)
{
	if (!MontageNode)
	{
		return;
	}

	// Stamp identity before anything bakes.  CompileRuntimeTable also assigns (and de-duplicates)
	// NodeId, but that runs after every montage has been baked -- too late for the tracks, which
	// name their payload objects and would all fall back to the same name for an unnamed node.
	//
	// Seeded from the ed-node's NodeGuid rather than a fresh one so that it is DETERMINISTIC before
	// the graph has ever been saved: NodeGuid is already serialized, already unique per node, and
	// already re-guided on paste.  A fresh GUID here would give an unnamed node a different montage
	// name in every editor session until someone saved, orphaning the previous one each time.
	if (!MontageNode->NodeId.IsValid())
	{
		MontageNode->NodeId = NodeGuid.IsValid() ? NodeGuid : FGuid::NewGuid();
	}

	// Clear previous baked state so stale data from removed tracks never leaks through.
	MontageNode->BakedData = FMGBakedNodeData{};

	// Resolve where this node's payloads live BEFORE any track runs -- the sequences track needs it
	// to place the montage, and every other payload is outered to that montage.
	MontageNode->BakedData.PayloadOuter = ResolvePayloadOuter(OwnerGraph, MontageNode);

	// Each track owns its baking logic — adding a new track type requires only a new class
	// with a BakeToNode override; nothing here needs to change.
	//
	// Flattened to arbitrary depth.  This used to descend exactly one level, so a sub-track of a
	// sub-track was silently skipped — its segments showed on the dope sheet and produced nothing.
	for (UDopeSheetTrackBase* Track : FlattenTracks(MontageTracks))
	{
		Track->BakeToNode(MontageNode, MontageNode->BakedData, OwnerGraph, MontageDisplayName);
	}

	// Designer tuning is authored on this node rather than produced by a track, so it passes straight
	// through.  Carried into BakedData rather than read off the ed-node at compile time because the
	// compile pass walks runtime nodes and has no ed-node in hand.
	MontageNode->BakedData.NodeConfigs = NodeConfigs;

	// Post-processing the graph must not do itself gets its turn here, with every track's output on
	// the node and before anything reads it.  Listeners write into BakedData.ExtendedPayloads, which
	// both rebuild paths copy into the compiled table after this returns.
	//
	// Broadcast from BakeMontageToNode rather than from either caller because this is the single
	// point both RegenerateMontage (full graph rebuild) and RebuildSingleNode (in-place rebake) pass
	// through — hooking the callers instead would mean a listener that quietly misses one of them.
	FinishNodeBake(OwnerGraph, MontageNode);
}

/**
 * The base name a node's payload objects are derived from.
 *
 * Shared by the outer resolution and by the sequences track so the package and the asset inside it
 * cannot disagree about what a node is called.
 */
FString UMGEdNode_Montage::GetPayloadBaseName(const UMGNode_Montage* MontageNode) const
{
	if (!MontageDisplayName.IsEmpty())
	{
		return MontageDisplayName;
	}

	return MontageNode && MontageNode->NodeId.IsValid()
		? FString::Printf(TEXT("Node_%s"), *MontageNode->NodeId.ToString(EGuidFormats::Short))
		: TEXT("Node");
}

UObject* UMGEdNode_Montage::ResolvePayloadOuter(UMontageGraph* OwnerGraph, UMGNode_Montage* MontageNode) const
{
	if (!OwnerGraph)
	{
		return nullptr;
	}

	// Null when the graph is transient (a unit test), in which case the sequences track falls back to
	// the old in-graph layout and everything stays in memory.
	return FMontageGraphPayloadPackages::GetOrCreatePayloadPackage(
		OwnerGraph, GetPayloadBaseName(MontageNode));
}

bool UMGEdNode_Montage::BakeTracks(UMontageGraph* OwnerGraph, UMGNode_Montage* MontageNode,
                                   const TArrayView<UDopeSheetTrackBase* const> Tracks)
{
	if (!MontageNode)
	{
		return false;
	}

	// Not re-resolved from the graph but re-stated, because BakedData survives between bakes while
	// PayloadOuter is transient scaffolding -- it is null on the first partial bake after a reload.
	MontageNode->BakedData.PayloadOuter = ResolvePayloadOuter(OwnerGraph, MontageNode);

	const TArray<UDopeSheetTrackBase*> AllTracks = FlattenTracks(MontageTracks);

	// Widen to every track of the same class.
	//
	// A payload can be shared: a node's collision tracks all accumulate into ONE UCollisionTracerBank,
	// so unbaking for one of them empties the bank for all of them.  Re-baking the whole class is
	// what makes that safe, and it costs nothing on the common case of one track per class.
	TSet<const UClass*> Classes;
	for (UDopeSheetTrackBase* Track : Tracks)
	{
		if (Track)
		{
			Classes.Add(Track->GetClass());
		}
	}

	if (Classes.IsEmpty())
	{
		return false;
	}

	// Nothing baked yet, or the sequence chain itself changed: there is no montage to decorate, or
	// the one every other track wrote into is about to be replaced.  Either way the node has to go
	// through the full bake so no track's contribution is left applied to the wrong montage.
	const bool bNeedsFullBake =
		!MontageNode->BakedData.Montage ||
		AllTracks.ContainsByPredicate([&Classes](const UDopeSheetTrackBase* Track)
		{
			return Track->IsStructuralBake() && Classes.Contains(Track->GetClass());
		});

	if (bNeedsFullBake)
	{
		BakeMontageToNode(OwnerGraph, MontageNode);
		return false;
	}

	// Authored order, not the caller's: see AppendTracksRecursive.
	TArray<UDopeSheetTrackBase*> Selected = AllTracks.FilterByPredicate(
		[&Classes](const UDopeSheetTrackBase* Track) { return Classes.Contains(Track->GetClass()); });

	for (UDopeSheetTrackBase* Track : Selected)
	{
		Track->UnbakeFromNode(MontageNode, MontageNode->BakedData);
	}

	for (UDopeSheetTrackBase* Track : Selected)
	{
		Track->BakeToNode(MontageNode, MontageNode->BakedData, OwnerGraph, MontageDisplayName);
	}

	// Same broadcast the full bake makes, and it has to happen here too: extension listeners rebuild their
	// payloads from the baked collision and montage data, so a collision-window edit that skipped
	// this would move the sweep and leave extension data stale.
	FinishNodeBake(OwnerGraph, MontageNode);
	return true;
}

void UMGEdNode_Montage::RegenerateMontage(UMontageGraph* OwnerGraph, UMGNode_Montage* MontageNode)
{
	if (!MontageNode)
	{
		UE_LOG(LogMontageGraphEditorError, Error,
		       TEXT("Attempted to Regenerate MontageGraphEdNode with no RuntimeNode[%s]"), *GetNameSafe(this));
		return;
	}

	// A node with no tracks still bakes.  It used to return here, which skipped the BakedData wipe as
	// well as the bake and so left the node holding whatever it had last time — and now would also
	// drop its authored configs.  RebuildSingleNode always bakes; these two paths agree again.
	if (MontageTracks.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning,
		       TEXT("[%s]: node has no montage tracks; baking configs only, it will produce no montage."),
		       *GetNameSafe(this));
	}

	// BakedData is the whole output.  This used to also append to the graph's Montages and
	// CollisionTracers arrays, which is where the NodeID skew came from: a track-less node returned
	// before the append but after the ID assignment, shifting every later node onto the wrong montage
	// and bank.  CompileRuntimeTable now reads BakedData directly, and nothing returns early.
	BakeMontageToNode(OwnerGraph, MontageNode);
}

UDopeSheetTrackBase* UMGEdNode_Montage::CreateNewTrack(UClass* Class)
{
	if (!Class || !Class->IsChildOf(UDopeSheetTrackBase::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	// Its own undo step, or part of the caller's when one is already open.  This used to open none and
	// Modify() nothing, so adding a track could not be undone -- and it queued no bake either, which
	// is why a new collision track produced no collision data until the graph was reopened.
	const FScopedTransaction Transaction(LOCTEXT("AddMontageTrack", "Add Montage Track"), !GIsTransacting);
	Modify();

	UDopeSheetTrackBase* Track = NewObject<UDopeSheetTrackBase>(this, Class);
	MontageTracks.Add(Track);

	NotifyTracksChanged(Track);
	return Track;
}

void UMGEdNode_Montage::RemoveExistingTrack(UDopeSheetTrackBase* Track)
{
	if (!Track || !MontageTracks.Contains(Track))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveMontageTrack", "Remove Montage Track"), !GIsTransacting);
	Modify();
	MontageTracks.Remove(Track);

	// Whole node: the removed track's output is still baked into the montage and its banks.
	NotifyTracksChanged();
}

void UMGEdNode_Montage::AutowireNewNode(UEdGraphPin* FromPin)
{
	Super::AutowireNewNode(FromPin);

	if (FromPin)
	{
		if (GetSchema()->TryCreateConnection(FromPin, GetInputPin()))
		{
			FromPin->GetOwningNode()->NodeConnectionListChanged();
		}
	}
}

FText UMGEdNode_Montage::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return MontageDisplayName.IsEmpty() ? LOCTEXT("MontageNodeTitle", "MontageNode") : FText::FromString(MontageDisplayName);
}

FText UMGEdNode_Montage::GetTooltipText() const
{
	return GetNodeTitle(ENodeTitleType::Type::FullTitle);
}

void UMGEdNode_Montage::ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const
{
	Super::ValidateNodeDuringCompilation(MessageLog);
}
#undef LOCTEXT_NAMESPACE
