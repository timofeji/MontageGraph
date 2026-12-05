// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "Graph/MontageGraphEditingLibrary.h"

#include "Animation/AnimSequenceBase.h"
#include "Tracks/MontageTrack_CollisionCache.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "Graph/EdNodes/MGEdNode.h"
#include "Graph/EdNodes/MGEdNode_Edge.h"
#include "Graph/EdNodes/MGEdNode_Entry.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/MontageGraphSchema.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "MontageGraph/Nodes/MGNode.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"
#include "MontageGraph/Nodes/MontageGraphNode_Entry.h"
#include "ScopedTransaction.h"
#include "Tracks/MontageTrack_Sequences.h"
#include "MontageGraphEditorLog.h"

#define LOCTEXT_NAMESPACE "MontageGraphEditingLibrary"

namespace MontageGraphEditing
{
	static UMontageEdGraph* GetEdGraph(UMontageGraph* Graph, FString& OutError)
	{
		UMontageEdGraph* EdGraph = Graph ? Cast<UMontageEdGraph>(Graph->EditorGraph) : nullptr;
		if (!EdGraph)
		{
			OutError = FString::Printf(TEXT("%s has no authoring graph."), *GetNameSafe(Graph));
		}
		return EdGraph;
	}

	static UMGEdNode* FindNode(UMontageEdGraph* EdGraph, const FGuid& NodeId)
	{
		for (UEdGraphNode* Node : EdGraph->Nodes)
		{
			UMGEdNode* EdNode = Cast<UMGEdNode>(Node);
			if (EdNode && !EdNode->IsA<UMGEdNode_Edge>() && EdNode->RuntimeNode && EdNode->RuntimeNode->NodeId == NodeId)
			{
				return EdNode;
			}
		}
		return nullptr;
	}

	/** Points segments that play From (or every segment, when From is null) at To. Returns how many changed. */
	static int32 RetargetSegments(TArrayView<UDopeSheetTrackBase* const> Tracks, const UAnimSequenceBase* From, UAnimSequenceBase* To)
	{
		int32 Changed = 0;
		for (UDopeSheetTrackBase* Track : Tracks)
		{
			if (!Track)
			{
				continue;
			}
			for (UDopeSheetTrackSegment* Segment : Track->Segments)
			{
				UMontageTrackAnimSegment* AnimSegment = Cast<UMontageTrackAnimSegment>(Segment);
				if (AnimSegment && AnimSegment->AnimSequence && (!From || AnimSegment->AnimSequence == From))
				{
					AnimSegment->Modify();
					AnimSegment->AnimSequence = Cast<UAnimSequence>(To);
					++Changed;
				}
			}
		}
		return Changed;
	}
	/** Names BodyTag on the collision windows of Mount that name none, in Tracks and every sub-track. Returns how many. */
	static int32 TagCollisionWindows(TArrayView<UDopeSheetTrackBase* const> Tracks, const FName Mount, const FGameplayTag& BodyTag)
	{
		int32 Changed = 0;
		for (UDopeSheetTrackBase* Track : Tracks)
		{
			if (!Track)
			{
				continue;
			}
			for (UDopeSheetTrackSegment* Segment : Track->Segments)
			{
				UMotionTrackCollisionSegment* Window = Cast<UMotionTrackCollisionSegment>(Segment);
				if (Window && Window->SocketToSample == Mount && !Window->BodyTag.IsValid())
				{
					Window->Modify();
					Window->BodyTag = BodyTag;
					++Changed;
				}
			}
			Changed += TagCollisionWindows(Track->SubTracks, Mount, BodyTag);
		}
		return Changed;
	}

	/** A montage node created the way the graph editor's "Add Montage Node" action creates one, carrying
	 *  Template's tracks and node configs with every sequence segment playing Sequence instead. */
	static UMGEdNode_Montage* AddMontageNodeFromTemplate(UMontageEdGraph* EdGraph, const UMGEdNode_Montage* Template,
		UAnimSequenceBase* Sequence, const FVector2D& Location)
	{
		UMGEdNode_Montage* NewNode = NewObject<UMGEdNode_Montage>(EdGraph);
		NewNode->RuntimeNode = NewObject<UMGNode_Montage>(NewNode);
		FMontageGraphSchemaAction_NewNode NodeAction;
		NodeAction.NodeTemplate = NewNode;
		NodeAction.PerformAction(EdGraph, nullptr, Location, /*bSelectNewNode=*/false);

		NewNode->NodeConfigs = Template->NodeConfigs;
		for (UDopeSheetTrackBase* Track : Template->MontageTracks)
		{
			if (Track)
			{
				UDopeSheetTrackBase* Copy = DuplicateObject<UDopeSheetTrackBase>(Track, NewNode);
				Copy->SetFlags(RF_Transactional);
				NewNode->MontageTracks.Add(Copy);
			}
		}
		if (Sequence)
		{
			RetargetSegments(NewNode->MontageTracks, nullptr, Sequence);
		}
		NewNode->NotifyTracksChanged();
		return NewNode;
	}
}

