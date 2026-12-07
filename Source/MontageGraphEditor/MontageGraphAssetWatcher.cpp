// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphAssetWatcher.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Animation/AnimSequence.h"
#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "MontageGraphEditorLog.h"
#include "Subsystems/ImportSubsystem.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/MontageGraphPayloadPackages.h"
#include "Misc/PackageName.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "MontageGraph/MontageGraph.h"
#include "Tracks/MontageTrack_Sequences.h"

#define LOCTEXT_NAMESPACE "MontageGraphAssetWatcher"

void FMontageGraphAssetWatcher::Register()
{
	if (!GEditor)
	{
		return;
	}

	if (UImportSubsystem* ImportSubsystem = GEditor->GetEditorSubsystem<UImportSubsystem>())
	{
		PostImportHandle = ImportSubsystem->OnAssetPostImport.AddRaw(this, &FMontageGraphAssetWatcher::OnAssetPostImport);
		ReimportHandle   = ImportSubsystem->OnAssetReimport.AddRaw(this, &FMontageGraphAssetWatcher::OnAssetReimport);
	}

	// Covers edits made inside the editor rather than through an importer — retargeting, a rate
	// scale, trimming a sequence in Persona.  Those never reach the import subsystem, and they
	// invalidate a baked montage exactly as much as a reimport does.
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(
		this, &FMontageGraphAssetWatcher::OnObjectPropertyChanged);

	// A renamed, moved or duplicated graph keeps naming the payload folder of the package it came from.
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	AssetRenamedHandle         = AssetRegistry.OnAssetRenamed().AddRaw(this, &FMontageGraphAssetWatcher::OnAssetRenamed);
	InMemoryAssetCreatedHandle = AssetRegistry.OnInMemoryAssetCreated().AddRaw(this, &FMontageGraphAssetWatcher::OnInMemoryAssetCreated);
}

void FMontageGraphAssetWatcher::Unregister()
{
	if (GEditor)
	{
		if (UImportSubsystem* ImportSubsystem = GEditor->GetEditorSubsystem<UImportSubsystem>())
		{
			ImportSubsystem->OnAssetPostImport.Remove(PostImportHandle);
			ImportSubsystem->OnAssetReimport.Remove(ReimportHandle);
		}
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);

	if (FModuleManager::Get().IsModuleLoaded("AssetRegistry"))
	{
		IAssetRegistry& AssetRegistry = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		AssetRegistry.OnAssetRenamed().Remove(AssetRenamedHandle);
		AssetRegistry.OnInMemoryAssetCreated().Remove(InMemoryAssetCreatedHandle);
	}
	AssetRenamedHandle.Reset();
	InMemoryAssetCreatedHandle.Reset();

	if (FlushTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FlushTickerHandle);
		FlushTickerHandle.Reset();
	}
	QueuedSequences.Reset();

	PostImportHandle.Reset();
	ReimportHandle.Reset();
	PropertyChangedHandle.Reset();
}

void FMontageGraphAssetWatcher::OnAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath)
{
	if (UMontageGraph* Graph = Cast<UMontageGraph>(AssetData.FastGetAsset(/*bLoad=*/false)))
	{
		RelocatePayloads(Graph, FPackageName::ObjectPathToPackageName(OldObjectPath));
	}
}

void FMontageGraphAssetWatcher::OnInMemoryAssetCreated(UObject* Object)
{
	// Fires for every asset the editor creates; only a graph that already has a compiled table (a
	// duplicate) can be pointing somewhere else.  A new graph's table is empty.
	if (UMontageGraph* Graph = Cast<UMontageGraph>(Object))
	{
		RelocatePayloads(Graph, FString());
	}
}

