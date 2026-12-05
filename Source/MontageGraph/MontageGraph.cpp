// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraph.h"

#include "Animation/AnimMontage.h"
#include "Collision/MontageGameplayEffectBank.h"
#include "Collision/MotionCollisionBank.h"
#include "Engine/SkeletalMesh.h"
#include "MontageGraphTypes.h"
#include "Nodes/MGNode_Montage.h"
#include "AbilitySystemComponent.h"

// ─────────────────────────────────────────────────────────────────────────────
//  Compiled table accessors
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
//  Payload residency
//
//  Payloads are soft (see FMGCompiledNode::Montage), so every accessor here can
//  come back empty when the branch that owns the node has not been pre-warmed.
//  ResolvePayload decides what happens then.
// ─────────────────────────────────────────────────────────────────────────────

static bool GMontageGraphBlockingLoadOnMiss =
#if UE_BUILD_SHIPPING
	false;
#else
	true;
#endif

static FAutoConsoleVariableRef CVarMontageGraphBlockingLoadOnMiss(
	TEXT("MontageGraph.BlockingLoadOnMiss"),
	GMontageGraphBlockingLoadOnMiss,
	TEXT("When a montage graph payload is asked for and is not resident, load it synchronously and log ")
	TEXT("loudly (1) or return null (0). On by default outside Shipping: a missed pre-warm should be a ")
	TEXT("hitch you can see in the log, not an attack that silently does nothing."),
	ECVF_Default);

/** The miss path of ResolvePayload, shared by every payload type: log, load, report a failure once. */
static UObject* LoadMissedPayload(const FSoftObjectPath& Path, const UMontageGraph* Graph, const TCHAR* What)
{
	UE_LOG(LogMontageGraph, Warning,
		TEXT("MontageGraph '%s': %s '%s' was not resident and had to be loaded synchronously. Something ")
		TEXT("played a node whose branch was never requested -- find the missing RequestBranch."),
		*GetNameSafe(Graph), What, *Path.ToString());

	UObject* Loaded = Path.TryLoad();
	if (!Loaded)
	{
		// Once per path: a collected export stays collected for as long as its package stays loaded, so
		// every later lookup of it would say the same thing.
		static TSet<FSoftObjectPath> Reported;
		bool bAlreadyReported = false;
		Reported.Add(Path, &bAlreadyReported);

		if (!bAlreadyReported)
		{
			UE_LOG(LogMontageGraph, Error,
				TEXT("MontageGraph '%s': %s '%s' is still null after a blocking load. If its package is ")
				TEXT("already loaded, the object was garbage collected out of it -- a payload is only kept alive ")
				TEXT("by a branch request that names it (UMontageGraph::GetBranchPayloadPaths), and a cooked ")
				TEXT("package cannot recreate a collected export. Run montagegraph.validate."),
				*GetNameSafe(Graph), What, *Path.ToString());
		}
	}

	return Loaded;
}

/**
 * Resolve one soft payload, applying the miss policy.
 *
 * A hit is the whole cost in the normal case -- TSoftObjectPtr::Get on a resident object is a weak
 * pointer dereference, no string work and no registry lookup.
 */
template <typename T>
static T* ResolvePayload(const TSoftObjectPtr<T>& Payload, const UMontageGraph* Graph, const TCHAR* What)
{
	if (Payload.IsNull())
	{
		// Authored without one. Not a miss -- a guard node has no collision bank and never will.
		return nullptr;
	}

	if (T* Resident = Payload.Get())
	{
		return Resident;
	}

	if (!GMontageGraphBlockingLoadOnMiss)
	{
		return nullptr;
	}

	return Cast<T>(LoadMissedPayload(Payload.ToSoftObjectPath(), Graph, What));
}

UAnimMontage* UMontageGraph::GetNodeMontage(const FMGNodeHandle Handle) const
{
	const FMGCompiledNode* Node = GetNode(Handle);
	return Node ? ResolvePayload(Node->Montage, this, TEXT("montage")) : nullptr;
}