bool UMontageGraphEditingLibrary::ReplaceNodeSequence(UMontageGraph* Graph, const FGuid NodeId, UAnimSequenceBase* From,
	UAnimSequenceBase* To, FString& OutError)
{
	using namespace MontageGraphEditing;

	UMontageEdGraph* EdGraph = GetEdGraph(Graph, OutError);
	if (!EdGraph || !From || !Cast<UAnimSequence>(To))
	{
		OutError = OutError.IsEmpty() ? FString(TEXT("Need a graph, the sequence to replace, and an AnimSequence to replace it with.")) : OutError;
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("ReplaceNodeSequence: %s"), *OutError);
		return false;
	}

	UMGEdNode_Montage* Node = Cast<UMGEdNode_Montage>(FindNode(EdGraph, NodeId));
	if (!Node)
	{
		OutError = FString::Printf(TEXT("%s has no montage node %s."), *Graph->GetName(), *NodeId.ToString());
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("%s"), *OutError);
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("ReplaceSequence", "Replace Node Sequence"));
	Graph->Modify();
	Node->Modify();

	if (RetargetSegments(Node->MontageTracks, From, To) == 0)
	{
		OutError = FString::Printf(TEXT("No segment of that node plays %s."), *From->GetName());
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("%s"), *OutError);
		return false;
	}

	Node->NotifyTracksChanged();
	return RebuildGraph(Graph, OutError);
}

bool UMontageGraphEditingLibrary::AddTagBranch(UMontageGraph* Graph, const FGuid ParentNodeId, const FGameplayTagContainer RequiredTags,
	const FGuid TemplateNodeId, UAnimSequenceBase* Sequence, FGuid& OutNodeId, FString& OutError)
{
	using namespace MontageGraphEditing;

	UMontageEdGraph* EdGraph = GetEdGraph(Graph, OutError);
	if (!EdGraph || RequiredTags.IsEmpty() || !Cast<UAnimSequence>(Sequence))
	{
		OutError = OutError.IsEmpty() ? FString(TEXT("Need a graph, at least one tag and an AnimSequence.")) : OutError;
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("AddTagBranch: %s"), *OutError);
		return false;
	}

	UMGEdNode* Parent = FindNode(EdGraph, ParentNodeId);
	UMGEdNode_Montage* Template = Cast<UMGEdNode_Montage>(FindNode(EdGraph, TemplateNodeId));
	if (!Parent || !Template)
	{
		OutError = FString::Printf(TEXT("%s has no %s node %s."), *Graph->GetName(),
			!Parent ? TEXT("parent") : TEXT("template montage"), *(!Parent ? ParentNodeId : TemplateNodeId).ToString());
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("AddTagBranch: %s"), *OutError);
		return false;
	}

	// The new edge must win over everything the parent already branches on -- that is the whole point:
	// a press that used to fall through (or share another direction's node) now has its own attack.
	uint8 HighestPriority = 0;
	if (UEdGraphPin* Out = Parent->GetOutputPin())
	{
		for (const UEdGraphPin* Linked : Out->LinkedTo)
		{
			const UMGEdNode_Edge* Edge = Linked ? Cast<UMGEdNode_Edge>(Linked->GetOwningNode()) : nullptr;
			if (Edge && Edge->RuntimeEdge)
			{
				HighestPriority = FMath::Max(HighestPriority, Edge->RuntimeEdge->Priority);
			}
		}
	}
	if (HighestPriority == MAX_uint8)
	{
		OutError = TEXT("The parent's edges already use the highest priority; reorder them in the graph editor first.");
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("%s"), *OutError);
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddTagBranch", "Add Tag Branch"));
	Graph->Modify();
	EdGraph->Modify(true);

	const FVector2D Location(Template->NodePosX + 80.f, Template->NodePosY + 160.f);
	UMGEdNode_Montage* NewNode = AddMontageNodeFromTemplate(EdGraph, Template, Sequence, Location);

	// The edge, created the way the schema creates one between two nodes: an exact Tag rule for one tag,
	// an all-of TagQuery rule for several.
	UMGEdNode_Edge* EdgeNode = NewObject<UMGEdNode_Edge>(EdGraph);
	UMGEdge* Rule = nullptr;
	if (RequiredTags.Num() == 1)
	{
		UMGEdge_Tag* TagRule = NewObject<UMGEdge_Tag>(EdgeNode);
		TagRule->Tag = RequiredTags.First();
		TagRule->bExactMatch = true;
		EdgeNode->TransitionType = ELinkTransitionRule::Tag;
		Rule = TagRule;
	}
	else
	{
		UMGEdge_TagQuery* QueryRule = NewObject<UMGEdge_TagQuery>(EdgeNode);
		QueryRule->Query = FGameplayTagQuery::MakeQuery_MatchAllTags(RequiredTags);
		EdgeNode->TransitionType = ELinkTransitionRule::TagQuery;
		Rule = QueryRule;
	}
	Rule->Priority = HighestPriority + 1;
	EdgeNode->SetRuntimeEdge(Rule);

	FMontageGraphSchemaAction_NewEdge EdgeAction;
	EdgeAction.NodeTemplate = EdgeNode;
	const FVector2D EdgeLocation((Parent->NodePosX + Location.X) * 0.5f, (Parent->NodePosY + Location.Y) * 0.5f);
	EdgeAction.PerformAction(EdGraph, NewNode->GetInputPin(), EdgeLocation, /*bSelectNewNode=*/false);
	EdgeNode->CreateConnections(Parent, NewNode);

	if (!RebuildGraph(Graph, OutError))
	{
		return false;
	}

	// The rebuild assigns the node its stable id if placement did not.
	OutNodeId = NewNode->RuntimeNode ? NewNode->RuntimeNode->NodeId : FGuid();
	return true;
}