void FMontageGraphAssetWatcher::RelocatePayloads(UMontageGraph* Graph, const FString& OldPackageName)
{
	const FString Folder = FMontageGraphPayloadPackages::GetGeneratedFolder(Graph);
	UMontageEdGraph* EdGraph = Graph ? Cast<UMontageEdGraph>(Graph->EditorGraph) : nullptr;
	if (Folder.IsEmpty() || !EdGraph)
	{
		return;
	}

	TSet<FString> ForeignFolders;
	for (const FMGCompiledNode& Node : Graph->CompiledNodes)
	{
		const FString PackageName = Node.Montage.ToSoftObjectPath().GetLongPackageName();
		// The graph's own package is the pre-split in-graph layout, not another graph's folder.
		if (!PackageName.IsEmpty() && PackageName != Graph->GetOutermost()->GetName()
			&& !PackageName.StartsWith(Folder + TEXT("/")))
		{
			ForeignFolders.Add(FPackageName::GetLongPackagePath(PackageName));
		}
	}
	if (ForeignFolders.IsEmpty())
	{
		return;
	}

	// Scheduled, not run here: the rename and duplicate callbacks are the middle of an asset operation.
	// The drain bakes each node into the graph's own folder and repoints the compiled table at it.
	for (UEdGraphNode* Node : EdGraph->Nodes)
	{
		if (UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Node))
		{
			EdGraph->ScheduleRebuild(EMGRebuildScope::Node, MontageNode);
		}
	}
	Graph->MarkPackageDirty();

	const FString OldFolders = FString::Join(ForeignFolders.Array(), TEXT(", "));
	if (OldPackageName.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("[%s]: duplicated graph still pointed at the original's payloads in %s. Re-baking every node into "
			     "%s; save the graph and its payloads. The original keeps its own folder."),
			*GetNameSafe(Graph), *OldFolders, *Folder);
	}
	else
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("[%s]: renamed or moved from %s; its payloads are still in %s. Re-baking every node into %s. "
			     "Save the graph and its payloads, then delete the old folder if nothing else references it."),
			*GetNameSafe(Graph), *OldPackageName, *OldFolders, *Folder);
	}
}

void FMontageGraphAssetWatcher::OnAssetPostImport(UFactory* Factory, UObject* CreatedObject)
{
	QueueSequenceChange(CreatedObject);
}

void FMontageGraphAssetWatcher::OnAssetReimport(UObject* ReimportedObject)
{
	QueueSequenceChange(ReimportedObject);
}

void FMontageGraphAssetWatcher::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	// Interactive is every frame of a slider drag.  Only act on the committed value, or a designer
	// scrubbing a rate scale would trigger a graph re-bake per frame.
	if (Event.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	QueueSequenceChange(Object);
}

void FMontageGraphAssetWatcher::QueueSequenceChange(UObject* ChangedObject)
{
	// Only sequences an asset can reference: not a class default, not a transient working copy.
	UAnimSequence* Sequence = Cast<UAnimSequence>(ChangedObject);
	if (!Sequence || Sequence->HasAnyFlags(RF_ClassDefaultObject | RF_Transient)
		|| Sequence->GetOutermost() == GetTransientPackage())
	{
		return;
	}

	if (IsRunningCommandlet())
	{
		HandleSequenceChanged(Sequence);
		return;
	}

	QueuedSequences.Add(Sequence);
	if (!FlushTickerHandle.IsValid())
	{
		FlushTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FMontageGraphAssetWatcher::FlushQueuedSequences));
	}
}

bool FMontageGraphAssetWatcher::FlushQueuedSequences(float DeltaTime)
{
	FlushTickerHandle.Reset();

	const TSet<TWeakObjectPtr<UAnimSequence>> Sequences = MoveTemp(QueuedSequences);
	QueuedSequences.Reset();

	for (const TWeakObjectPtr<UAnimSequence>& Sequence : Sequences)
	{
		if (UAnimSequence* Resolved = Sequence.Get())
		{
			HandleSequenceChanged(Resolved);
		}
	}
	return false;
}

void FMontageGraphAssetWatcher::HandleSequenceChanged(UObject* ChangedObject)
{
	const UAnimSequence* Sequence = Cast<UAnimSequence>(ChangedObject);
	if (!Sequence)
	{
		return;
	}

	const int32 NodeCount = InvalidateGraphsReferencing(Sequence);
	if (NodeCount <= 0)
	{
		return;
	}

	const FText Message = FText::Format(
		LOCTEXT("GraphsInvalidated", "'{0}' changed: re-baked {1} montage graph node(s).\nSave the affected graphs to keep the change."),
		FText::FromString(Sequence->GetName()), FText::AsNumber(NodeCount));

	FNotificationInfo Info(Message);
	Info.ExpireDuration = 6.f;
	FSlateNotificationManager::Get().AddNotification(Info);
}

