// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "SMGNode.h"
#include "SCommentBubble.h"
#include "SGraphPin.h"
#include "GraphEditorSettings.h"
#include "IDocumentation.h"
#include "MontageGraphEditorStyle.h"
#include "SGraphPanel.h"
#include "Graph/EdNodes/MGEdNode.h"
#include "MontageGraph/Nodes/MGNode.h"

namespace MGNodeWidget
{
	/** Lights up (or stops lighting up) every wire leaving Node while the cursor rests on it. */
	static void SetOutgoingWiresHovered(const UEdGraphNode* Node, const TSharedPtr<SGraphPanel>& Panel, const bool bHovered)
	{
		const UMGEdNode* MGNode = Cast<UMGEdNode>(Node);
		const UEdGraphPin* Out = MGNode ? MGNode->GetOutputPin() : nullptr;
		if (Out == nullptr || !Panel.IsValid())
		{
			return;
		}

		for (UEdGraphPin* Target : Out->LinkedTo)
		{
			if (bHovered)
			{
				Panel->AddPinToHoverSet(Target);
			}
			else
			{
				Panel->RemovePinFromHoverSet(Target);
			}
		}
	}
}

void SMGNode::Construct(const FArguments& InArgs, UMGEdNode* InNode)
{
	check(InNode);
	GraphNode = InNode;
	ContentPadding = InArgs._ContentPadding;
	ContentInternalPadding = InArgs._ContentInternalPadding;
	PinSize = InArgs._PinSize;
	PinPadding = InArgs._PinPadding;
	bDrawVerticalPins = InArgs._DrawVerticalPins;
	bDrawHorizontalPins = InArgs._DrawHorizontalPins;
	UpdateGraphNode();
	SetCursor(EMouseCursor::CardinalCross);
}

void SMGNode::UpdateGraphNode()
{
	// A rebuild starts from nothing: forget the pin widgets and boxes of the previous build.
	InputPins.Empty();
	OutputPins.Empty();
	LeftNodeBox.Reset();
	RightNodeBox.Reset();

	const TSharedRef<SNodeTitle> TitleText = SNew(SNodeTitle, GraphNode);
	TSharedPtr<SErrorText> ErrorBadge;

	// The label card in the middle of the node: error badge, node-type icon, then the editable
	// title above the plain one.
	const TSharedRef<SWidget> LabelCard = SNew(SBorder)
		.BorderImage(FMontageGraphEditorStyle::Get().GetBrush("Graph.Node.ColorSpill"))
		.BorderBackgroundColor(FLinearColor(0.6f, 0.6f, 0.6f))
		.HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(5.0f)
		.Visibility(EVisibility::SelfHitTestInvisible)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SAssignNew(ErrorBadge, SErrorText)
				.BackgroundColor(this, &SMGNode::GetErrorColor)
				.ToolTipText(this, &SMGNode::GetErrorMsgToolTip)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SImage).Image(GetNameIcon())
			]
			+ SHorizontalBox::Slot().Padding(FMargin(4.0f, 0.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					CreateTitleWidget(TitleText)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					TitleText
				]
			]
		];

	ContentScale.Bind(this, &SGraphNode::GetContentScale);

	// The output pin fills the whole body, so a wire can be dragged out from anywhere on the node;
	// the label card floats above it and lets the clicks through.
	GetOrAddSlot(ENodeZone::Center).HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(SBorder)
		.BorderImage(GetNodeBodyBrush()).Padding(0)
		.BorderBackgroundColor(this, &SGraphNode::GetNodeTitleColor)
		[
			SNew(SOverlay)
			+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)
			[
				SAssignNew(RightNodeBox, SVerticalBox)
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(10.0f)
			[
				LabelCard
			]
		]
	];

	// The badge the last compile left on the node (UMontageEdGraph::ReportCompileResults).
	UpdateErrorInfo();
	ErrorReporting = ErrorBadge;
	ErrorReporting->SetError(ErrorMsg);
	CreatePinWidgets();
}

void SMGNode::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	MGNodeWidget::SetOutgoingWiresHovered(GraphNode, GetOwnerPanel(), true);
	SGraphNode::OnMouseEnter(MyGeometry, MouseEvent);
}

void SMGNode::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	MGNodeWidget::SetOutgoingWiresHovered(GraphNode, GetOwnerPanel(), false);
	SGraphNode::OnMouseLeave(MouseEvent);
}

/** The node's single output pin: a tinted border with no label or value that brightens under the cursor. */
class SMGNodePin : public SGraphPin
{
public:
	SLATE_BEGIN_ARGS(SMGNodePin) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraphPin* InPin);

protected:
	virtual TSharedRef<SWidget> GetDefaultValueWidget() override;
	virtual FSlateColor GetPinColor() const override;

	const FSlateBrush* GetPinBorder() const;
};