UCollisionTracerBank* UMontageGraph::GetNodeTracerBank(const FMGNodeHandle Handle) const
{
	const FMGCompiledNode* Node = GetNode(Handle);
	return Node ? ResolvePayload(Node->TracerBank, this, TEXT("tracer bank")) : nullptr;
}

UGameplayEffectBank* UMontageGraph::GetNodeEffectBank(const FMGNodeHandle Handle) const
{
	const FMGCompiledNode* Node = GetNode(Handle);
	return Node ? ResolvePayload(Node->EffectBank, this, TEXT("effect bank")) : nullptr;
}

UObject* UMontageGraph::GetNodeExtendedPayload(const FMGNodeHandle Handle, const FName Key) const
{
	if (const FMGCompiledNode* Node = GetNode(Handle))
	{
		if (const TSoftObjectPtr<UObject>* Found = Node->ExtendedPayloads.Find(Key))
		{
			return ResolvePayload(*Found, this, TEXT("extended payload"));
		}
	}
	return nullptr;
}

void UMontageGraph::GetBranchPayloadPaths(const FGameplayTag& EntryTag, TArray<FSoftObjectPath>& OutPaths) const
{
	OutPaths.Reset();

	const TArrayView<const int32> Nodes = GetBranchNodes(EntryTag);

	TSet<FSoftObjectPath> Seen;
	Seen.Reserve(Nodes.Num() * 3);

	auto Add = [&OutPaths, &Seen](const FSoftObjectPath& Path)
	{
		bool bAlreadyAdded = false;
		if (!Path.IsNull())
		{
			Seen.Add(Path, &bAlreadyAdded);
			if (!bAlreadyAdded)
			{
				OutPaths.Add(Path);
			}
		}
	};

	for (const int32 Index : Nodes)
	{
		if (!CompiledNodes.IsValidIndex(Index))
		{
			continue;
		}

		const FMGCompiledNode& Node = CompiledNodes[Index];
		Add(Node.Montage.ToSoftObjectPath());
		Add(Node.TracerBank.ToSoftObjectPath());
		Add(Node.EffectBank.ToSoftObjectPath());

		for (const TPair<FName, TSoftObjectPtr<UObject>>& Payload : Node.ExtendedPayloads)
		{
			Add(Payload.Value.ToSoftObjectPath());
		}
	}
}

const FGameplayTagContainer& UMontageGraph::GetNodeTags(const FMGNodeHandle Handle) const
{
	const FMGCompiledNode* Node = GetNode(Handle);
	return Node ? Node->AggregatedTags : FGameplayTagContainer::EmptyContainer;
}

FMGNodeHandle UMontageGraph::FindNode(const FGuid& NodeId) const
{
	if (!NodeId.IsValid())
	{
		return FMGNodeHandle();
	}
	const int32* Index = NodeIdToIndex.Find(NodeId);
	return Index ? FMGNodeHandle(*Index) : FMGNodeHandle();
}

FMGNodeHandle UMontageGraph::FindEntry(const FGameplayTag& EntryTag) const
{
	const int32* Found = EntryNodes.Find(EntryTag);
	return Found ? FMGNodeHandle(*Found) : FMGNodeHandle();
}