void FMontageGraphAssetWatcher::FindReferencingGraphs(const UAnimSequence* Sequence,
                                                      const bool bLoadClosedGraphs,
                                                      TArray<UMontageGraph*>& OutGraphs)
{
	const UPackage* SequencePackage = Sequence ? Sequence->GetOutermost() : nullptr;
	if (!SequencePackage)
	{
		return;
	}

	const IAssetRegistry& AssetRegistry =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();

	TArray<FName> Referencers;
	AssetRegistry.GetReferencers(SequencePackage->GetFName(), Referencers,
		UE::AssetRegistry::EDependencyCategory::Package);

	for (const FName& ReferencerPackage : Referencers)
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPackageName(ReferencerPackage, Assets);

		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetClassPath != UMontageGraph::StaticClass()->GetClassPathName())
			{
				continue;
			}

			// FastGetAsset first: a graph already in memory must not be loaded a second time, and a
			// graph that is NOT in memory should only be loaded when the caller asked for it.
			UMontageGraph* Graph = Cast<UMontageGraph>(Asset.FastGetAsset(/*bLoad=*/false));
			if (!Graph && bLoadClosedGraphs)
			{
				Graph = Cast<UMontageGraph>(Asset.GetAsset());
			}

			if (Graph)
			{
				OutGraphs.AddUnique(Graph);
			}
		}
	}
}

void FMontageGraphAssetWatcher::FindNodesUsingSequence(UMontageEdGraph* EdGraph, const UAnimSequence* Sequence,
                                                       TArray<UMGEdNode_Montage*>& OutNodes)
{
	if (!EdGraph)
	{
		return;
	}

	for (UEdGraphNode* Node : EdGraph->Nodes)
	{
		UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Node);
		if (!MontageNode)
		{
			continue;
		}

		// Only the sequences track carries anim references; everything else decorates the montage it
		// produces.  Checked per track rather than assuming index 0, because a node is free to carry
		// more than one and the mandatory-root assumption is exactly what made the old per-track
		// wiring miss things.
		bool bUses = false;
		for (const UDopeSheetTrackBase* Track : MontageNode->MontageTracks)
		{
			const UMontageTrack_Sequences* SeqTrack = Cast<UMontageTrack_Sequences>(Track);
			if (!SeqTrack)
			{
				continue;
			}

			for (const UDopeSheetTrackSegment* Raw : SeqTrack->Segments)
			{
				const UMontageTrackAnimSegment* Segment = Cast<UMontageTrackAnimSegment>(Raw);
				if (Segment && Segment->AnimSequence == Sequence)
				{
					bUses = true;
					break;
				}
			}

			if (bUses)
			{
				break;
			}
		}

		if (bUses)
		{
			OutNodes.Add(MontageNode);
		}
	}
}

int32 FMontageGraphAssetWatcher::InvalidateGraphsReferencing(const UAnimSequence* Sequence,
                                                             const bool bLoadClosedGraphs)
{
	if (!Sequence)
	{
		return 0;
	}

	TArray<UMontageGraph*> Graphs;
	FindReferencingGraphs(Sequence, bLoadClosedGraphs, Graphs);

	int32 TotalNodes = 0;

	for (UMontageGraph* Graph : Graphs)
	{
		UMontageEdGraph* EdGraph = Cast<UMontageEdGraph>(Graph->EditorGraph);
		if (!EdGraph)
		{
			// A graph package can reference a sequence without having an ed-graph — a cooked-style
			// asset, or one whose editor data was stripped.  Nothing to re-bake from.
			continue;
		}

		TArray<UMGEdNode_Montage*> Nodes;
		FindNodesUsingSequence(EdGraph, Sequence, Nodes);
		if (Nodes.IsEmpty())
		{
			continue;
		}

		for (UMGEdNode_Montage* Node : Nodes)
		{
			EdGraph->ScheduleRebuild(EMGRebuildScope::Node, Node);
		}

		// Run it now rather than wait out the debounce.  The debounce exists to collapse a stream of
		// interactive edits; a reimport is a single discrete event, and leaving it queued means a
		// commandlet (which never ticks the core ticker) would schedule work and then exit without
		// ever doing it.
		EdGraph->FlushPendingRebuilds();

		// Dirty, never saved -- see the class comment.
		Graph->MarkPackageDirty();

		TotalNodes += Nodes.Num();

		UE_LOG(LogMontageGraphEditor, Log,
			TEXT("[%s]: '%s' changed; re-baked %d node(s). The graph is dirty and needs saving."),
			*GetNameSafe(Graph), *Sequence->GetName(), Nodes.Num());
	}

	return TotalNodes;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Headless entry points
//
//  The reimport hooks above only fire inside an interactive editor, so without
//  these the whole incremental path would be unreachable from CI and from a
//  commandlet -- and untestable except by hand.  Both print through the log and
//  leave every graph dirty-but-unsaved, exactly as the interactive path does.
// ─────────────────────────────────────────────────────────────────────────────

static void MGInvalidateForSequence(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogMontageGraphEditor, Error,
			TEXT("Usage: MontageGraph.InvalidateForSequence <AnimSequenceObjectPath>"));
		return;
	}

	UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Args[0]);
	if (!Sequence)
	{
		UE_LOG(LogMontageGraphEditor, Error, TEXT("No AnimSequence at '%s'."), *Args[0]);
		return;
	}

	const int32 Nodes = FMontageGraphAssetWatcher::InvalidateGraphsReferencing(Sequence);
	UE_LOG(LogMontageGraphEditor, Display,
		TEXT("InvalidateForSequence '%s': re-baked %d node(s)."), *Args[0], Nodes);
}