bool UMontageGraphEditingLibrary::AddEntry(UMontageGraph* Graph, const FGameplayTag EntryTag, const FGuid TemplateNodeId,
	UAnimSequenceBase* Sequence, FGuid& OutNodeId, FString& OutError)
{
	using namespace MontageGraphEditing;

	UMontageEdGraph* EdGraph = GetEdGraph(Graph, OutError);
	if (!EdGraph || !EntryTag.IsValid() || (Sequence && !Sequence->IsA<UAnimSequence>()))
	{
		OutError = OutError.IsEmpty() ? FString(TEXT("Need a graph, an entry tag and, if any, an AnimSequence.")) : OutError;
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("AddEntry: %s"), *OutError);
		return false;
	}

	UMGEdNode_Montage* Template = Cast<UMGEdNode_Montage>(FindNode(EdGraph, TemplateNodeId));
	if (!Template)
	{
		OutError = FString::Printf(TEXT("%s has no template montage node %s."), *Graph->GetName(), *TemplateNodeId.ToString());
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("AddEntry: %s"), *OutError);
		return false;
	}

	// One entry per tag: the compiled table is keyed on it.
	for (const UEdGraphNode* Node : EdGraph->Nodes)
	{
		const UMGEdNode_Entry* Existing = Cast<UMGEdNode_Entry>(Node);
		const UMontageGraphNode_Entry* ExistingRuntime = Existing ? Cast<UMontageGraphNode_Entry>(Existing->RuntimeNode) : nullptr;
		if (ExistingRuntime && ExistingRuntime->EntryTag == EntryTag)
		{
			OutError = FString::Printf(TEXT("%s already has an entry for %s."), *Graph->GetName(), *EntryTag.ToString());
			UE_LOG(LogMontageGraphEditor, Warning, TEXT("AddEntry: %s"), *OutError);
			return false;
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("AddEntry", "Add Entry"));
	Graph->Modify();
	EdGraph->Modify(true);

	// The entry, created the way the graph editor's "Add Entry..." action creates one.
	const FVector2D EntryLocation(Template->NodePosX - 240.f, Template->NodePosY + 320.f);
	UMGEdNode_Entry* EntryNode = NewObject<UMGEdNode_Entry>(EdGraph);
	UMontageGraphNode_Entry* RuntimeEntry = NewObject<UMontageGraphNode_Entry>(EntryNode);
	RuntimeEntry->EntryTag = EntryTag;
	EntryNode->RuntimeNode = RuntimeEntry;
	FMontageGraphSchemaAction_NewNode EntryAction;
	EntryAction.NodeTemplate = EntryNode;
	EntryAction.PerformAction(EdGraph, nullptr, EntryLocation, /*bSelectNewNode=*/false);

	const FVector2D Location(EntryLocation.X + 320.f, EntryLocation.Y);
	UMGEdNode_Montage* NewNode = AddMontageNodeFromTemplate(EdGraph, Template, Sequence, Location);

	// An unconditional edge, as dragging from the entry to the node creates.
	UMGEdNode_Edge* EdgeNode = NewObject<UMGEdNode_Edge>(EdGraph);
	EdgeNode->TransitionType = ELinkTransitionRule::Link;
	EdgeNode->SetRuntimeEdge(NewObject<UMGEdge>(EdgeNode, UMGEdge::StaticClass()));
	FMontageGraphSchemaAction_NewEdge EdgeAction;
	EdgeAction.NodeTemplate = EdgeNode;
	EdgeAction.PerformAction(EdGraph, NewNode->GetInputPin(), (EntryLocation + Location) * 0.5f, /*bSelectNewNode=*/false);
	EdgeNode->CreateConnections(EntryNode, NewNode);

	if (!RebuildGraph(Graph, OutError))
	{
		return false;
	}

	OutNodeId = NewNode->RuntimeNode ? NewNode->RuntimeNode->NodeId : FGuid();
	return true;
}

