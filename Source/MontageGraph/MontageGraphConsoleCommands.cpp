// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
// The montage graph's diagnostic console commands: montagegraph.dump, .branches, .validate and .bodies.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "MontageGraph.h"
#include "MontageGraphCompiled.h"
#include "MontageGraphGlobals.h"
#include "MontageGraphModule.h"
#include "MontageGraphTypes.h"
#include "Collision/MGCollisionBody.h"
#include "Collision/MGCollisionBodyProvider.h"
#include "Collision/MotionCollisionBank.h"
#include "Animation/AnimMontage.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

// ─────────────────────────────────────────────────────────────────────────────
//  montagegraph.dump
//
//  Prints the compiled table for a graph asset.  Deterministic across bakes of
//  an unchanged graph, so two dumps can be diffed to prove a refactor changed
//  no data.  With no argument, dumps every loaded graph.
// ─────────────────────────────────────────────────────────────────────────────

static FAutoConsoleCommand GMontageGraphDumpCommand(
	TEXT("montagegraph.dump"),
	TEXT("Dump a MontageGraph's compiled node/edge table. Usage: montagegraph.dump [AssetPathOrNameSubstring]"),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		const FString Filter = Args.Num() > 0 ? Args[0] : FString();
		int32 NumDumped = 0;

		for (TObjectIterator<UMontageGraph> It; It; ++It)
		{
			UMontageGraph* Graph = *It;
			if (!Graph || Graph->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}

			if (!Filter.IsEmpty() && !Graph->GetPathName().Contains(Filter))
			{
				continue;
			}

			UE_LOG(LogMontageGraph, Display, TEXT("%s\n%s"),
				*Graph->GetPathName(), *Graph->DescribeCompiledTable());
			++NumDumped;
		}

		if (NumDumped == 0)
		{
			UE_LOG(LogMontageGraph, Warning, TEXT("montagegraph.dump: no loaded MontageGraph matched '%s'"), *Filter);
		}
	}));


// ─────────────────────────────────────────────────────────────────────────────
//  montagegraph.branches
//
//  The residency counterpart to montagegraph.dump.  Answers the only two
//  questions branch streaming can go wrong in: is the branch I expect held, and
//  is something holding a branch it should have let go of.
// ─────────────────────────────────────────────────────────────────────────────

static FAutoConsoleCommand GMontageGraphBranchesCommand(
	TEXT("montagegraph.branches"),
	TEXT("Dump montage graph branch residency and the globals' ref-counts. "
	     "Usage: montagegraph.branches [AssetPathOrNameSubstring]"),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		const FString Filter = Args.Num() > 0 ? Args[0] : FString();

		// Globals first: it is the authority on what is actually held, and a graph can be resident
		// without anything having claimed a branch of it.
		if (IMontageGraphModule::IsAvailable() && IMontageGraphModule::Get().IsMontageGraphGlobalsAvailable())
		{
			UE_LOG(LogMontageGraph, Display, TEXT("%s"), *UMontageGraphGlobals::Get().DescribeState());
		}
		else
		{
			UE_LOG(LogMontageGraph, Display, TEXT("MontageGraphGlobals has not been created yet."));
		}

		for (TObjectIterator<UMontageGraph> It; It; ++It)
		{
			UMontageGraph* Graph = *It;
			if (!Graph || Graph->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}

			if (!Filter.IsEmpty() && !Graph->GetPathName().Contains(Filter))
			{
				continue;
			}

			UE_LOG(LogMontageGraph, Display, TEXT("%s\n%s"),
				*Graph->GetPathName(), *Graph->DescribeBranches());
		}
	}));


// ─────────────────────────────────────────────────────────────────────────────
//  montagegraph.validate
//
//  Proves every branch's payloads survive the way a cooked build holds them:
//  request the branch exactly as a pawn does, finish the load, run a full GC
//  (a cooked game runs one before it drops every loading screen), then look
//  each payload up WITHOUT loading it.
//
//  The GC is the point.  In the editor RF_Standalone and the authoring nodes'
//  hard references keep every payload alive, so nothing PIE does can show a
//  payload no branch holds.  This can, in any build with a console.  It
//  collects garbage: a diagnostic, not something to run mid-match.
// ─────────────────────────────────────────────────────────────────────────────

namespace MontageGraphValidation
{
	struct FReport
	{
		int32 NumErrors       = 0;
		int32 NumNodesChecked = 0;

