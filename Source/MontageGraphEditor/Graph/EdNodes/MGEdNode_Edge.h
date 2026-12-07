// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "MGEdNode.h"
#include "MGEdNode_Edge.generated.h"

class UMontageGraph;
class UMGEdNode_Selector;
class UMGEdge;
class UMGEdNode;

/**
 * Which UMGEdge subclass this connection's RuntimeEdge is.
 *
 * Serialized into every saved graph, so entries are APPEND-ONLY — never reorder, never remove.
 * Changing one swaps RuntimeEdge for a fresh instance of the matching class; see
 * UMGEdNode_Edge::PostEditChangeProperty.
 */
UENUM(BlueprintType)
enum class ELinkTransitionRule : uint8
{
	/** Retired.  Kept because it is value 0 and therefore what every existing edge deserializes to;
	 *  it now builds the UMGEdge_TagQuery that UMGEdge_Combo was a duplicate of. */
	Combo UMETA(Hidden, DisplayName = "Combo (deprecated — use Tag Query)"),
	TagQuery,
	/** Retired: a bare effect query names no threshold and compiled to a non-walkable edge.  Builds
	 *  a UMGEdge_StackCount, which is what it always had to become to do anything. */
	GameplayEffectQuery UMETA(Hidden, DisplayName = "Effect Query (deprecated — use Stack Count)"),
	StackCount,
	/** One tag. The one to reach for — see UMGEdge_Tag. */
	Tag,
	/** No condition: a plain UMGEdge.  The walk never takes it (EMGEdgeKind::Never); it is topology,
	 *  how a combo chain is authored for game code to step along.  What a freshly drawn edge is. */
	Link UMETA(DisplayName = "Link (no condition)"),
};


UCLASS(MinimalAPI)
class UMGEdNode_Edge : public UMGEdNode
{
	GENERATED_BODY()

public:
	UMGEdNode_Edge();
	
	UPROPERTY(EditAnywhere, Category = "Transition Rules")
	ELinkTransitionRule  TransitionType;
	

	UPROPERTY(VisibleAnywhere, Instanced, Category = "Transition Rules")
	UMGEdge* RuntimeEdge;

	UPROPERTY(EditAnywhere, Category = "Editor")
	FLinearColor EdgeColor = FLinearColor(0.9f, 0.9f, 0.9f, 1.0f);


	FLinearColor GetEdgeColor();

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostLoad() override;
	

	void SetRuntimeEdge(UMGEdge* InEdge);
	void CreateConnections(const UMGEdNode* Start, const UMGEdNode* End);
	void CreateBaseConnections(const UMGEdNode* Start, const UMGEdNode* End);

	UMGEdNode* GetStartNode() const;
	UMGEdNode* GetEndNode() const;
	


	FSlateColor GetEdgeColour() const { return EdgeColor; }

	//~ UEdGraphNode interface
	virtual void AllocateDefaultPins() override;
	virtual void PrepareForCopying() override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual void PinConnectionListChanged(UEdGraphPin* Pin) override;
	/** An edge's runtime object is RuntimeEdge; RuntimeNode is always null on edges. */
	virtual void ValidateNodeDuringCompilation(class FCompilerResultsLog& MessageLog) const override;
	//~ End UEdGraphNode interface

	void UpdateCachedIcon();
	UTexture2D* GetCachedIconTexture() const;

protected:
	/** Everything but the wire colour feeds the compiled edge. */
	virtual bool DoesEditAffectTopology(const FPropertyChangedEvent& PropertyChangedEvent) const override;

private:
	TSoftObjectPtr<UTexture2D> CachedIcon;
};
