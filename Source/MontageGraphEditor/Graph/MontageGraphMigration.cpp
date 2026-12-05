// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Animation/AnimMontage.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraphPayloadPackages.h"
#include "MontageEdGraph.h"
#include "UObject/Package.h"

// ─────────────────────────────────────────────────────────────────────────────
//  Payload package migration
//
//  Moves a graph's baked montages out of the graph package and into one
//  generated package per node, then re-emits the compiled table pointing at
//  them softly.
//
//  The move itself is a consequence of re-baking, not a separate operation:
//  UMGEdNode_Montage::BakeMontageToNode now resolves a per-node package as the
//  payload outer, and RebuildRuntimeGraph's orphan sweep clears RF_Standalone
//  from whatever is left inside the graph.  So "migrate" is "re-bake and save",
//  and the interesting part is entirely in the checking around it.
//
//  Two console commands rather than one, because this rewrites content:
//    MontageGraph.MigrateCheck   reports what would happen, writes nothing
//    MontageGraph.Migrate        does it, and saves
// ─────────────────────────────────────────────────────────────────────────────

namespace
{

struct FMigrationReport
{
	FString GraphName;
	FString GeneratedFolder;

	int32 NumNodes            = 0;
	int32 NumAlreadyMigrated  = 0;
	int32 NumToMigrate        = 0;
	int32 NumBranches         = 0;
	int32 NumBranchAssets     = 0;

	/** Montages still living inside the graph package. These are what the migration moves out. */
	TArray<FString> InGraphMontages;

	/** Display names claimed by more than one node — each one collapses two nodes onto one package. */
	TArray<FString> DuplicateNames;

	/** Nodes with no display name, whose payload is named from a GUID that is unstable until saved. */
	TArray<FString> GuidNamedNodes;

	/** Set when the graph's own .uasset is read-only on disk, which makes a save silently fail. */
	bool bGraphReadOnly = false;
};

/** True when a graph's file cannot be written. Checked explicitly — a save API just returns false. */
bool IsPackageReadOnly(const UPackage* Package)
{
	if (!Package)
	{
		return false;
	}

	FString Filename;
	if (!FPackageName::DoesPackageExist(Package->GetName(), &Filename))
	{
		// Never saved, so nothing to be read-only yet.
		return false;
	}

	return IFileManager::Get().IsReadOnly(*Filename);
}

void BuildReport(UMontageGraph* Graph, FMigrationReport& Out)
{
	Out.GraphName       = Graph->GetPathName();
	Out.GeneratedFolder = FMontageGraphPayloadPackages::GetGeneratedFolder(Graph);
	Out.bGraphReadOnly  = IsPackageReadOnly(Graph->GetOutermost());

	Out.NumNodes        = Graph->CompiledNodes.Num();
	Out.NumBranches     = Graph->Branches.Num();
	Out.NumBranchAssets = Graph->BranchAssets.Num();

	const FString GraphPackage = Graph->GetOutermost()->GetName();

	TMap<FString, int32> NameCounts;

	for (const FMGCompiledNode& Node : Graph->CompiledNodes)
	{
		if (Node.Montage.IsNull())
		{
			continue;
		}

		const FString PayloadPackage = Node.Montage.ToSoftObjectPath().GetLongPackageName();

		// Counted by full OBJECT path, not by package.  Before migration every montage is an inner
		// object of the one graph package, so counting packages reports all 27 as sharing one and
		// buries the handful that genuinely collide.  After migration the two are equivalent.
		++NameCounts.FindOrAdd(Node.Montage.ToSoftObjectPath().ToString());

		// A payload whose package IS the graph's package has not been split out yet.
		if (PayloadPackage == GraphPackage)
		{
			++Out.NumToMigrate;
		}
		else
		{
			++Out.NumAlreadyMigrated;
		}
	}

	for (const TPair<FString, int32>& Pair : NameCounts)
	{
		if (Pair.Value > 1)
		{
			Out.DuplicateNames.Add(FString::Printf(TEXT("%s (x%d)"), *Pair.Key, Pair.Value));
		}
	}

	// Nodes whose payload name is derived from a GUID rather than a display name.
	//
	// Worth its own report at migration time: the GUID only becomes stable once the graph is SAVED,
	// so migrating a graph with unnamed nodes writes package names that can change on the next
	// session and strand what was just written.  Giving the node a display name is the fix.
	for (const FMGCompiledNode& Node : Graph->CompiledNodes)
	{
		if (Node.Montage.IsNull())
		{
			continue;
		}

		// The LEAF name. GetAssetName() returns the top-level asset, which before the split is the
		// graph itself -- so it would never contain the marker and this check would never fire.
		const FSoftObjectPath Path    = Node.Montage.ToSoftObjectPath();
		const FString         SubPath = Path.GetSubPathString();
		const FString         Leaf    = SubPath.IsEmpty() ? Path.GetAssetName() : SubPath;

		// UMontageTrack_Sequences falls back to "Node_<short guid>" when a node has no display name.
		// StartsWith, not Contains: a node legitimately DISPLAY-named "MontageNode" produces
		// "MontageNode_MotionMontage", which contains the marker and is not a fallback at all.
		if (Leaf.StartsWith(TEXT("Node_")))
		{
			Out.GuidNamedNodes.Add(FString::Printf(TEXT("'%s' -> %s"), *Node.DebugName.ToString(), *Leaf));
		}
	}

	// Everything of the montage kind still parented to the graph, migrated or not — after a
	// successful migration this should be empty, and anything left in it is a montage the compiled
	// table no longer names.
	ForEachObjectWithOuter(Graph, [&Out](UObject* Obj)
	{
		if (Obj->IsA(UAnimMontage::StaticClass()))
		{
			Out.InGraphMontages.Add(Obj->GetName());
		}
		return true;
	}, EGetObjectsFlags::IncludeNestedObjects);
}

void LogReport(const FMigrationReport& Report, const TCHAR* Prefix)
{
	UE_LOG(LogMontageGraphEditor, Display,
		TEXT("%s '%s': %d node(s) — %d already in their own package, %d still inside the graph. "
		     "%d branch(es), %d branch asset(s). Generated folder: %s"),
		Prefix, *Report.GraphName, Report.NumNodes,
		Report.NumAlreadyMigrated, Report.NumToMigrate,
		Report.NumBranches, Report.NumBranchAssets,
		Report.GeneratedFolder.IsEmpty() ? TEXT("<none — transient graph>") : *Report.GeneratedFolder);

	if (!Report.InGraphMontages.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Display,
			TEXT("%s '%s': %d montage(s) still parented to the graph package: %s"),
			Prefix, *Report.GraphName, Report.InGraphMontages.Num(),
			*FString::Join(Report.InGraphMontages, TEXT(", ")));
	}

