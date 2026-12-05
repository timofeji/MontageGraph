// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphConnectionDrawingPolicy.h"
#include "MontageEdGraph.h"
#include "SGraphNode.h"
#include "SGraphPin.h"
#include "EdNodes/MGEdNode.h"
#include "EdNodes/MGEdNode_Edge.h"

FMontageGraphConnectionDrawingPolicy::FMontageGraphConnectionDrawingPolicy(
	const int32 InBackLayerID, const int32 InFrontLayerID, const float ZoomFactor, const FSlateRect& InClippingRect,
	FSlateWindowElementList& InDrawElements, UEdGraph* InGraphObj)
	: FConnectionDrawingPolicy(InBackLayerID, InFrontLayerID, ZoomFactor, InClippingRect, InDrawElements)
	  , GraphObj(InGraphObj)
{
	MGEdGraph = Cast<UMontageEdGraph>(GraphObj);
}

void FMontageGraphConnectionDrawingPolicy::DetermineWiringStyle(UEdGraphPin*       OutputPin, UEdGraphPin* InputPin,
                                                                FConnectionParams& Params)
{
	Params.AssociatedPin1 = OutputPin;
	Params.AssociatedPin2 = InputPin;
	Params.WireThickness  = 1.5f;


	if (MGEdGraph && InputPin)
	{
		FLinearColor BaseWireColor(1.00f, 1.00f, 1.00f, 0.43f);
		Params.WireColor = BaseWireColor;
		if (UMGEdNode_Edge* Edge = Cast<UMGEdNode_Edge>(InputPin->GetOwningNode()))
		{
			Params.WireColor   = Edge->GetEdgeColor();
			Params.WireColor.A = BaseWireColor.A;
		}

		if (UMGEdNode* MGEdNode = Cast<UMGEdNode>(InputPin->GetOwningNode()))
		{
			MGEdNode->UpdateWireConnectionParams(Params);
		}
	}

	if (HoveredPins.Num() > 0)
	{
		ApplyHoverDeemphasis(OutputPin, InputPin, Params.WireThickness, Params.WireColor);
	}
}


void FMontageGraphConnectionDrawingPolicy::BuildPinToPinWidgetMap(
	TMap<TSharedRef<SWidget>, FArrangedWidget>& InPinGeometries)
{
	FConnectionDrawingPolicy::BuildPinToPinWidgetMap(InPinGeometries);

	for (const TPair<TSharedRef<SWidget>, FArrangedWidget>& Entry : InPinGeometries)
	{
		const TSharedPtr<SGraphPin> PinWidget = StaticCastSharedRef<SGraphPin>(Entry.Key);
		if (const UEdGraphPin* Pin = PinWidget->GetPinObj())
		{
			MapSubPinsToParentWidget(*Pin, PinWidget);
		}
	}
}

void FMontageGraphConnectionDrawingPolicy::MapSubPinsToParentWidget(const UEdGraphPin& Parent, const TSharedPtr<SGraphPin>& ParentWidget)
{
	// Sub-pins of a split pin usually have no widget of their own; their wires start at the parent's.
	for (UEdGraphPin* SubPin : Parent.SubPins)
	{
		const TSharedPtr<SGraphPin>* OwnWidget = PinToPinWidgetMap.Find(SubPin);
		const TSharedPtr<SGraphPin> Widget = OwnWidget ? *OwnWidget : ParentWidget;
		PinToPinWidgetMap.Add(SubPin, Widget);
		MapSubPinsToParentWidget(*SubPin, Widget);
	}
}

void FMontageGraphConnectionDrawingPolicy::Draw(TMap<TSharedRef<SWidget>, FArrangedWidget>& InPinGeometries,
                                                FArrangedChildren& ArrangedNodes)
{
	// Node -> index into ArrangedNodes, so DetermineLinkGeometry can find an edge's end nodes.
	NodeWidgetMap.Reset();
	for (int32 Index = 0; Index < ArrangedNodes.Num(); ++Index)
	{
		const SGraphNode& NodeWidget = static_cast<const SGraphNode&>(ArrangedNodes[Index].Widget.Get());
		NodeWidgetMap.Add(NodeWidget.GetNodeObj(), Index);
	}

	PinGeometries = &InPinGeometries;

	BuildPinToPinWidgetMap(InPinGeometries);

	DrawPinGeometries(InPinGeometries, ArrangedNodes);
}