		void Error(const UMontageGraph* Graph, const FString& Message)
		{
			++NumErrors;
			UE_LOG(LogMontageGraph, Error, TEXT("montagegraph.validate '%s': %s"), *GetNameSafe(Graph), *Message);
		}

		/** Works as it is, but is worth fixing: not counted as an error. */
		void Warning(const UMontageGraph* Graph, const FString& Message)
		{
			UE_LOG(LogMontageGraph, Warning, TEXT("montagegraph.validate '%s': %s"), *GetNameSafe(Graph), *Message);
		}
	};

	static void CheckMontage(const UMontageGraph* Graph, const FMGCompiledNode& Node, const UAnimMontage& Montage,
	                         FReport& Report)
	{
		if (Montage.GetPlayLength() <= SMALL_NUMBER)
		{
			Report.Error(Graph, FString::Printf(TEXT("node '%s': montage '%s' has no length."),
				*Node.DebugName.ToString(), *Montage.GetName()));
		}

		int32 NumSegments = 0;
		for (const FSlotAnimationTrack& Slot : Montage.SlotAnimTracks)
		{
			for (const FAnimSegment& Segment : Slot.AnimTrack.AnimSegments)
			{
				++NumSegments;
				if (!Segment.GetAnimReference())
				{
					Report.Error(Graph, FString::Printf(TEXT("node '%s': montage '%s' slot '%s' has a segment with no animation."),
						*Node.DebugName.ToString(), *Montage.GetName(), *Slot.SlotName.ToString()));
				}
			}
		}

		if (NumSegments == 0)
		{
			Report.Error(Graph, FString::Printf(TEXT("node '%s': montage '%s' has no animation segments and plays nothing."),
				*Node.DebugName.ToString(), *Montage.GetName()));
		}
	}

	static void CheckTracerBank(const UMontageGraph* Graph, const FMGCompiledNode& Node, const UCollisionTracerBank& Bank,
	                            const UAnimMontage* Montage, FReport& Report)
	{
		const FString NodeName = Node.DebugName.ToString();

		if (Montage && Bank.GetOuter() != Montage)
		{
			Report.Error(Graph, FString::Printf(TEXT("node '%s': tracer bank '%s' is not outered to montage '%s'."),
				*NodeName, *Bank.GetPathName(), *Montage->GetName()));
		}

		if (Bank.Segments.IsEmpty())
		{
			Report.Error(Graph, FString::Printf(TEXT("node '%s': tracer bank '%s' has no collision windows."),
				*NodeName, *Bank.GetName()));
		}

		for (const FCollisionSweepSegment& Seg : Bank.Segments)
		{
			if (Seg.SampleCount < 2 || Seg.SampleOffset < 0
				|| Seg.SampleOffset + Seg.SampleCount > Bank.Samples.Num())
			{
				Report.Error(Graph, FString::Printf(
					TEXT("node '%s': tracer bank '%s' window [%.3fs..%.3fs] addresses samples %d+%d of %d."),
					*NodeName, *Bank.GetName(), Seg.StartTime, Seg.EndTime,
					Seg.SampleOffset, Seg.SampleCount, Bank.Samples.Num()));
			}
		}

		// The version alone: an empty bank was reported above.
		if (Bank.BankVersion < UCollisionTracerBank::OldestSweepableBankVersion
			|| Bank.BankVersion > UCollisionTracerBank::CurrentBankVersion)
		{
			Report.Error(Graph, FString::Printf(TEXT("node '%s': tracer bank '%s' was baked at version %d, code expects %d."),
				*NodeName, *Bank.GetName(), Bank.BankVersion, UCollisionTracerBank::CurrentBankVersion));
		}
		else if (Bank.IsStale())
		{
			Report.Warning(Graph, FString::Printf(TEXT("node '%s': tracer bank '%s' was baked at version %d without the aim chain; "
				"re-bake for version %d."), *NodeName, *Bank.GetName(), Bank.BankVersion, UCollisionTracerBank::CurrentBankVersion));
		}
	}

