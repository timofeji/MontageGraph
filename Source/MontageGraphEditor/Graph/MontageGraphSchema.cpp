// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "MontageGraphSchema.h"

#include "ConnectionDrawingPolicy.h"
#include "EdGraphNode_Comment.h"
#include "MontageGraphConnectionDrawingPolicy.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraphEditorTypes.h"
#include "MontageGraph/Nodes/MontageGraphNode_Entry.h"
#include "Animation/AnimMontage.h"
#include "AssetRegistry/AssetData.h"
#include "GraphEditor.h"
#include "ScopedTransaction.h"
#include "Graph/MontageEdGraph.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "MontageGraph/Nodes/MGNode_Selector.h"
#include "MontageGraph/Nodes/MGNode_Montage.h"


#include "EdNodes/MGEdNode.h"
#include "EdNodes/MGEdNode_Conduit.h"
#include "EdNodes/MGEdNode_Selector.h"
#include "EdNodes/MGEdNode_Edge.h"
#include "EdNodes/MGEdNode_Entry.h"
#include "EdNodes/MGEdNode_Montage.h"
#include "Graph/Slate/SMGNode.h"
#include "MontageGraph/Nodes/MGNode_Conduit.h"

#define LOCTEXT_NAMESPACE "MontageGraphSchema"

int32 UMontageGraphSchema::CurrentCacheRefreshID = 0;

/////////////////////////////////////////////////////
// FMontageGraphSchemaAction_AddComment

UEdGraphNode* FMontageGraphSchemaAction_AddComment::PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	UEdGraphNode_Comment* const CommentTemplate = NewObject<UEdGraphNode_Comment>();

	FVector2D SpawnLocation = Location;
	FSlateRect Bounds;

	const TSharedPtr<SGraphEditor> GraphEditorPtr = SGraphEditor::FindGraphEditorForGraph(ParentGraph);
	if (GraphEditorPtr.IsValid() && GraphEditorPtr->GetBoundsForSelectedNodes(/*out*/ Bounds, 50.0f))
	{
		CommentTemplate->SetBounds(Bounds);
		SpawnLocation.X = CommentTemplate->NodePosX;
		SpawnLocation.Y = CommentTemplate->NodePosY;
	}

	UEdGraphNode* const NewNode = FEdGraphSchemaAction_NewNode::SpawnNodeFromTemplate<UEdGraphNode_Comment>(ParentGraph, CommentTemplate, SpawnLocation, bSelectNewNode);

	return NewNode;
}

/////////////////////////////////////////////////////
// FMontageGraphSchemaAction_NewNode

UEdGraphNode* FMontageGraphSchemaAction_NewNode::PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, const bool bSelectNewNode)
{
	UEdGraphNode* ResultNode = nullptr;

	if (NodeTemplate != nullptr)
	{
		const FScopedTransaction Transaction(LOCTEXT("MontageGraphEditorNewNode", "Montage Graph Editor: New Node"));
		ParentGraph->Modify();
		if (FromPin)
		{
			FromPin->Modify();
		}

		NodeTemplate->Rename(nullptr, ParentGraph);
		ParentGraph->AddNode(NodeTemplate, true, bSelectNewNode);

		NodeTemplate->CreateNewGuid();
		NodeTemplate->PostPlacedNewNode();
		NodeTemplate->AllocateDefaultPins();
		NodeTemplate->AutowireNewNode(FromPin);

		NodeTemplate->NodePosX = Location.X;
		NodeTemplate->NodePosY = Location.Y;

		NodeTemplate->RuntimeNode->SetFlags(RF_Transactional);
		NodeTemplate->SetFlags(RF_Transactional);

		ResultNode = NodeTemplate;
	}

	return ResultNode;
}

void FMontageGraphSchemaAction_NewNode::AddReferencedObjects(FReferenceCollector& Collector)
{
	FEdGraphSchemaAction::AddReferencedObjects(Collector);
	Collector.AddReferencedObject(NodeTemplate);
}

/////////////////////////////////////////////////////
// FMontageGraphSchemaAction_NewEdge