FMGNodeHandle UMontageGraph::Walk(const FMGNodeHandle Start, const FMGWalkContext& Ctx, TArray<FMGNodeHandle>* OutPath) const
{
	if (OutPath)
	{
		OutPath->Reset();
	}

	if (!IsValidNode(Start))
	{
		return FMGNodeHandle();
	}

	const FGameplayTagContainer& Tags = Ctx.Tags ? *Ctx.Tags : FGameplayTagContainer::EmptyContainer;

	int32       Current  = Start.Index;
	const int32 MaxSteps = FMath::Min(Ctx.MaxDepth, CompiledNodes.Num());
	if (OutPath)
	{
		OutPath->Add(FMGNodeHandle(Current));
	}

	for (int32 Step = 0; Step < MaxSteps; ++Step)
	{
		const FMGCompiledNode& Node = CompiledNodes[Current];

		int32 Next = INDEX_NONE;
		for (int32 e = Node.EdgeOffset, End = Node.EdgeOffset + Node.EdgeCount; e < End; ++e)
		{
			if (!CompiledEdges.IsValidIndex(e))
			{
				break;
			}

			const FMGCompiledEdge& Edge = CompiledEdges[e];

			bool bPass = false;
			switch (Edge.Kind)
			{
			case EMGEdgeKind::Never:
				// Topology only — see EMGEdgeKind::Never.  Not a walkable transition.
				break;

			case EMGEdgeKind::Tag:
				bPass = Edge.bExactMatch ? Tags.HasTagExact(Edge.MatchTag) : Tags.HasTag(Edge.MatchTag);
				break;

			case EMGEdgeKind::TagQuery:
				bPass = EdgeTagQueries.IsValidIndex(Edge.QueryIndex)
					&& EdgeTagQueries[Edge.QueryIndex].Matches(Tags);
				break;

			case EMGEdgeKind::StackCount:
				bPass = Ctx.ASC
					&& EdgeEffectQueries.IsValidIndex(Edge.QueryIndex)
					&& const_cast<UAbilitySystemComponent*>(Ctx.ASC)->GetAggregatedStackCount(
						EdgeEffectQueries[Edge.QueryIndex]) >= Edge.RequiredStacks;
				break;
			}

			if (bPass)
			{
				Next = Edge.TargetNode;
				break;
			}
		}

		// No edge matched, or the winning edge is a self-loop: this is as deep as we go.
		if (Next == INDEX_NONE || Next == Current || !CompiledNodes.IsValidIndex(Next))
		{
			break;
		}

		Current = Next;
		if (OutPath)
		{
			OutPath->Add(FMGNodeHandle(Current));
		}
	}

	return (Current == Start.Index) ? FMGNodeHandle() : FMGNodeHandle(Current);
}

const FMGNodeConfig* UMontageGraph::FindNodeConfig(const FMGNodeHandle Handle, const UScriptStruct* ConfigType) const
{
	if (!ConfigType)
	{
		return nullptr;
	}

	const FMGCompiledNode* Node = GetNode(Handle);
	if (!Node)
	{
		return nullptr;
	}

	for (const TInstancedStruct<FMGNodeConfig>& Config : Node->Configs)
	{
		// IsChildOf, not pointer equality: a derived config answers a base-type query, matching what
		// the templated GetNodeConfig<T> does through TInstancedStruct::GetPtr.
		const UScriptStruct* Type = Config.GetScriptStruct();
		if (Type && Type->IsChildOf(ConfigType))
		{
			return Config.GetPtr<FMGNodeConfig>();
		}
	}
	return nullptr;
}

TArrayView<const FSoftObjectPath> UMontageGraph::GetBranchAssets(const FGameplayTag& EntryTag) const
{
	const FMGBranch* Branch = Branches.Find(EntryTag);
	if (!Branch || Branch->AssetCount <= 0 || !BranchAssets.IsValidIndex(Branch->AssetOffset))
	{
		return {};
	}

	// Clamped rather than trusted: the spans are serialized, and a graph saved by an older build can
	// carry a table whose backing arrays no longer match.
	const int32 Count = FMath::Min(Branch->AssetCount, BranchAssets.Num() - Branch->AssetOffset);
	return MakeArrayView(BranchAssets.GetData() + Branch->AssetOffset, Count);
}

TArrayView<const int32> UMontageGraph::GetBranchNodes(const FGameplayTag& EntryTag) const
{
	const FMGBranch* Branch = Branches.Find(EntryTag);
	if (!Branch || Branch->NodeCount <= 0 || !BranchNodes.IsValidIndex(Branch->NodeOffset))
	{
		return {};
	}

	const int32 Count = FMath::Min(Branch->NodeCount, BranchNodes.Num() - Branch->NodeOffset);
	return MakeArrayView(BranchNodes.GetData() + Branch->NodeOffset, Count);
}