	static void ValidateGraph(UMontageGraph* Graph, const bool bCollectGarbage, FReport& Report)
	{
		UMontageGraphGlobals& Globals = UMontageGraphGlobals::Get();

		TArray<FGameplayTag> EntryTags;
		Graph->Branches.GetKeys(EntryTags);
		EntryTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

		// Coverage.  A node no branch reaches is never requested, so it can only ever play through the
		// blocking-load fallback -- which Shipping does not have.
		TBitArray<> InBranch(false, Graph->CompiledNodes.Num());
		for (const FGameplayTag& Tag : EntryTags)
		{
			for (const int32 Index : Graph->GetBranchNodes(Tag))
			{
				if (InBranch.IsValidIndex(Index))
				{
					InBranch[Index] = true;
				}
			}
		}

		for (int32 Index = 0; Index < Graph->CompiledNodes.Num(); ++Index)
		{
			if (!InBranch[Index] && !Graph->CompiledNodes[Index].Montage.IsNull())
			{
				Report.Error(Graph, FString::Printf(TEXT("node #%d '%s' has a montage but no branch reaches it."),
					Index, *Graph->CompiledNodes[Index].DebugName.ToString()));
			}
		}

		for (const FGameplayTag& Tag : EntryTags)
		{
			FMGBranchHandle Handle = Globals.RequestBranch(Graph, Tag);
			FlushAsyncLoading();

			if (bCollectGarbage)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /*bPurgeObjectsOnFullPurge=*/true);
			}

			const FString When = FString::Printf(TEXT("after branch %s loaded%s"),
				*Tag.ToString(), bCollectGarbage ? TEXT(" and GC ran") : TEXT(""));

			for (const int32 Index : Graph->GetBranchNodes(Tag))
			{
				if (!Graph->CompiledNodes.IsValidIndex(Index) || Graph->CompiledNodes[Index].Kind != EMGNodeKind::Montage)
				{
					continue;
				}

				const FMGCompiledNode& Node = Graph->CompiledNodes[Index];
				++Report.NumNodesChecked;

				// ResolveObject, never a load: the question is what the branch is actually holding.
				auto Resident = [&](const TCHAR* What, const FSoftObjectPath& Path) -> UObject*
				{
					UObject* Object = Path.ResolveObject();
					if (!Object)
					{
						// Whether a blocking load brings it back decides what a missed pin costs in a real
						// build: a hitch through MontageGraph.BlockingLoadOnMiss, or a node that never sweeps
						// again for as long as its montage's package stays loaded.
						const bool bRecovers = Path.TryLoad() != nullptr;
						Report.Error(Graph, FString::Printf(TEXT("node '%s': %s '%s' is not in memory %s; a blocking load %s."),
							*Node.DebugName.ToString(), What, *Path.ToString(), *When,
							bRecovers ? TEXT("brings it back") : TEXT("does NOT bring it back")));
					}
					return Object;
				};

				const UAnimMontage* Montage = nullptr;
				if (Node.Montage.IsNull())
				{
					Report.Error(Graph, FString::Printf(TEXT("node '%s' is a montage node with no montage."),
						*Node.DebugName.ToString()));
				}
				else
				{
					Montage = Cast<UAnimMontage>(Resident(TEXT("montage"), Node.Montage.ToSoftObjectPath()));
					if (Montage)
					{
						CheckMontage(Graph, Node, *Montage, Report);
					}
				}

				if (!Node.TracerBank.IsNull())
				{
					if (const UCollisionTracerBank* Bank =
						Cast<UCollisionTracerBank>(Resident(TEXT("tracer bank"), Node.TracerBank.ToSoftObjectPath())))
					{
						CheckTracerBank(Graph, Node, *Bank, Montage, Report);
					}
				}

				if (!Node.EffectBank.IsNull())
				{
					Resident(TEXT("effect bank"), Node.EffectBank.ToSoftObjectPath());
				}

				for (const TPair<FName, TSoftObjectPtr<UObject>>& Payload : Node.ExtendedPayloads)
				{
					if (!Payload.Value.IsNull())
					{
						Resident(*FString::Printf(TEXT("extended payload '%s'"), *Payload.Key.ToString()),
							Payload.Value.ToSoftObjectPath());
					}
				}
			}

			Globals.ReleaseBranch(Handle);
		}
	}
}

