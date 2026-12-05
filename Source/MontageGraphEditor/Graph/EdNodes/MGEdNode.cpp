// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MGEdNode.h"
#include "MontageGraphDebugger.h"
#include "MontageGraphEditorTypes.h"
#include "MontageGraph/Nodes/MGNode.h"
#include "MontageGraphEditorSettings.h"
#include "Graph/MontageEdGraph.h"
#include "Graph/Slate/SMGNode.h"

UMGEdNode::UMGEdNode()
{
}

UEdGraphPin* UMGEdNode::GetInputPin() const
{
	if (Pins.Num() == 0)
	{
		return nullptr;
	}

	return Pins[0];
}

UEdGraphPin* UMGEdNode::GetOutputPin() const
{
	for (UEdGraphPin* Pin : Pins)
	{
		if (Pin->Direction == EGPD_Output)
		{
			return Pin;
		}
	}

	return nullptr;
}

FLinearColor UMGEdNode::GetBackgroundColor() const
{

	if (!RuntimeNode)
	{
		return FLinearColor::Red;
	}

	const UMontageGraphEditorSettings* Settings   = GetDefault<UMontageGraphEditorSettings>();
	FLinearColor                       FinalColor = GetNodeTitleColor();

	const UMontageEdGraph* MGEdGraph = Cast<UMontageEdGraph>(GetGraph());
	const TSharedPtr<FMontageGraphDebugger> Debugger = MGEdGraph ? MGEdGraph->Debugger.Pin() : TSharedPtr<FMontageGraphDebugger>();
	if (Debugger && Debugger->IsDebuggerReady())
	{
		FinalColor = (Debugger->SelectedNode == RuntimeNode)
						 ? Settings->DebugSelectedColor
						 : RuntimeNode->GetBackgroundColor();
	}



	return FinalColor;
}

void UMGEdNode::AllocateDefaultPins()
{
	CreatePin(EGPD_Input, UMontageGraphPinNames::PinCategory_Transition, UMontageGraphPinNames::PinName_In);
	CreatePin(EGPD_Output, UMontageGraphPinNames::PinCategory_Transition, UMontageGraphPinNames::PinName_Out);
}

void UMGEdNode::PrepareForCopying()
{
	if (RuntimeNode)
	{
		RuntimeNode->Rename(nullptr, this, REN_DontCreateRedirectors | REN_DoNotDirty);
	}
}

FText UMGEdNode::GetNodeTitle(const ENodeTitleType::Type TitleType) const
{
	if (!RuntimeNode)
	{
		return Super::GetNodeTitle(TitleType);
	}

	return RuntimeNode->GetNodeTitle();
}

void UMGEdNode::AutowireNewNode(UEdGraphPin* FromPin)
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


void UMGEdNode::UpdateWireConnectionParams(FConnectionParams& Params)
{
	const UMontageGraphEditorSettings* Settings  = GetDefault<UMontageGraphEditorSettings>();
	const UMontageEdGraph*        EdGraph = Cast<UMontageEdGraph>(GetGraph());
	if (const TSharedPtr<FMontageGraphDebugger> Debugger = EdGraph ? EdGraph->Debugger.Pin() : TSharedPtr<FMontageGraphDebugger>())
	{
		if (Debugger->SelectedNodes.Contains(this))
		{
			Params.WireColor = Settings->DebugSelectedColor;
			Params.bDrawBubbles = true;
		}

	}
}

void UMGEdNode::ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const
{
	if (RuntimeNode == nullptr)
	{
		MessageLog.Error(TEXT("@@ has no runtime node and will not compile. Delete it and add it again."), this);
	}
}

void UMGEdNode::PostEditUndo()
{
	Super::PostEditUndo();
}

void UMGEdNode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The details panel no longer escalates every edit to a topology rebuild, so the nodes whose
	// properties feed the compiled table ask for one here.  Typed outer: see UMGEdNode_Montage::MarkStale.
	if (DoesEditAffectTopology(PropertyChangedEvent))
	{
		if (UMontageEdGraph* Graph = GetTypedOuter<UMontageEdGraph>())
		{
			Graph->ScheduleRebuild(EMGRebuildScope::Topology);
		}
	}
}