	// Reported here as well as by the bake, because at migration time it becomes a naming decision
	// that goes to disk: two nodes sharing a display name share ONE generated package, and renaming
	// them afterwards leaves the old package behind as an orphan.
	if (!Report.DuplicateNames.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("%s '%s': %d payload package(s) are claimed by more than one node — rename those nodes "
			     "BEFORE migrating, or the shared name is what goes to disk: %s"),
			Prefix, *Report.GraphName, Report.DuplicateNames.Num(),
			*FString::Join(Report.DuplicateNames, TEXT(", ")));
	}

	if (!Report.GuidNamedNodes.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("%s '%s': %d node(s) have no display name, so their payload package is named from a GUID "
			     "that is only stable once the graph has been SAVED. Name them before migrating or the "
			     "package written now can be orphaned by the next session: %s"),
			Prefix, *Report.GraphName, Report.GuidNamedNodes.Num(),
			*FString::Join(Report.GuidNamedNodes, TEXT(", ")));
	}

	if (Report.bGraphReadOnly)
	{
		UE_LOG(LogMontageGraphEditor, Error,
			TEXT("%s '%s': the graph's .uasset is READ-ONLY on disk. Every save API will return false "
			     "with no error. Check it out of source control (or attrib -R) before migrating."),
			Prefix, *Report.GraphName);
	}
}

/** Every UMontageGraph in the project, loaded, optionally filtered by a path substring. */
void CollectGraphs(const FString& Filter, TArray<UMontageGraph*>& Out)
{
	IAssetRegistry& AssetRegistry =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetRegistry.WaitForCompletion();

	TArray<FAssetData> GraphAssets;
	AssetRegistry.GetAssetsByClass(UMontageGraph::StaticClass()->GetClassPathName(), GraphAssets);

	for (const FAssetData& AssetData : GraphAssets)
	{
		if (!Filter.IsEmpty() && !AssetData.GetObjectPathString().Contains(Filter))
		{
			continue;
		}

		if (UMontageGraph* Graph = Cast<UMontageGraph>(AssetData.GetAsset()))
		{
			Out.Add(Graph);
		}
	}
}