FString UMontageGraph::DescribeBranches() const
{
	TStringBuilder<2048> Out;
	Out.Appendf(TEXT("MontageGraph '%s': %d branch(es), %d branch node slot(s), %d asset(s)\n"),
		*GetName(), Branches.Num(), BranchNodes.Num(), BranchAssets.Num());

	TArray<FGameplayTag> SortedTags;
	Branches.GetKeys(SortedTags);
	SortedTags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	for (const FGameplayTag& Tag : SortedTags)
	{
		const TArrayView<const int32>            Nodes  = GetBranchNodes(Tag);
		const TArrayView<const FSoftObjectPath>  Assets = GetBranchAssets(Tag);

		int32 NumResident = 0;
		for (const FSoftObjectPath& Path : Assets)
		{
			NumResident += (Path.ResolveObject() != nullptr) ? 1 : 0;
		}

		Out.Appendf(TEXT("  %s: %d node(s), %d asset(s), %d resident%s\n"),
			*Tag.ToString(), Nodes.Num(), Assets.Num(), NumResident,
			(Assets.Num() > 0 && NumResident == Assets.Num()) ? TEXT("  [FULLY RESIDENT]") : TEXT(""));

		for (const FSoftObjectPath& Path : Assets)
		{
			Out.Appendf(TEXT("      %s %s\n"),
				Path.ResolveObject() ? TEXT("[in]") : TEXT("[  ]"), *Path.ToString());
		}
	}

	return Out.ToString();
}