void FMontageGraphConnectionDrawingPolicy::DrawPreviewConnector(const FGeometry& PinGeometry,
                                                                const FVector2f& StartPoint, const FVector2f& EndPoint,
                                                                UEdGraphPin* Pin)
{
	FConnectionParams Params;
	DetermineWiringStyle(Pin, nullptr, /*inout*/ Params);

	if (Pin->Direction == EGPD_Output)
	{
		Params.bDrawBubbles = true;
		DrawSplineWithArrow(FGeometryHelper::FindClosestPointOnGeom(PinGeometry, EndPoint), EndPoint, Params);
	}
	else
	{
		DrawSplineWithArrow(FGeometryHelper::FindClosestPointOnGeom(PinGeometry, StartPoint), StartPoint, Params);
	}
}



void FMontageGraphConnectionDrawingPolicy::DrawPinGeometries(TMap<TSharedRef<SWidget>, FArrangedWidget>& InPinGeometries, FArrangedChildren& ArrangedNodes)
{
	// Wires are drawn once, from their output end.
	for (const TPair<TSharedRef<SWidget>, FArrangedWidget>& Entry : InPinGeometries)
	{
		TSharedRef<SWidget> SourceRef = Entry.Key;
		SGraphPin& SourceWidget = static_cast<SGraphPin&>(SourceRef.Get());
		UEdGraphPin* Source = SourceWidget.GetPinObj();
		if (Source == nullptr || Source->Direction != EGPD_Output)
		{
			continue;
		}

		for (UEdGraphPin* Target : Source->LinkedTo)
		{
			FArrangedWidget* From = nullptr;
			FArrangedWidget* To = nullptr;
			DetermineLinkGeometry(ArrangedNodes, SourceRef, Source, Target, From, To);
			if (From == nullptr || To == nullptr || IsConnectionCulled(*From, *To))
			{
				continue;
			}

			FConnectionParams Params;
			DetermineWiringStyle(Source, Target, Params);

			// Faint when both ends are faded out.
			const TSharedPtr<SGraphPin>* TargetWidget = PinToPinWidgetMap.Find(Target);
			const bool bTargetFaded = TargetWidget != nullptr && TargetWidget->IsValid() && (*TargetWidget)->AreConnectionsFaded();
			if (bTargetFaded && SourceWidget.AreConnectionsFaded())
			{
				Params.WireColor.A = 0.2f;
			}

			DrawSplineWithArrow(From->Geometry, To->Geometry, Params);
		}
	}
}

void FMontageGraphConnectionDrawingPolicy::DrawSplineWithArrow(const FVector2f& StartPoint, const FVector2f& EndPoint,
                                                               const FConnectionParams& Params)
{
	// bUserFlag1 indicates that we need to reverse the direction of connection (used by debugger)
	const FVector2f& P0 = Params.bUserFlag1 ? EndPoint : StartPoint;
	const FVector2f& P1 = Params.bUserFlag1 ? StartPoint : EndPoint;

	Internal_DrawLineWithArrow(P0, P1, Params);
}

void FMontageGraphConnectionDrawingPolicy::Internal_DrawLineWithArrow(const FVector2f&         StartPoint,
                                                                      const FVector2f&         EndPoint,
                                                                      const FConnectionParams& Params)
{
	const FVector2f Dir = (EndPoint - StartPoint).GetSafeNormal();
	const FVector2f CardinalDir = FMath::Abs(Dir.X) > FMath::Abs(Dir.Y)
		                              ? FVector2f(FMath::Sign(Dir.X), 0.f)
		                              : FVector2f(0.f, FMath::Sign(Dir.Y));

	const FVector2f Mid = CardinalDir * LineSeparationAmount * ZoomFactor;
	const FVector2f P2  = StartPoint + Mid;
	const FVector2f P3  = EndPoint - Mid;

	// Draw a line/spline
	DrawConnection(WireLayerID, StartPoint, P2, Params);
	DrawConnection(WireLayerID, P2, P3, Params);
	DrawConnection(WireLayerID, P3, EndPoint, Params);


	// Draw pin type
	const FSlateBrush* BrushToDraw = ArrowImage;
	const FVector2f EndImgDrawPos = EndPoint - .5f * BrushToDraw->ImageSize * ZoomFactor;
	const float AngleInRadians = static_cast<float>(FMath::Atan2(CardinalDir.Y, CardinalDir.X));
	
	if (Params.AssociatedPin2)
	{
		FSlateDrawElement::MakeRotatedBox(
			DrawElementsList,
			ArrowLayerID + 5,
			FPaintGeometry(EndImgDrawPos, BrushToDraw->ImageSize * ZoomFactor, ZoomFactor),
			BrushToDraw,
			ESlateDrawEffect::None,
			AngleInRadians,
			TOptional<FVector2f>(),
			FSlateDrawElement::RelativeToElement,
			Params.WireColor
		);
	}
}