UEdGraphNode* FMontageGraphSchemaAction_NewEdge::PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	UEdGraphNode* ResultNode = nullptr;

	if (NodeTemplate != nullptr)
	{
		const FScopedTransaction Transaction(LOCTEXT("MontageGraphEditorNewEdge", "Montage Graph Editor: New Edge"));
		ParentGraph->Modify();
		if (FromPin)
		{
			FromPin->Modify();
		}

		NodeTemplate->Rename(nullptr, ParentGraph);
		ParentGraph->AddNode(NodeTemplate, true, bSelectNewNode);

		NodeTemplate->CreateNewGuid();
		NodeTemplate->PostPlacedNewNode();
		NodeTemplate->AllocateDefaultPins();
		NodeTemplate->AutowireNewNode(FromPin);

		NodeTemplate->NodePosX = Location.X;
		NodeTemplate->NodePosY = Location.Y;

		NodeTemplate->RuntimeEdge->SetFlags(RF_Transactional);
		NodeTemplate->SetFlags(RF_Transactional);

		ResultNode = NodeTemplate;
	}

	return ResultNode;
}

void FMontageGraphSchemaAction_NewEdge::AddReferencedObjects(FReferenceCollector& Collector)
{
	FEdGraphSchemaAction::AddReferencedObjects(Collector);
	Collector.AddReferencedObject(NodeTemplate);
}


/////////////////////////////////////////////////////
// UMontageGraphSchema

void UMontageGraphSchema::CreateDefaultNodesForGraph(UEdGraph& Graph) const
{
	UMontageGraph* MontageGraph = Cast<UMontageGraph>(Graph.GetOuter());
	MG_LOG("CreateDefaultNodesForGraph - Graph, Outer MontageGraph: %s", *GetNameSafe(MontageGraph));

	// Create the entry/exit tunnels
	FGraphNodeCreator<UMGEdNode_Entry> NodeCreator(Graph);
	UMGEdNode_Entry* EntryNode = NodeCreator.CreateNode();
	NodeCreator.Finalize();
	SetNodeMetaData(EntryNode, FNodeMetadata::DefaultGraphNode);

	EntryNode->RuntimeNode = NewObject<UMontageGraphNode_Entry>(MontageGraph, UMontageGraphNode_Entry::StaticClass());
	
	if (UMontageEdGraph* EdMontageGraph = CastChecked<UMontageEdGraph>(&Graph))
	{
		EdMontageGraph->EntryNodes.Add(EntryNode);
	}
}

EGraphType UMontageGraphSchema::GetGraphType(const UEdGraph* TestEdGraph) const
{
	return GT_StateMachine;
}

void UMontageGraphSchema::GetGraphContextActions(FGraphContextMenuBuilder& ContextMenuBuilder) const
{
	Super::GetGraphContextActions(ContextMenuBuilder);
	const bool bHasNoParent = (ContextMenuBuilder.FromPin == nullptr);


	// First build up non anim related actions
	if (bHasNoParent)
	{
		const TSharedPtr<FMontageGraphSchemaAction_AddComment> Action_AddComment(
			new FMontageGraphSchemaAction_AddComment(
			LOCTEXT("AddComent", "Add Comment"),
			LOCTEXT("AddComent_ToolTip", "Adds comment")
		));

		ContextMenuBuilder.AddAction(Action_AddComment);
	}
	
	const FText FlowCategoryText = LOCTEXT("FlowCategory" , "Link Flow");
	{
		const TSharedPtr<FMontageGraphSchemaAction_NewNode> EntryAction(new FMontageGraphSchemaAction_NewNode(
			FlowCategoryText,
			LOCTEXT("AddEntry", "Add Entry..."),
			LOCTEXT("AddEntryTooltip",
			        "A new Entry Bind (used for accessing the graph state during runtime)"),
			1
		));
		EntryAction->NodeTemplate              = NewObject<UMGEdNode_Entry>(ContextMenuBuilder.OwnerOfTemporaries);
		EntryAction->NodeTemplate->RuntimeNode = NewObject<UMontageGraphNode_Entry>(EntryAction->NodeTemplate);
		ContextMenuBuilder.AddAction(EntryAction);
	}
	{
		const TSharedPtr<FMontageGraphSchemaAction_NewNode> SelectorAction(new FMontageGraphSchemaAction_NewNode(
			LOCTEXT("MontageGraphNode", "Montage Graph Node"),
			LOCTEXT("AddSelector", "Add Selector..."),
			LOCTEXT("AddSelectorTooltip",
			        "A new Selector state (branches the graph after an entry point based on an initial Transition Input)"),
			1
		));
		SelectorAction->NodeTemplate = NewObject<UMGEdNode_Selector>(ContextMenuBuilder.OwnerOfTemporaries);
		SelectorAction->NodeTemplate->RuntimeNode = NewObject<UMGNode_Selector>(SelectorAction->NodeTemplate);
		ContextMenuBuilder.AddAction(SelectorAction);
	}
	{
		const TSharedPtr<FMontageGraphSchemaAction_NewNode> ConduitAction(new FMontageGraphSchemaAction_NewNode(
			FlowCategoryText,
			LOCTEXT("AddLinkConduit", "Add Link Conduit..."),
			LOCTEXT("AddLinkConduitTooltip",
			        "A new Conduit Node (allows rerouting and aggregating tags)"),
			1
		));
		ConduitAction->NodeTemplate              = NewObject<UMGEdNode_Conduit>(ContextMenuBuilder.OwnerOfTemporaries);
		ConduitAction->NodeTemplate->RuntimeNode = NewObject<UMGNode_Conduit>(ConduitAction->NodeTemplate);
		ContextMenuBuilder.AddAction(ConduitAction);
	}
	

	
	const TSharedPtr<FMontageGraphSchemaAction_NewNode> MontageNodeAction(
		new FMontageGraphSchemaAction_NewNode(
			LOCTEXT("MontageGraphNode", "Montage Graph Node"),
			LOCTEXT("AddMontage", "Add Montage Node..."),
			LOCTEXT("AddMontageNodeTooltip",
			        "Adds a new Montage Node here..."),
			1
		));
	MontageNodeAction->NodeTemplate = NewObject<UMGEdNode_Montage>(ContextMenuBuilder.OwnerOfTemporaries);
	MontageNodeAction->NodeTemplate->RuntimeNode = NewObject<UMGNode_Montage>(MontageNodeAction->NodeTemplate);
	ContextMenuBuilder.AddAction(MontageNodeAction);
}