FString UMontageGraph::DescribeCompiledTable() const
{
	// Indexed by the enum VALUE, so slot 3 is the retired Combo and has to stay occupied.  Anything
	// landing there is a graph baked before the redirect ran, which is worth seeing in the dump.
	static const TCHAR* EdgeKindNames[] = {
		TEXT("Never"), TEXT("TagQuery"), TEXT("StackCount"), TEXT("<retired:Combo>"), TEXT("Tag")
	};
	static const TCHAR* NodeKindNames[] = { TEXT("Entry"), TEXT("Montage"), TEXT("Selector"), TEXT("Conduit") };

	auto EdgeKindName = [](const EMGEdgeKind Kind) -> const TCHAR*
	{
		const int32 Index = static_cast<int32>(Kind);
		return (Index >= 0 && Index < UE_ARRAY_COUNT(EdgeKindNames)) ? EdgeKindNames[Index] : TEXT("<unknown>");
	};

	TStringBuilder<4096> Out;
	Out.Appendf(TEXT("MontageGraph '%s': %d node(s), %d edge(s), %d entr(ies)\n"),
		*GetName(), CompiledNodes.Num(), CompiledEdges.Num(), EntryNodes.Num());

	// Entries sorted by tag so two dumps of the same graph compare line-for-line.
	TArray<FGameplayTag> SortedEntries;
	EntryNodes.GetKeys(SortedEntries);
	SortedEntries.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.ToString() < B.ToString(); });

	for (const FGameplayTag& Tag : SortedEntries)
	{
		Out.Appendf(TEXT("  entry %s -> #%d\n"), *Tag.ToString(), EntryNodes[Tag]);
	}

	// Names come from the soft PATH, not from a resolved object, so the dump reads the same whether or
	// not the branch happens to be resident.  Resolving instead would make the one oracle this
	// refactor is verified against print "None" for every streamed-out node.
	//
	// NOT GetAssetName(): that returns the TOP-LEVEL asset, which for a payload still living as an
	// inner object of the graph is the graph itself — so every node would print the graph's own name
	// and the dump would compare equal to itself no matter what changed.  The leaf name is the same
	// string before and after the package split, which is what keeps the two comparable.
	auto PayloadName = [](const auto& Soft) -> FString
	{
		if (Soft.IsNull())
		{
			return FString(TEXT("None"));
		}

		const FString SubPath = Soft.ToSoftObjectPath().GetSubPathString();
		if (SubPath.IsEmpty())
		{
			return Soft.ToSoftObjectPath().GetAssetName();
		}

		// A nested subobject path is dot-separated; the leaf is what names the payload.
		int32 LastDot = INDEX_NONE;
		return SubPath.FindLastChar(TEXT('.'), LastDot) ? SubPath.RightChop(LastDot + 1) : SubPath;
	};

	for (int32 i = 0; i < CompiledNodes.Num(); ++i)
	{
		const FMGCompiledNode& Node = CompiledNodes[i];
		Out.Appendf(TEXT("  #%d %s '%s' montage=%s tracer=%s effects=%s tags=[%s]\n"),
			i,
			NodeKindNames[static_cast<uint8>(Node.Kind)],
			*Node.DebugName.ToString(),
			*PayloadName(Node.Montage),
			*PayloadName(Node.TracerBank),
			*PayloadName(Node.EffectBank),
			*Node.AggregatedTags.ToStringSimple());

		// Designer tuning, one line each.  ExportText gives the struct's own property list, so a new
		// config type shows up here without this dump learning anything about it.
		for (const TInstancedStruct<FMGNodeConfig>& Config : Node.Configs)
		{
			const UScriptStruct* Type = Config.GetScriptStruct();
			if (!Type)
			{
				Out.Append(TEXT("      config <invalid>\n"));
				continue;
			}

			FString Value;
			Type->ExportText(Value, Config.GetMemory(), /*DefaultData=*/nullptr, /*OwnerObject=*/nullptr,
				PPF_None, /*ExportRootScope=*/nullptr);
			Out.Appendf(TEXT("      config %s %s\n"), *Type->GetName(), *Value);
		}

		// Collision windows: when each is live, what it follows and which weapon body it asks for.  Shapes
		// are not here — they are the wielder's — which is the whole per-weapon design working.
		// Through the accessor, which blocking-loads on a miss: a dump that silently omitted the sweeps
		// of a streamed-out node would be worse than useless as a regression oracle.
		if (const UCollisionTracerBank* Bank = GetNodeTracerBank(FMGNodeHandle(i)))
		{
			for (const FCollisionSweepSegment& Seg : Bank->Segments)
			{
				Out.Appendf(TEXT("      sweep [%.3fs..%.3fs] samples=%d mount=%s body=%s v%d\n"),
					Seg.StartTime,
					Seg.EndTime,
					Seg.SampleCount,
					*Seg.Mount.ToString(),
					Seg.BodyTag.IsValid() ? *Seg.BodyTag.ToString() : TEXT("<none>"),
					Bank->BankVersion);
			}
		}

		for (int32 e = Node.EdgeOffset; e < Node.EdgeOffset + Node.EdgeCount; ++e)
		{
			if (!CompiledEdges.IsValidIndex(e))
			{
				Out.Appendf(TEXT("      !! edge span out of range at %d\n"), e);
				break;
			}

			const FMGCompiledEdge& Edge = CompiledEdges[e];
			Out.Appendf(TEXT("      -> #%d  %s  prio=%d"),
				Edge.TargetNode, EdgeKindName(Edge.Kind), Edge.Priority);

			switch (Edge.Kind)
			{
			case EMGEdgeKind::Tag:
				Out.Appendf(TEXT("  tag=%s%s"),
					*Edge.MatchTag.ToString(), Edge.bExactMatch ? TEXT(" (exact)") : TEXT(""));
				break;
			case EMGEdgeKind::TagQuery:
				if (EdgeTagQueries.IsValidIndex(Edge.QueryIndex))
				{
					Out.Appendf(TEXT("  query=%s"), *EdgeTagQueries[Edge.QueryIndex].GetDescription());
				}
				break;
			case EMGEdgeKind::StackCount:
				Out.Appendf(TEXT("  stacks>=%d"), Edge.RequiredStacks);
				break;
			default:
				break;
			}

			Out.Append(TEXT("\n"));
		}
	}

	return Out.ToString();
}

void UMontageGraph::SetPreviewMesh(USkeletalMesh* PreviewMesh, bool bMarkAsDirty)
{
	if(bMarkAsDirty)
	{
		Modify();
	}
	PreviewSkeletalMesh = PreviewMesh;
}

USkeletalMesh* UMontageGraph::GetPreviewMesh() const
{
	return PreviewSkeletalMesh.LoadSynchronous();
}