static FAutoConsoleCommand GMontageGraphValidateCommand(
	TEXT("montagegraph.validate"),
	TEXT("Load every MontageGraph and prove each branch's payloads are still in memory after a branch request ")
	TEXT("and a full GC. Collects garbage: diagnostic only. Usage: montagegraph.validate [AssetPathSubstring] [nogc]"),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		FString Filter;
		bool bCollectGarbage = true;
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("nogc"), ESearchCase::IgnoreCase))
			{
				bCollectGarbage = false;
			}
			else
			{
				Filter = Arg;
			}
		}

		TArray<FSoftObjectPath> GraphPaths;
		{
			TArray<FAssetData> GraphAssets;
			IAssetRegistry::GetChecked().GetAssetsByClass(UMontageGraph::StaticClass()->GetClassPathName(), GraphAssets);
			for (const FAssetData& AssetData : GraphAssets)
			{
				if (Filter.IsEmpty() || AssetData.GetObjectPathString().Contains(Filter))
				{
					GraphPaths.Add(AssetData.GetSoftObjectPath());
				}
			}
		}

		// A cooked registry can filter out assets it considers uninteresting, so a full object path is
		// always accepted even when the registry does not list it.
		if (GraphPaths.IsEmpty() && Filter.StartsWith(TEXT("/")))
		{
			GraphPaths.Add(FSoftObjectPath(Filter));
		}

		MontageGraphValidation::FReport Report;
		int32 NumGraphs = 0;

		for (const FSoftObjectPath& Path : GraphPaths)
		{
			// Strong for the duration: the collections below must not take the graph itself.
			const TStrongObjectPtr<UMontageGraph> Graph(Cast<UMontageGraph>(Path.TryLoad()));
			if (!Graph.IsValid())
			{
				Report.Error(nullptr, FString::Printf(TEXT("'%s' did not load."), *Path.ToString()));
				continue;
			}

			++NumGraphs;
			MontageGraphValidation::ValidateGraph(Graph.Get(), bCollectGarbage, Report);
		}

		UE_LOG(LogMontageGraph, Display,
			TEXT("montagegraph.validate: %s -- %d graph(s), %d montage node(s) checked, %d error(s)%s."),
			(Report.NumErrors == 0 && NumGraphs > 0) ? TEXT("PASS") : TEXT("FAIL"),
			NumGraphs, Report.NumNodesChecked, Report.NumErrors,
			bCollectGarbage ? TEXT("") : TEXT(" (GC skipped)"));
	}));


// ─────────────────────────────────────────────────────────────────────────────
//  montagegraph.bodies
//
//  "With this in hand, what does every collision window actually sweep?"
//  Resolves each window of each matching graph against a body provider (a
//  weapon archetype, say) by the same rule the sweep uses, and reports the
//  windows that fall back to their own shape and the bodies nothing names.
//  The text twin of a graph's Preview Body Provider.  Loads payloads: a
//  diagnostic, not something to run mid-match.
// ─────────────────────────────────────────────────────────────────────────────

namespace MontageGraphBodies
{
	static FString DescribeBody(const FMGCollisionBody& Body)
	{
		const FVector Extent = Body.GetPackedExtent();
		const TCHAR* Shape = Body.ShapeType == EMontageCollisionType::Box     ? TEXT("box")
		                   : Body.ShapeType == EMontageCollisionType::Capsule ? TEXT("capsule")
		                   : TEXT("sphere");
		return FString::Printf(TEXT("%s(%.0f,%.0f,%.0f)@(%.0f,%.0f,%.0f)%s"), Shape,
			Extent.X, Extent.Y, Extent.Z, Body.LocalOffset.X, Body.LocalOffset.Y, Body.LocalOffset.Z,
			Body.IsSweepable() ? TEXT("") : TEXT(" UNSWEEPABLE"));
	}
}