void UMontageGraphSchema::GetContextMenuActions(UToolMenu* Menu, UGraphNodeContextMenuContext* Context) const
{
	Super::GetContextMenuActions(Menu, Context);
}

FLinearColor UMontageGraphSchema::GetPinTypeColor(const FEdGraphPinType& PinType) const
{
	// light grey
	return FLinearColor(1.00f, 0.95f, 0.96f, 1.00f);
}

// ReSharper disable once CppConstValueFunctionReturnType
const FPinConnectionResponse UMontageGraphSchema::CanCreateConnection(const UEdGraphPin* PinA, const UEdGraphPin* PinB) const
{
	// Either one or the other is invalid
	if (!PinA || !PinB)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinInvalid", "Invalid pins"));
	}

	UEdGraphNode* OwningNodeA = PinA->GetOwningNode();
	UEdGraphNode* OwningNodeB = PinB->GetOwningNode();

	// Either one or the other is invalid
	if (!OwningNodeA || !OwningNodeB)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinInvalidNodes", "Invalid nodes"));
	}

	// Make sure the pins are not on the same node
	if (OwningNodeA == OwningNodeB)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinErrorSameNode", "Can't connect node to itself"));
	}


	UMGEdNode* MGEdNodeA = Cast<UMGEdNode>(OwningNodeA);
	UMGEdNode* MGEdNodeB = Cast<UMGEdNode>(OwningNodeB);

	// Disallow wiring onto an entry node
	if (OwningNodeB->IsA(UMGEdNode_Entry::StaticClass()))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinErrorToEntryNode", "Cannot connect to an entry node (can only create connections **from** entry node)"));
	}

	if (!MGEdNodeA || !MGEdNodeB || !MGEdNodeB->RuntimeNode)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinError", "Not a valid MontageGraph Node"));
	}

	if (OwningNodeB->IsA(UMGEdNode_Montage::StaticClass()) ||
		OwningNodeB->IsA(UMGEdNode_Conduit::StaticClass()))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_MAKE_WITH_CONVERSION_NODE,
		                              LOCTEXT("PinConnectFromEntry", "Create DynamicLink from Entry Node"));
	}

	// Allow wiring from Entry node to Selector Node
	if (OwningNodeA->IsA(UMGEdNode_Entry::StaticClass()) && OwningNodeB->IsA(UMGEdNode_Selector::StaticClass()))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_BREAK_OTHERS_A, LOCTEXT("PinConnectEntryToSelector", "Connect entry node to Selector."));
	}

	const UEdGraphPin* OutputPinA = MGEdNodeA->GetOutputPin();
	const UEdGraphPin* InputPinB  = MGEdNodeB->GetInputPin();
	if (!OutputPinA || !InputPinB || !MGEdNodeA->RuntimeNode)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("PinErrorNoPins", "Node is missing its input or output pin"));
	}

	FText ErrorMessage;
	if (!MGEdNodeA->RuntimeNode->CanCreateConnectionTo(MGEdNodeB->RuntimeNode, OutputPinA->LinkedTo.Num(), ErrorMessage))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, ErrorMessage);
	}

	if (!MGEdNodeB->RuntimeNode->CanCreateConnectionFrom(MGEdNodeA->RuntimeNode, InputPinB->LinkedTo.Num(), ErrorMessage))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, ErrorMessage);
	}

	return FPinConnectionResponse(CONNECT_RESPONSE_MAKE, LOCTEXT("PinConnect", "Connect nodes with Transition Input"));

}