FVector2f FMontageGraphConnectionDrawingPolicy::FindClosestEdgeMidpointOnGeometry(const FGeometry& StartGeom, const FVector2f SeedPoint)
{
	// Midpoints of the left, bottom, right and top edges; on a tie the earlier one wins.
	const FVector2f Size   = StartGeom.GetDrawSize();
	const FVector2f Origin = FVector2f(StartGeom.AbsolutePosition);
	const FVector2f Midpoints[4] = {
		Origin + FVector2f(0.0f, 0.5f * Size.Y),
		Origin + FVector2f(0.5f * Size.X, Size.Y),
		Origin + FVector2f(Size.X, 0.5f * Size.Y),
		Origin + FVector2f(0.5f * Size.X, 0.0f),
	};

	int32 Nearest = 0;
	for (int32 Side = 1; Side < UE_ARRAY_COUNT(Midpoints); ++Side)
	{
		if (FVector2f::DistSquared(Midpoints[Side], SeedPoint) < FVector2f::DistSquared(Midpoints[Nearest], SeedPoint))
		{
			Nearest = Side;
		}
	}
	return Midpoints[Nearest];
}

void FMontageGraphConnectionDrawingPolicy::DrawSplineWithArrow(const FGeometry& StartGeom, const FGeometry& EndGeom,
                                                               const FConnectionParams& Params)
{
	// Each end sits on the edge midpoint of its box nearest to the point halfway between the two box centers.
	const FVector2f Halfway = 0.5f * (FGeometryHelper::CenterOf(StartGeom) + FGeometryHelper::CenterOf(EndGeom));
	DrawSplineWithArrow(FindClosestEdgeMidpointOnGeometry(StartGeom, Halfway), FindClosestEdgeMidpointOnGeometry(EndGeom, Halfway), Params);
}

FVector2f FMontageGraphConnectionDrawingPolicy::ComputeSplineTangent(const FVector2f& Start,
                                                                     const FVector2f& End) const
{
	const FVector2f Delta = End - Start;
	const FVector2f NormDelta = Delta.GetSafeNormal();

	return NormDelta;
}

void FMontageGraphConnectionDrawingPolicy::DetermineLinkGeometry(FArrangedChildren&   ArrangedNodes,
                                                                 TSharedRef<SWidget>& OutputPinWidget,
                                                                 UEdGraphPin*         OutputPin, UEdGraphPin* InputPin,
                                                                 FArrangedWidget*&    StartWidgetGeometry,
                                                                 FArrangedWidget*&    EndWidgetGeometry)
{
	if (const TSharedPtr<SGraphPin>* OutputWidgetPtr = PinToPinWidgetMap.Find(OutputPin))
	{
		StartWidgetGeometry = PinGeometries->Find((*OutputWidgetPtr).ToSharedRef());
	}

	UEdGraphNode* InputNode = InputPin ? InputPin->GetOwningNode() : nullptr;
	if (!InputNode)
	{
		return;
	}

	// Since our "input" pins are hidden, we wire to the output pin geometry instead
	if (InputNode->Pins.IsValidIndex(1))
	{
		if (const TSharedPtr<SGraphPin>* InputWidgetPtr = PinToPinWidgetMap.Find(InputNode->Pins[1]))
		{
			EndWidgetGeometry = PinGeometries->Find((*InputWidgetPtr).ToSharedRef());
		}
	}

	if (UMGEdNode_Edge* EdgeNode = Cast<UMGEdNode_Edge>(InputNode))
	{
		UMGEdNode* PrevNode = EdgeNode->GetStartNode();
		UMGEdNode* NextNode = EdgeNode->GetEndNode();
		if ((PrevNode != nullptr) && (NextNode != nullptr))
		{
			int32* PrevNodeIndex = NodeWidgetMap.Find(PrevNode);
			int32* NextNodeIndex = NodeWidgetMap.Find(NextNode);
			if ((PrevNodeIndex != nullptr) && (NextNodeIndex != nullptr))
			{
				StartWidgetGeometry = &(ArrangedNodes[*PrevNodeIndex]);
				EndWidgetGeometry   = &(ArrangedNodes[*NextNodeIndex]);
			}
		}
	}
}