int32 UMontageGraphEditingLibrary::TagUntaggedCollisionWindows(UMontageGraph* Graph, const FName Mount, const FGameplayTag BodyTag,
	FString& OutError)
{
	using namespace MontageGraphEditing;

	UMontageEdGraph* EdGraph = GetEdGraph(Graph, OutError);
	if (!EdGraph || Mount.IsNone() || !BodyTag.IsValid())
	{
		OutError = OutError.IsEmpty() ? FString(TEXT("Need a graph, a mount and a body tag.")) : OutError;
		UE_LOG(LogMontageGraphEditor, Warning, TEXT("TagUntaggedCollisionWindows: %s"), *OutError);
		return 0;
	}

	const FScopedTransaction Transaction(LOCTEXT("TagCollisionWindows", "Tag Collision Windows"));
	Graph->Modify();

	int32 Tagged = 0;
	for (UEdGraphNode* GraphNode : EdGraph->Nodes)
	{
		UMGEdNode_Montage* Node = Cast<UMGEdNode_Montage>(GraphNode);
		if (!Node)
		{
			continue;
		}
		Node->Modify();
		const int32 InNode = TagCollisionWindows(Node->MontageTracks, Mount, BodyTag);
		if (InNode > 0)
		{
			Node->NotifyTracksChanged();
			Tagged += InNode;
		}
	}

	if (Tagged > 0 && !RebuildGraph(Graph, OutError))
	{
		return Tagged;
	}
	UE_LOG(LogMontageGraphEditor, Display, TEXT("%s: %d collision window(s) on %s now name %s."), *Graph->GetName(), Tagged,
		*Mount.ToString(), *BodyTag.ToString());
	return Tagged;
}

TArray<FString> UMontageGraphEditingLibrary::DescribeNodes(const UMontageGraph* Graph)
{
	TArray<FString> Lines;
	if (!Graph)
	{
		return Lines;
	}

	TMap<int32, FGameplayTag> EntryTagByIndex;
	for (const TPair<FGameplayTag, int32>& Entry : Graph->EntryNodes)
	{
		EntryTagByIndex.Add(Entry.Value, Entry.Key);
	}

	for (int32 Index = 0; Index < Graph->CompiledNodes.Num(); ++Index)
	{
		const FMGCompiledNode& Node = Graph->CompiledNodes[Index];
		const FGameplayTag* EntryTag = EntryTagByIndex.Find(Index);
		Lines.Add(FString::Printf(TEXT("%d|%s|%s|%s|%s|%s"), Index, *Node.NodeId.ToString(EGuidFormats::DigitsWithHyphens),
			*Node.DebugName.ToString(), *Node.Montage.ToSoftObjectPath().GetAssetName(),
			EntryTag ? *EntryTag->ToString() : TEXT(""), *Node.AggregatedTags.ToStringSimple()));
	}
	return Lines;
}

bool UMontageGraphEditingLibrary::RebuildGraph(UMontageGraph* Graph, FString& OutError)
{
	UMontageEdGraph* EdGraph = MontageGraphEditing::GetEdGraph(Graph, OutError);
	if (!EdGraph)
	{
		return false;
	}
	EdGraph->RebuildRuntimeGraph();
	Graph->MarkPackageDirty();
	return true;
}

#undef LOCTEXT_NAMESPACE