bool UMontageGraphSchema::TryCreateConnection(UEdGraphPin* A, UEdGraphPin* B) const
{

	// We don't actually care about the pin, we want the node that is being dragged between
	UMGEdNode* NodeA = Cast<UMGEdNode>(A->GetOwningNode());
	UMGEdNode* NodeB = Cast<UMGEdNode>(B->GetOwningNode());

	// Check that this edge doesn't already exist
	for (const UEdGraphPin* TestPin : A->LinkedTo)
	{
		UEdGraphNode* ChildNode = TestPin->GetOwningNode();
		if (const UMGEdNode_Edge* EdNode_Edge = Cast<UMGEdNode_Edge>(ChildNode))
		{
			ChildNode = EdNode_Edge->GetEndNode();
		}

		if (ChildNode == NodeB)
		{
			return false;
		}
	}

	if (NodeA && NodeB)
	{
		const bool bModified = Super::TryCreateConnection(
			NodeA->GetOutputPin(), NodeB->GetInputPin());
		return bModified;
	}

	return false;
}

bool UMontageGraphSchema::CreateAutomaticConversionNodeAndConnections(UEdGraphPin* A, UEdGraphPin* B) const
{
	UMGEdNode* NodeA = Cast<UMGEdNode>(A->GetOwningNode());
	UMGEdNode* NodeB = Cast<UMGEdNode>(B->GetOwningNode());

	// Handle conversion from Selector to MontageGraph Nodes
	if (const UMGEdNode_Selector* SelectorNode = Cast<UMGEdNode_Selector>(A->GetOwningNode()))
	{
		if (NodeB && NodeB->GetInputPin())
		{
			
			return true;
		}
	}

	// Are nodes and pins all valid?
	if (!NodeA || !NodeA->GetOutputPin() || !NodeB || !NodeB->GetInputPin())
	{
		return false;
	}

	CreateEdgeConnection(A, B, NodeA, NodeB);

	return true;
}

FConnectionDrawingPolicy* UMontageGraphSchema::CreateConnectionDrawingPolicy(const int32 InBackLayerID, const int32 InFrontLayerID, const float InZoomFactor, const FSlateRect& InClippingRect, FSlateWindowElementList& InDrawElements, UEdGraph* InGraphObj) const
{
	return new FMontageGraphConnectionDrawingPolicy(InBackLayerID, InFrontLayerID, InZoomFactor, InClippingRect, InDrawElements, InGraphObj);
}

void UMontageGraphSchema::BreakNodeLinks(UEdGraphNode& TargetNode) const
{
	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "GraphEd_BreakNodeLinks", "Break Node Links"));
	Super::BreakNodeLinks(TargetNode);
}

void UMontageGraphSchema::BreakPinLinks(UEdGraphPin& TargetPin, const bool bSendsNodeNotification) const
{
	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "GraphEd_BreakPinLinks", "Break Pin Links"));
	Super::BreakPinLinks(TargetPin, bSendsNodeNotification);
}

void UMontageGraphSchema::BreakSinglePinLink(UEdGraphPin* SourcePin, UEdGraphPin* TargetPin) const
{
	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "GraphEd_BreakSinglePinLink", "Break Pin Link"));
	Super::BreakSinglePinLink(SourcePin, TargetPin);
}