static FAutoConsoleCommand GMontageGraphBodiesCommand(
	TEXT("montagegraph.bodies"),
	TEXT("Resolve every collision window of the matching graphs against a body provider asset (e.g. a weapon "
	     "archetype) and report what each sweeps. Usage: montagegraph.bodies <ProviderObjectPath> [GraphPathSubstring]"),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		if (Args.IsEmpty())
		{
			UE_LOG(LogMontageGraph, Warning,
				TEXT("montagegraph.bodies: name a provider, e.g. montagegraph.bodies /Game/Weapons/DA_Sword.DA_Sword [GraphPathSubstring]"));
			return;
		}

		UObject* ProviderObject = FSoftObjectPath(Args[0]).TryLoad();
		const IMGCollisionBodyProvider* Provider = Cast<IMGCollisionBodyProvider>(ProviderObject);
		if (!Provider)
		{
			UE_LOG(LogMontageGraph, Error, TEXT("montagegraph.bodies: '%s' %s."), *Args[0],
				ProviderObject ? TEXT("does not implement IMGCollisionBodyProvider") : TEXT("did not load"));
			return;
		}

		TArray<FMGNamedCollisionBody> BodySet;
		Provider->GetCollisionBodies(BodySet);

		const FString Filter = Args.Num() > 1 ? Args[1] : FString();

		TArray<FAssetData> GraphAssets;
		IAssetRegistry::GetChecked().GetAssetsByClass(UMontageGraph::StaticClass()->GetClassPathName(), GraphAssets);

		TSet<FGameplayTag> UsedBodies;
		int32 NumWindows  = 0;
		int32 NumResolved = 0;
		int32 NumFallback = 0;
		int32 NumMissed   = 0;
		FMGResolvedBodyArray Resolved;

		for (const FAssetData& AssetData : GraphAssets)
		{
			if (!Filter.IsEmpty() && !AssetData.GetObjectPathString().Contains(Filter))
			{
				continue;
			}

			const UMontageGraph* Graph = Cast<UMontageGraph>(AssetData.GetAsset());
			if (!Graph)
			{
				continue;
			}

			FString Report;
			for (int32 Index = 0; Index < Graph->CompiledNodes.Num(); ++Index)
			{
				const UCollisionTracerBank* Bank = Graph->GetNodeTracerBank(FMGNodeHandle(Index));
				if (!Bank)
				{
					continue;
				}

				for (const FCollisionSweepSegment& Seg : Bank->Segments)
				{
					++NumWindows;
					// No fighter here, so no fallback set: a window the provider cannot answer sweeps the
					// wielder's own bodies on its mount (a fist, a foot) in game.
					MGCollision::GatherMatchingBodies(BodySet, Seg.BodyTag, {}, Resolved);

					FString Swept;
					if (Resolved.IsEmpty())
					{
						++NumFallback;

						// A window that NAMES a body and gets none is the one worth shouting about: someone
						// meant the weapon to answer it.  An untagged window falling back is by design.
						const bool bMissed = Seg.BodyTag.IsValid();
						NumMissed += bMissed ? 1 : 0;
						Swept = FString::Printf(TEXT("%sthe wielder's own bodies on %s"),
							bMissed ? TEXT("MISSED, ") : TEXT(""), *Seg.Mount.ToString());
					}
					else
					{
						++NumResolved;
						for (const FMGResolvedBody& Body : Resolved)
						{
							UsedBodies.Add(Body.Tag);
							Swept += FString::Printf(TEXT("%s%s %s"), Swept.IsEmpty() ? TEXT("") : TEXT(" + "),
								*Body.Tag.ToString(), *MontageGraphBodies::DescribeBody(Body.Body));
						}
					}

					Report += FString::Printf(TEXT("  %-32s [%.3fs..%.3fs] %-18s -> %s\n"),
						*Graph->CompiledNodes[Index].DebugName.ToString(),
						Seg.StartTime, Seg.EndTime,
						Seg.BodyTag.IsValid() ? *Seg.BodyTag.ToString() : TEXT("(untagged)"), *Swept);
				}
			}

			UE_LOG(LogMontageGraph, Display, TEXT("%s with %s:\n%s"),
				*Graph->GetPathName(), *GetNameSafe(ProviderObject), *Report);
		}

		FString Unused;
		for (const FMGNamedCollisionBody& Body : BodySet)
		{
			if (!UsedBodies.Contains(Body.Tag))
			{
				Unused += (Unused.IsEmpty() ? TEXT("") : TEXT(", ")) + Body.Tag.ToString();
			}
		}

		UE_LOG(LogMontageGraph, Display,
			TEXT("montagegraph.bodies: %d window(s): %d swept %s's bodies, %d the wielder's own (%d of them named a body "
			     "%s has not got). %d bod(ies) in the set: %s."),
			NumWindows, NumResolved, *GetNameSafe(ProviderObject), NumFallback, NumMissed, *GetNameSafe(ProviderObject),
			BodySet.Num(), Unused.IsEmpty() ? TEXT("every one is swept somewhere") : *FString::Printf(TEXT("never swept: %s"), *Unused));
	}));

#endif // !UE_BUILD_SHIPPING