static FAutoConsoleCommand MGInvalidateForSequenceCmd(
	TEXT("MontageGraph.InvalidateForSequence"),
	TEXT("Re-bake, in memory, every montage graph node built on the given AnimSequence. Marks the "
	     "graphs dirty and does NOT save them."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&MGInvalidateForSequence));

/**
 * Drive every node's tracks through the track-scoped re-bake path.
 *
 * The regression oracle for Phase C: a track-scoped re-bake has to produce byte-identical compiled
 * output to a full one.  If it does not, either a track's UnbakeFromNode is missing (so a payload
 * accumulates) or the same-class widening in BakeTracks is too narrow (so a shared payload loses a
 * contributor) -- both of which are silent at runtime and show up only as a diff here.
 */
static void MGRebakeTracks(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogMontageGraphEditor, Error, TEXT("Usage: MontageGraph.RebakeTracks <MontageGraphObjectPath> [TrackClassName]"));
		return;
	}

	// Optionally one kind of track only, by class name with or without its prefix (MontageTrack_CollisionCache):
	// a bake format change re-bakes what it changed and leaves every other payload as it is.
	const FString TrackClassFilter = Args.Num() > 1 ? Args[1] : FString();

	UMontageGraph* Graph = LoadObject<UMontageGraph>(nullptr, *Args[0]);
	UMontageEdGraph* EdGraph = Graph ? Cast<UMontageEdGraph>(Graph->EditorGraph) : nullptr;
	if (!EdGraph)
	{
		UE_LOG(LogMontageGraphEditor, Error, TEXT("No montage graph with an ed-graph at '%s'."), *Args[0]);
		return;
	}

	int32 NodeCount  = 0;
	int32 TrackCount = 0;

	for (UEdGraphNode* Node : EdGraph->Nodes)
	{
		UMGEdNode_Montage* MontageNode = Cast<UMGEdNode_Montage>(Node);
		if (!MontageNode || MontageNode->MontageTracks.IsEmpty())
		{
			continue;
		}

		// Every track EXCEPT the structural one: naming that would widen to a full node bake and
		// the test would prove nothing about the incremental path.
		bool bScheduledAny = false;
		for (UDopeSheetTrackBase* Track : MontageNode->MontageTracks)
		{
			if (!Track || Track->IsStructuralBake())
			{
				continue;
			}
			if (!TrackClassFilter.IsEmpty() && Track->GetClass()->GetName() != TrackClassFilter
				&& Track->GetClass()->GetPrefixCPP() + Track->GetClass()->GetName() != TrackClassFilter)
			{
				continue;
			}

			EdGraph->ScheduleRebuild(EMGRebuildScope::TrackPayload, MontageNode, Track);
			++TrackCount;
			bScheduledAny = true;
		}

		NodeCount += bScheduledAny ? 1 : 0;
	}

	EdGraph->FlushPendingRebuilds();

	UE_LOG(LogMontageGraphEditor, Display,
		TEXT("RebakeTracks '%s': %d track(s) across %d node(s) re-baked track-scoped."),
		*Args[0], TrackCount, NodeCount);
}

static FAutoConsoleCommand MGRebakeTracksCmd(
	TEXT("MontageGraph.RebakeTracks"),
	TEXT("Re-bake every non-structural track of every node in a montage graph through the "
	     "track-scoped path, or only the tracks of one class (a second argument, e.g. MontageTrack_CollisionCache). "
	     "The compiled table must come out identical to a full re-bake. Marks the graphs dirty and does NOT save them."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&MGRebakeTracks));

#undef LOCTEXT_NAMESPACE