static void CreateAndConnectNewReRouteNode(UEdGraphPin* FromPin, UEdGraphPin* ToPin, const FVector2D& GraphPosition)
{
	const UEdGraphNode* FromNode = FromPin->GetOwningNode();
	UEdGraph* EdGraph = FromNode->GetGraph();


	// Add the new reroute node and connect it 
	FMontageGraphSchemaAction_NewNode  Action;
	UEdGraphNode* NewEdNode = Action.PerformAction(EdGraph, FromPin, GraphPosition);
	if (NewEdNode)
	{
		const FName  PinName   = "Value";
		UEdGraphPin* InputPin  = NewEdNode->FindPin(PinName, EGPD_Input);
		UEdGraphPin* OutputPin = NewEdNode->FindPin(PinName, EGPD_Output);
		if (InputPin && OutputPin)
		{
			EdGraph->GetSchema()->CreateAutomaticConversionNodeAndConnections(FromPin, InputPin);
			EdGraph->GetSchema()->CreateAutomaticConversionNodeAndConnections(OutputPin, ToPin);
		}
	}
}

void UMontageGraphSchema::OnPinConnectionDoubleCicked(UEdGraphPin* PinA, UEdGraphPin * PinB, const FVector2D & GraphPosition) const
{
	CreateAndConnectNewReRouteNode(PinA, PinB, GraphPosition);
}


UEdGraphPin* UMontageGraphSchema::DropPinOnNode(UEdGraphNode* InTargetNode, const FName& InSourcePinName, const FEdGraphPinType& InSourcePin, EEdGraphPinDirection InSourcePinDirection) const
{
	const UMGEdNode* EdGraphNode = Cast<UMGEdNode>(InTargetNode);
	if (!EdGraphNode)
	{
		return nullptr;
	}

	switch (InSourcePinDirection)
	{
	case EGPD_Input:
		return EdGraphNode->GetOutputPin();
	case EGPD_Output:
		return EdGraphNode->GetInputPin();
	default:
		return nullptr;
	}
}

bool UMontageGraphSchema::SupportsDropPinOnNode(UEdGraphNode* InTargetNode, const FEdGraphPinType& InSourcePinType, EEdGraphPinDirection InSourcePinDirection, FText& OutErrorMessage) const
{
	return Cast<UMGEdNode>(InTargetNode) != nullptr;
}

bool UMontageGraphSchema::IsCacheVisualizationOutOfDate(const int32 InVisualizationCacheID) const
{
	return CurrentCacheRefreshID != InVisualizationCacheID;
}

int32 UMontageGraphSchema::GetCurrentVisualizationCacheID() const
{
	return CurrentCacheRefreshID;
}

void UMontageGraphSchema::ForceVisualizationCacheClear() const
{
	++CurrentCacheRefreshID;
}

void UMontageGraphSchema::GetGraphDisplayInformation(const UEdGraph& Graph, FGraphDisplayInfo& DisplayInfo) const
{
	Super::GetGraphDisplayInformation(Graph, DisplayInfo);
	DisplayInfo.Tooltip = LOCTEXT("DisplayInfo_Tooltip", "MontageGraph");
}

void UMontageGraphSchema::DroppedAssetsOnGraph(const TArray<FAssetData>& Assets, const FVector2D& GraphPosition, UEdGraph* Graph) const
{
	Super::DroppedAssetsOnGraph(Assets, GraphPosition, Graph);
	if (Graph != nullptr)
	{
		if (UAnimationAsset* AnimationAsset = FAssetData::GetFirstAsset<UAnimationAsset>(Assets))
		{
			SpawnNodeFromAsset(AnimationAsset, GraphPosition, Graph, nullptr);
		}
	}
}

void UMontageGraphSchema::DroppedAssetsOnNode(const TArray<FAssetData>& Assets, const FVector2D& GraphPosition, UEdGraphNode* Node) const
{
	Super::DroppedAssetsOnNode(Assets, GraphPosition, Node);

	UAnimationAsset* Asset = FAssetData::GetFirstAsset<UAnimationAsset>(Assets);
	UMGEdNode* GraphNode = Cast<UMGEdNode>(Node);
	if (Asset && GraphNode && GraphNode->RuntimeNode)
	{
		const FScopedTransaction Transaction(LOCTEXT("UpdateNodeWithAsset", "Updating Node with Asset"));
		GraphNode->Modify();
		GraphNode->GetSchema()->ForceVisualizationCacheClear();
		GraphNode->ReconstructNode();
	}
}