void MigrateGraphs(const TArray<FString>& Args, const bool bDryRun)
{
	const FString Filter = Args.Num() > 0 ? Args[0] : FString();

	TArray<UMontageGraph*> Graphs;
	CollectGraphs(Filter, Graphs);

	if (Graphs.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Warning,
			TEXT("MontageGraph migration: no UMontageGraph assets matched '%s'."), *Filter);
		return;
	}

	TArray<UPackage*> PackagesToSave;
	int32 NumMigrated = 0;
	int32 NumSkipped  = 0;

	for (UMontageGraph* Graph : Graphs)
	{
		FMigrationReport Before;
		BuildReport(Graph, Before);
		LogReport(Before, TEXT("[before]"));

		UMontageEdGraph* EdGraph = Cast<UMontageEdGraph>(Graph->EditorGraph);
		if (!EdGraph)
		{
			UE_LOG(LogMontageGraphEditor, Warning,
				TEXT("MontageGraph migration: '%s' has no editor graph and cannot be re-baked; skipping."),
				*Graph->GetName());
			++NumSkipped;
			continue;
		}

		if (bDryRun)
		{
			continue;
		}

		if (Before.bGraphReadOnly)
		{
			// Refused rather than attempted: a re-bake that cannot be saved leaves the in-memory graph
			// pointing at packages that exist only in memory, which is a worse state than not having
			// started.
			UE_LOG(LogMontageGraphEditor, Error,
				TEXT("MontageGraph migration: refusing to migrate read-only '%s'."), *Graph->GetName());
			++NumSkipped;
			continue;
		}

		// The whole migration.  BakeMontageToNode resolves a per-node generated package as the payload
		// outer, so a full re-bake writes the montages into their own packages; the compiled table
		// records them as soft paths; the orphan sweep releases whatever is left inside the graph; and
		// CompileBranches emits the branch spans.
		EdGraph->RebuildRuntimeGraph();

		FMigrationReport After;
		BuildReport(Graph, After);
		LogReport(After, TEXT("[after]"));

		if (After.NumToMigrate > 0)
		{
			UE_LOG(LogMontageGraphEditor, Error,
				TEXT("MontageGraph migration: '%s' still has %d node(s) pointing inside the graph package "
				     "after a re-bake. NOT saving it."),
				*Graph->GetName(), After.NumToMigrate);
			++NumSkipped;
			continue;
		}

		Graph->MarkPackageDirty();
		PackagesToSave.AddUnique(Graph->GetOutermost());

		// The generated packages themselves.  Collected from the compiled table rather than from the
		// content browser so that exactly the packages this graph now claims are saved.
		for (const FMGCompiledNode& Node : Graph->CompiledNodes)
		{
			if (Node.Montage.IsNull())
			{
				continue;
			}

			if (const UAnimMontage* Montage = Node.Montage.Get())
			{
				PackagesToSave.AddUnique(Montage->GetOutermost());
			}
		}

		++NumMigrated;
	}

	if (bDryRun)
	{
		UE_LOG(LogMontageGraphEditor, Display,
			TEXT("MontageGraph migration (CHECK ONLY): %d graph(s) inspected, nothing written. "
			     "Run MontageGraph.Migrate to apply."),
			Graphs.Num());
		return;
	}

	if (PackagesToSave.IsEmpty())
	{
		UE_LOG(LogMontageGraphEditor, Display,
			TEXT("MontageGraph migration: %d migrated, %d skipped, nothing to save."),
			NumMigrated, NumSkipped);
		return;
	}

	// bCheckDirty false: the generated packages were just created and a freshly created package is
	// not always flagged dirty.  bPromptToSave false so this works from a commandlet.
	const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, /*bOnlyDirty=*/false);

	UE_LOG(LogMontageGraphEditor, Display,
		TEXT("MontageGraph migration: %d graph(s) migrated, %d skipped, %d package(s) %s."),
		NumMigrated, NumSkipped, PackagesToSave.Num(),
		bSaved ? TEXT("saved") : TEXT("FAILED TO SAVE — check source control and read-only flags"));
}

} // namespace

static FAutoConsoleCommand GMontageGraphMigrateCheckCmd(
	TEXT("MontageGraph.MigrateCheck"),
	TEXT("Report what payload-package migration would do to every montage graph. Writes nothing. "
	     "Usage: MontageGraph.MigrateCheck [AssetPathSubstring]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(
		[](const TArray<FString>& Args) { MigrateGraphs(Args, /*bDryRun=*/true); }));

static FAutoConsoleCommand GMontageGraphMigrateCmd(
	TEXT("MontageGraph.Migrate"),
	TEXT("Re-bake every montage graph so its payloads live in per-node generated packages, then SAVE. "
	     "Run MontageGraph.MigrateCheck first. Usage: MontageGraph.Migrate [AssetPathSubstring]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(
		[](const TArray<FString>& Args) { MigrateGraphs(Args, /*bDryRun=*/false); }));
