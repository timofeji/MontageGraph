// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "MGEdNode_Edge.h"

#include "MontageGraphEditorTypes.h"

#include "MGEdNode.h"
#include "MGEdNode_Selector.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "Kismet2/CompilerResultsLog.h"

UMGEdNode_Edge::UMGEdNode_Edge()
{
}

FLinearColor UMGEdNode_Edge::GetEdgeColor()
{
	return EdgeColor;
}

void UMGEdNode_Edge::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	FProperty* ChangedProperty = PropertyChangedEvent.Property;

	if (ChangedProperty)
	{
		// Evaluation mode
		if (ChangedProperty->GetFName() == GET_MEMBER_NAME_STRING_CHECKED(UMGEdNode_Edge, TransitionType))
		{
			// The old edge is left to the GC rather than marked garbage: the transaction still holds it,
			// and an undo of this change puts it straight back.
			//
			// Every enumerator explicitly, including the retired ones.  This used to hand the two
			// deprecated rules — and any enumerator added later that somebody forgot to wire up —
			// to a `default:` arm that silently built a Combo edge.
			switch (TransitionType)
			{
			case ELinkTransitionRule::Tag:
				RuntimeEdge = NewObject<UMGEdge_Tag>(this, UMGEdge_Tag::StaticClass());
				break;
			case ELinkTransitionRule::Combo:      // retired — was a duplicate of TagQuery
			case ELinkTransitionRule::TagQuery:
				RuntimeEdge = NewObject<UMGEdge_TagQuery>(this, UMGEdge_TagQuery::StaticClass());
				break;
			case ELinkTransitionRule::GameplayEffectQuery:  // retired — abstract, never walkable
			case ELinkTransitionRule::StackCount:
				RuntimeEdge = NewObject<UMGEdge_StackCount>(this, UMGEdge_StackCount::StaticClass());
				break;
			case ELinkTransitionRule::Link:
				RuntimeEdge = NewObject<UMGEdge>(this, UMGEdge::StaticClass());
				break;
			default:
				// A new enumerator nobody wired up.  A bare UMGEdge compiles to EMGEdgeKind::Never,
				// so the edge is inert rather than quietly behaving like some other rule.
				RuntimeEdge = NewObject<UMGEdge>(this, UMGEdge::StaticClass());
				break;
			}

			RuntimeEdge->SetFlags(RF_Transactional);
			ReconstructNode();
		}
	}
}

void UMGEdNode_Edge::PostLoad()
{
	Super::PostLoad();

	// An edge drawn before Link existed was saved with the zero value, Combo, over a plain UMGEdge:
	// show it as what it is.  Display only: RuntimeEdge, and so the compiled graph, is untouched.
	if (TransitionType == ELinkTransitionRule::Combo && RuntimeEdge && RuntimeEdge->GetClass() == UMGEdge::StaticClass())
	{
		TransitionType = ELinkTransitionRule::Link;
	}
}

bool UMGEdNode_Edge::DoesEditAffectTopology(const FPropertyChangedEvent& PropertyChangedEvent) const
{
	return PropertyChangedEvent.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(UMGEdNode_Edge, EdgeColor);
}

void UMGEdNode_Edge::SetRuntimeEdge(UMGEdge* InEdge)
{
	RuntimeEdge = InEdge;
	UpdateCachedIcon();
}

void UMGEdNode_Edge::CreateConnections(const UMGEdNode* Start, const UMGEdNode* End)
{
	CreateBaseConnections(Start, End);
}

void UMGEdNode_Edge::CreateBaseConnections(const UMGEdNode* Start, const UMGEdNode* End)
{
	if (!Pins.IsValidIndex(1) || !Start || !End || !Start->GetOutputPin() || !End->GetInputPin())
	{
		return;
	}

	Pins[0]->Modify();
	Pins[0]->LinkedTo.Empty();

	Start->GetOutputPin()->Modify();
	Pins[0]->MakeLinkTo(Start->GetOutputPin());

	// This to next
	Pins[1]->Modify();
	Pins[1]->LinkedTo.Empty();

	End->GetInputPin()->Modify();
	Pins[1]->MakeLinkTo(End->GetInputPin());
}

/** The node on the far side of one of the edge's two pins, if it is wired. */
static UMGEdNode* GetLinkedNode(const TArray<UEdGraphPin*>& Pins, const int32 PinIndex)
{
	const UEdGraphPin* Pin = Pins.IsValidIndex(PinIndex) ? Pins[PinIndex] : nullptr;
	const UEdGraphPin* LinkedTo = Pin && Pin->LinkedTo.Num() > 0 ? Pin->LinkedTo[0] : nullptr;
	return LinkedTo ? Cast<UMGEdNode>(LinkedTo->GetOwningNode()) : nullptr;
}

UMGEdNode* UMGEdNode_Edge::GetStartNode() const
{
	return GetLinkedNode(Pins, 0);
}

UMGEdNode* UMGEdNode_Edge::GetEndNode() const
{
	return GetLinkedNode(Pins, 1);
}

void UMGEdNode_Edge::AllocateDefaultPins()
{
	UEdGraphPin* Inputs = CreatePin(EGPD_Input, UMontageGraphPinNames::PinCategory_Edge, FName(), TEXT("In"));
	Inputs->bHidden = true;
	UEdGraphPin* Outputs = CreatePin(EGPD_Output, UMontageGraphPinNames::PinCategory_Edge, FName(), TEXT("Out"));
	Outputs->bHidden = true;
}

void UMGEdNode_Edge::PrepareForCopying()
{
	if (RuntimeEdge)
	{
		RuntimeEdge->Rename(nullptr, this, REN_DontCreateRedirectors | REN_DoNotDirty);
	}
}

FText UMGEdNode_Edge::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return FText();
}

void UMGEdNode_Edge::PinConnectionListChanged(UEdGraphPin* Pin)
{
	if (Pin->LinkedTo.Num() == 0)
	{
		// Transitions must always have an input and output connection
		Modify();

		// Our parent graph will have our graph in SubGraphs so needs to be modified to record that.
		if (UEdGraph* ParentGraph = GetGraph())
		{
			ParentGraph->Modify();
		}

		DestroyNode();
	}
}

void UMGEdNode_Edge::ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const
{
	// Not Super: the base check is for RuntimeNode, which edges never have.
	if (RuntimeEdge == nullptr)
	{
		MessageLog.Error(TEXT("The link from @@ to @@ has no runtime edge and will not compile. Delete it and draw it again."),
		                 GetStartNode(), GetEndNode());
	}
}

void UMGEdNode_Edge::UpdateCachedIcon()
{
	if (!RuntimeEdge)
	{
		CachedIcon = nullptr;
		return;
	}
}

UTexture2D* UMGEdNode_Edge::GetCachedIconTexture() const
{
	return !CachedIcon.IsNull() ? CachedIcon.LoadSynchronous() : nullptr;
}