void SMGNodePin::Construct(const FArguments& InArgs, UEdGraphPin* InPin)
{
	check(InPin != nullptr && InPin->GetSchema() != nullptr);
	GraphPinObj = InPin;
	bShowLabel = true;
	SetCursor(EMouseCursor::Default);

	SBorder::Construct(SBorder::FArguments()
		.BorderImage(this, &SMGNodePin::GetPinBorder).BorderBackgroundColor(this, &SMGNodePin::GetPinColor)
		.OnMouseButtonDown(this, &SMGNodePin::OnPinMouseDown).Cursor(this, &SMGNodePin::GetPinCursor));
}

TSharedRef<SWidget> SMGNodePin::GetDefaultValueWidget()
{
	return SNew(STextBlock);
}

const FSlateBrush* SMGNodePin::GetPinBorder() const
{
	const TCHAR* BrushName = IsHovered() ? TEXT("Graph.Node.Pin.BackgroundHovered") : TEXT("Graph.Node.Pin.Background");
	return FMontageGraphEditorStyle::Get().GetBrush(BrushName);
}

FSlateColor SMGNodePin::GetPinColor() const
{
	const UEdGraphPin* Pin = GetPinObj();
	if (Pin == nullptr || Pin->IsPendingKill())
	{
		return FLinearColor::White;
	}
	if (bIsDiffHighlighted)
	{
		return FLinearColor(0.9f, 0.2f, 0.15f);
	}
	if (Pin->bOrphanedPin)
	{
		return FLinearColor::Red;
	}

	const UEdGraphSchema* Schema = Pin->GetSchema();
	if (Schema == nullptr)
	{
		return FLinearColor::White;
	}

	// Pins of disabled, unrelated or read-only nodes draw at half opacity.
	const UEdGraphNode* Owner = Pin->GetOwningNode();
	const bool bDimmed = !IsEditingEnabled() || !Owner->IsNodeEnabled() || Owner->IsDisplayAsDisabledForced() || Owner->IsNodeUnrelated();
	const FLinearColor TypeColor = Schema->GetPinTypeColor(Pin->PinType);
	return bDimmed ? TypeColor.CopyWithNewOpacity(TypeColor.A * 0.5f) : TypeColor * PinColorModifier;
}

void SMGNode::CreatePinWidgets()
{
	const UMGEdNode* EdNode = CastChecked<UMGEdNode>(GraphNode);
	if (UEdGraphPin* Out = EdNode->GetOutputPin(); Out != nullptr && !Out->bHidden)
	{
		AddPin(SNew(SMGNodePin, Out));
	}
}

void SMGNode::AddPin(const TSharedRef<SGraphPin>& PinToAdd)
{
	PinToAdd->SetOwner(SharedThis(this));
	RightNodeBox->AddSlot().FillHeight(1.0f).HAlign(HAlign_Fill).VAlign(VAlign_Fill)
	[
		PinToAdd
	];
	OutputPins.Add(PinToAdd);
}

bool SMGNode::IsNameReadOnly() const
{
	const UMGEdNode* EdNode = CastChecked<UMGEdNode>(GraphNode);
	return !EdNode->RuntimeNode->IsNameEditable() || SGraphNode::IsNameReadOnly();
}

const FSlateBrush* SMGNode::GetShadowBrush(bool bSelected) const
{
	return bSelected
		       ? FMontageGraphEditorStyle::Get().GetBrush(TEXT("MontageGraph.Node.ActiveShadow"))
		       : FMontageGraphEditorStyle::Get().GetBrush(TEXT("MontageGraph.Node.Shadow"));
}

const FSlateBrush* SMGNode::GetNodeBodyBrush() const
{
	return FMontageGraphEditorStyle::Get().GetBrush(TEXT("MontageGraph.Node.Body"));
}

FSlateColor SMGNode::GetNodeTitleColor() const
{
	if (const UMGEdNode* MyNode = CastChecked<UMGEdNode>(GraphNode))
	{
		return MyNode->GetBackgroundColor();
	}

	return GraphNode->IsDeprecated() ? FLinearColor::Red : GetNodeObj()->GetNodeTitleColor();
}

const FSlateBrush* SMGNode::GetNameIcon() const
{
	if (UMGEdNode* MGGraphEdNode = Cast<UMGEdNode>(GraphNode))
	{
		FLinearColor OutColor;
		return MGGraphEdNode->GetIconAndTint(OutColor).GetIcon();
	}

	return FMontageGraphEditorStyle::Get().GetBrush(TEXT("MontageGraph.Icon"));
}

const bool SMGNode::IsTitleVisible() const
{
	return true;
}