void UMontageGraphSchema::DroppedAssetsOnPin(const TArray<FAssetData>& Assets, const FVector2D& GraphPosition, UEdGraphPin* Pin) const
{
	UAnimationAsset* Asset = FAssetData::GetFirstAsset<UAnimationAsset>(Assets);

	if (Asset && Pin)
	{
		const FVector2D FixedOffset = GetFixedOffsetFromPin(Pin);
		SpawnNodeFromAsset(Asset, GraphPosition + FixedOffset, Pin->GetOwningNode()->GetGraph(), Pin);
	}
}

void UMontageGraphSchema::GetAssetsPinHoverMessage(const TArray<FAssetData>& Assets, const UEdGraphPin* HoverPin, FString& OutTooltipText, bool& bOutOkIcon) const
{
	Super::GetAssetsPinHoverMessage(Assets, HoverPin, OutTooltipText, bOutOkIcon);

	UAnimationAsset* Asset = FAssetData::GetFirstAsset<UAnimationAsset>(Assets);
	if (!Asset || !HoverPin)
	{
		OutTooltipText = TEXT("");
		bOutOkIcon = false;
		return;
	}

	const bool bDirectionMatch = IsHoverPinMatching(HoverPin);

	if (bDirectionMatch)
	{
		UEdGraphNode* OwningNode = HoverPin->GetOwningNode();
		if (UAnimMontage* Montage = Cast<UAnimMontage>(Asset))
		{
			bOutOkIcon = true;
			OutTooltipText = FText::Format(LOCTEXT("MontagesOnPin", "Connect Montage {0} in the Montage Graph to {1}"),
				FText::FromString(Asset->GetName()),
				OwningNode ? OwningNode->GetNodeTitle(ENodeTitleType::ListView) : FText::FromName(HoverPin->PinName)
			).ToString();
		}
		else if (UAnimSequence* Sequence = Cast<UAnimSequence>(Asset))
		{
			bOutOkIcon = true;
			OutTooltipText = FText::Format(LOCTEXT("SequencesOnPin", "Connect Sequence {0} in the Montage Graph to {1}"),
				FText::FromString(Asset->GetName()),
				OwningNode ? OwningNode->GetNodeTitle(ENodeTitleType::ListView) : FText::FromName(HoverPin->PinName)
			).ToString();
		}
	}
	else
	{
		bOutOkIcon = false;
		OutTooltipText = LOCTEXT("AssetPinHoverMessage_Fail", "Type or direction mismatch; must be wired to a Montage Graph node input").ToString();
	}
}

void UMontageGraphSchema::GetAssetsNodeHoverMessage(const TArray<FAssetData>& Assets, const UEdGraphNode* HoverNode, FString& OutTooltipText, bool& bOutOkIcon) const
{
	Super::GetAssetsNodeHoverMessage(Assets, HoverNode, OutTooltipText, bOutOkIcon);

	UAnimationAsset* Asset = FAssetData::GetFirstAsset<UAnimationAsset>(Assets);
	if ((Asset == nullptr) || (HoverNode == nullptr) || !HoverNode->IsA(UEdGraphNode::StaticClass()))
	{
		OutTooltipText = TEXT("");
		bOutOkIcon = false;
		return;
	}

	const bool bCanPlayAsset = SupportNodeClassForAsset(Asset->GetClass(), HoverNode);
	if (bCanPlayAsset)
	{
		bOutOkIcon = true;
		OutTooltipText = FText::Format(LOCTEXT("AssetNodeHoverMessage_Success", "Change node to play '{0}'"), FText::FromString(Asset->GetName())).ToString();
	}
	else
	{
		bOutOkIcon = false;
		OutTooltipText = FText::Format(LOCTEXT("AssetNodeHoverMessage_Fail", "Cannot play '{0}' on this node type"),  FText::FromString(Asset->GetName())).ToString();
	}
}

bool UMontageGraphSchema::CanDuplicateGraph(UEdGraph* InSourceGraph) const
{
	return false;
}

int32 UMontageGraphSchema::GetNodeSelectionCount(const UEdGraph* Graph) const
{
	if (Graph)
	{
		const TSharedPtr<SGraphEditor> GraphEditorPtr = SGraphEditor::FindGraphEditorForGraph(Graph);
		if (GraphEditorPtr.IsValid())
		{
			return GraphEditorPtr->GetNumberOfSelectedNodes();
		}
	}

	return 0;
}

