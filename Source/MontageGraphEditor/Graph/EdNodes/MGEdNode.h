// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "ConnectionDrawingPolicy.h"
#include "MontageGraph/Nodes/MGEdge.h"
#include "MGEdNode.generated.h"

class UMGNode;

/** Shared Base class for all Editor Graph nodes */
UCLASS()
class UMGEdNode: public UEdGraphNode
{
	GENERATED_BODY()

public:
	
	UMGEdNode();

	UPROPERTY(VisibleAnywhere, Instanced, BlueprintReadWrite)
	UMGNode* RuntimeNode;

	virtual UMGNode* GetRuntimeNode() { return RuntimeNode; }

	

	virtual UEdGraphPin* GetInputPin() const;
	virtual UEdGraphPin* GetOutputPin() const;

	//~ Begin UEdGraphNode Interface
	// Make those noop like in UEdGraphNode. UK2Node does CastChecked on Graph Schema to be UEdGraphSchema_K2 and don't want to make schema K2.
	// Nodes are now inheriting from UK2Node to avoid ensure condition on startup with pure check (see #3)
	virtual void AutowireNewNode(UEdGraphPin* FromPin) override ;
	virtual void PinConnectionListChanged(UEdGraphPin* Pin) override {}
	//~ End UEdGraphNode Interface
	
	void UpdateWireConnectionParams(FConnectionParams& Params);

	virtual FLinearColor GetBackgroundColor() const;

	//~ UEdGraphNode interface
	virtual void AllocateDefaultPins() override;
	virtual void PrepareForCopying() override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual void ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const override;

#if WITH_EDITOR
	virtual void PostEditUndo() override;

	/** Queues a topology rebuild for any edit DoesEditAffectTopology accepts. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UEdGraphNode interface



protected:
	/**
	 * Whether a details-panel edit changes what the graph compiles to.  Entries, selectors and edges
	 * feed the compiled table directly, so by default every edit does; a node that queues its own
	 * narrower rebuild overrides this.
	 */
	virtual bool DoesEditAffectTopology(const FPropertyChangedEvent& PropertyChangedEvent) const { return true; }

};