TSharedPtr<FEdGraphSchemaAction> UMontageGraphSchema::GetCreateCommentAction() const
{
	return TSharedPtr<FEdGraphSchemaAction>(static_cast<FEdGraphSchemaAction*>(new FMontageGraphSchemaAction_AddComment));
}

void UMontageGraphSchema::SpawnNodeFromAsset(UAnimationAsset* Asset, const FVector2D& GraphPosition, UEdGraph* Graph, UEdGraphPin* PinIfAvailable)
{
	check(Graph);
	check(Graph->GetSchema()->IsA(UMontageGraphSchema::StaticClass()));
	check(Asset);

	const bool bDirectionMatch = (PinIfAvailable == nullptr) || IsHoverPinMatching(PinIfAvailable);
	if (bDirectionMatch)
	{
		UClass* NewNodeClass = GetNodeClassForAnimAsset(Asset, Graph);
		UClass* NewRuntimeClass = GetRuntimeClassForAnimAsset(Asset, Graph);
		if (NewNodeClass && NewRuntimeClass)
		{
			UMGEdNode* NewNode = NewObject<UMGEdNode>(Graph, NewNodeClass);
			NewNode->RuntimeNode = NewObject<UMGNode>(NewNode, NewRuntimeClass);

			FMontageGraphSchemaAction_NewNode Action;
			Action.NodeTemplate = NewNode;
			Action.PerformAction(Graph, PinIfAvailable, GraphPosition);
		}
	}
}

UClass* UMontageGraphSchema::GetNodeClassForAnimAsset(const UAnimationAsset* Asset, const UEdGraph* Graph)
{
	if (Asset->GetClass()->IsChildOf(UAnimMontage::StaticClass()))
	{
		return UMGEdNode::StaticClass();
	}

	if (Asset->GetClass()->IsChildOf(UAnimSequence::StaticClass()))
	{
		return UMGEdNode::StaticClass();
	}

	return nullptr;
}

UClass* UMontageGraphSchema::GetRuntimeClassForAnimAsset(const UAnimationAsset* Asset, const UEdGraph* Graph)
{
	// No node is spawned from a dropped asset yet.
	return nullptr;
}

bool UMontageGraphSchema::SupportNodeClassForAsset(UClass* AssetClass, const UEdGraphNode* InGraphNode)
{
	return false;
}

void UMontageGraphSchema::CreateEdgeConnection(UEdGraphPin* PinA, UEdGraphPin* PinB, const UMGEdNode* OwningNodeA, const UMGEdNode* OwningNodeB) const
{
	const FVector2D InitPos((OwningNodeA->NodePosX + OwningNodeB->NodePosX) / 2, (OwningNodeA->NodePosY + OwningNodeB->NodePosY) / 2);
	FMontageGraphSchemaAction_NewEdge Action;

	// A fresh edge is a Link: no condition until the author picks a rule in its details.
	Action.NodeTemplate  = NewObject<UMGEdNode_Edge>(OwningNodeA->GetGraph());
	UMGEdge* RuntimeEdge = NewObject<UMGEdge>(Action.NodeTemplate, UMGEdge::StaticClass());
	Action.NodeTemplate->TransitionType = ELinkTransitionRule::Link;
	Action.NodeTemplate->SetRuntimeEdge(RuntimeEdge);
	Action.PerformAction(OwningNodeA->GetGraph(), PinB, InitPos, true);
	// Always create connections from node A to B, don't allow adding in reverse
	Action.NodeTemplate->CreateConnections(OwningNodeA, OwningNodeB);
}

bool UMontageGraphSchema::IsHoverPinMatching(const UEdGraphPin* InHoverPin)
{
	check(InHoverPin);

	const bool bIsValidName = InHoverPin->PinName == UMontageGraphPinNames::PinName_In ||
		InHoverPin->PinName == UMontageGraphPinNames::PinName_Out;

	return (InHoverPin->Direction == EGPD_Input || InHoverPin->Direction == EGPD_Output) && bIsValidName;
}

FVector2D UMontageGraphSchema::GetFixedOffsetFromPin(const UEdGraphPin* InHoverPin)
{
	// If don't have access to bounding information for node, using fixed offset that should work for most cases.
	// Start at 450.f, and is further refined based on SlateNode bounding info is available
	const FVector2D FixedOffset(450.0f, 0.f);
	const FVector2D DesiredSize(15.f, 15.f);
	return DesiredSize + FixedOffset;
}

#undef LOCTEXT_NAMESPACE
