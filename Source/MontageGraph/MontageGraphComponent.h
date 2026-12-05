// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "GameplayEffectTypes.h"
#include "MontageGraph.h"
#include "MontageGraphGlobals.h"
#include "Components/ActorComponent.h"
#include "Engine/OverlapResult.h"
#include "EngineDefines.h"
#include "UObject/ObjectKey.h"
#include "Collision/MGCollisionBody.h"
#include "Collision/MGStrikeKinematics.h"
#include "Collision/MotionCollisionBank.h"
#include "Collision/MontageGameplayEffectBank.h"
#include "MontageGraphComponent.generated.h"

class UMGNode_Montage;


/** Per-segment apply state.  Index-parallel with the bank's Segments — the index IS the identity. */
USTRUCT()
struct MONTAGEGRAPH_API FActiveGameplayEffectState
{
	GENERATED_BODY()

	bool bApplied = false;
	bool bIsInRange = false;
};

USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FMontageLink
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	UCollisionTracerBank* TracerBank = nullptr;

	UPROPERTY()
	UGameplayEffectBank* GameplayEffectBank = nullptr;

	/** Which compiled node is live.  Replaces the old uint16 ID, which indexed the legacy arrays. */
	UPROPERTY()
	FMGNodeHandle Node;

	UPROPERTY()
	UAnimMontage* Montage = nullptr;


	UPROPERTY()
	float StartTime = 0.f;

	TArray<FActiveSweepState> ActiveSweepStates;

	TArray<FActiveGameplayEffectState> ActiveGameplayEffectStates;

	/** Montage time of the previous evaluation, and the frame then: the start of the next tick's span. */
	float LastStrikeTime = -1.f;
	FMGStrikeFrame LastStrikeFrame;

	void InitializeCollision(UCollisionTracerBank* Bank)
	{
		TracerBank = Bank;
		ActiveSweepStates.Reset();
		LastStrikeTime = -1.f;

		if (!Bank || !Bank->IsCurrent()) { TracerBank = nullptr; return; }

		const int32 NumSegments = Bank->Segments.Num();
		ActiveSweepStates.SetNum(NumSegments);
		for (int32 i = 0; i < NumSegments; ++i)
		{
			ActiveSweepStates[i].Initialize(i);
		}
	}

	void Reset()
	{
		TracerBank = nullptr;
		GameplayEffectBank = nullptr;
		Node.Reset();
		Montage    = nullptr;
		StartTime = 0.f;
		ActiveSweepStates.Reset();
		ActiveGameplayEffectStates.Reset();
		LastStrikeTime = -1.f;
	}
	
	/** Returns the sweep state for SegmentIndex, or nullptr if out of range. */
	FORCEINLINE FActiveSweepState* GetSweepState(int32 SegmentIndex)
	{
		return ActiveSweepStates.IsValidIndex(SegmentIndex)
			? &ActiveSweepStates[SegmentIndex] : nullptr;
	}
 
	FORCEINLINE const FActiveSweepState* GetSweepState(int32 SegmentIndex) const
	{
		return ActiveSweepStates.IsValidIndex(SegmentIndex)
			? &ActiveSweepStates[SegmentIndex] : nullptr;
	}
 
	/** True if the bank has been bound and contains at least one segment. */
	FORCEINLINE bool HasActiveBank() const
	{
		return TracerBank != nullptr && TracerBank->Segments.Num() > 0;
	}

	/**
	 * True if this link has anything for the solver to evaluate: collision to sweep or effect windows to
	 * apply.  A montage-only link (a guard loop) is not armed.
	 */
	FORCEINLINE bool IsArmed() const
	{
		return HasActiveBank() || (GameplayEffectBank != nullptr && GameplayEffectBank->Segments.Num() > 0);
	}

	FORCEINLINE bool HasMontage() const { return Montage != nullptr; }

	/**
	 * Start every window's sweep at the montage time the link armed at, so nothing before it is ever swept:
	 * a window entirely behind is done, one in progress starts there, one ahead starts at its own beginning.
	 * Call once after InitializeCollision whenever the montage starts part way in.
	 */
	void SyncToMontageTime(const float InitialMontageTime)
	{
		if (!TracerBank) { return; }

		for (int32 i = 0; i < TracerBank->Segments.Num(); ++i)
		{
			if (!ActiveSweepStates.IsValidIndex(i)) { continue; }

			const FCollisionSweepSegment& Seg   = TracerBank->Segments[i];
			FActiveSweepState&            State = ActiveSweepStates[i];

			State.SweptUntil = InitialMontageTime > Seg.EndTime   ? Seg.EndTime
			                 : InitialMontageTime >= Seg.StartTime ? InitialMontageTime
			                 : -1.f;
		}
	}

};


USTRUCT(BlueprintType)
struct MONTAGEGRAPH_API FCollisionSweepIntersection
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(Transient)
	const AActor* Actor = nullptr;

	UPROPERTY(Transient)
	FHitResult InstigatingHit;

	FMGContactPose ContactPose;

#if !UE_BUILD_SHIPPING
	int PredictedHitCount = 0;
#endif
};


// NOTE: FMontageCollisionSample lived here — each segment's leading-edge shape, handed to game code so
// it could file weapon-clash tickets.  Strike-vs-strike contact is the solver's job now: see
// UMGCollisionSubsystem and WantsStrikeContacts / ResolveStrikeContact below.


/**
 * One linear piece of a collision window's path, as cosmetic and gameplay consumers see it: the mount's
 * world transform at both ends (before any body's offset) and the montage alpha of each.  Value copies,
 * so a consumer can keep one without holding a bank pointer or a reference into the solver's buffers.
 */
struct MONTAGEGRAPH_API FMontageSweepStep
{
	int32 SegmentIndex = INDEX_NONE;

	/** Montage alpha of the two ends.  Bank data: the same on every machine for the same piece of swing. */
	float AlphaA = 0.f;
	float AlphaB = 0.f;

	FTransform WorldSocketA = FTransform::Identity;
	FTransform WorldSocketB = FTransform::Identity;

	FGameplayTag BodyTag;

	/** The leading end's alpha — where the sweep has reached. */
	FORCEINLINE float GetMontageAlpha() const { return AlphaB; }
};


/** Which compiled node is now live.  An invalid handle means "nothing" (idle, or a montage-only link). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMGNodeActivatedDelegate, FMGNodeHandle, Node);


DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnCollisionIntersectionDelegate, const FCollisionSweepIntersection&, const FHitResult&, const FGameplayTag&);

/** Blueprint view of a first contact: the hit, the collision tag of the window that made it, and the actor struck. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMGCollisionHitDelegate, const FHitResult&, Hit, FGameplayTag, CollisionTag, AActor*, HitActor);

class AHUD;
class UCanvas;
class FDebugDisplayInfo;
class UAbilitySystemComponent;
class UMontageGraph;
class FMGCollisionDebugDraw;
class UMGCollisionSubsystem;
class USkeletalMesh;
struct FMGStrikeContact;
struct FMGStrikeTick;
struct FMGStrikeStep;
struct FMGBodyJob;


// FMGWalkContext lives in MontageGraph.h, next to UMontageGraph::Walk.


UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class MONTAGEGRAPH_API UMontageGraphComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UMontageGraphComponent();

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void Init(UAnimInstance* AnimInstance);
	
	
	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void SetTraceActorsToIgnore(const TArray<AActor*>& ActorsToIgnore);
	
	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void AddTraceActorsToIgnore(AActor* ActorToIgnore);

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void SetGraph(UMontageGraph* MontageGraph);

	// ── Blueprint entry points ───────────────────────────────────────────────
	//
	// The C++ path is FindEntry / WalkGraph / Montage_Play / ActivateNode.  These wrap the same calls
	// for Blueprint; PlayNode does the play-and-arm pair in one step.

	/** The entry node for EntryTag in the current graph, or an invalid handle. */
	UFUNCTION(BlueprintPure, Category = "Montage Graph")
	FMGNodeHandle FindEntryNode(FGameplayTag EntryTag) const;

	/** WalkGraph for Blueprint: from Start, follow the first passing edge, matching against Tags. */
	UFUNCTION(BlueprintPure, Category = "Montage Graph", meta = (DisplayName = "Walk Graph"))
	FMGNodeHandle K2_WalkGraph(FMGNodeHandle Start, const FGameplayTagContainer& Tags) const;

	/**
	 * Play the node's montage on the anim instance passed to Init and arm it (ActivateNode).
	 * @return false when there is no anim instance, no montage for the node, or the montage did not start.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	bool PlayNode(FMGNodeHandle Node, float PlayRate = 1.f);

	// ── Branch residency ─────────────────────────────────────────────────────
	//
	// A graph's payloads are per-node packages and its compiled table lists, per entry tag, exactly
	// which of them that tag can reach.  Holding a branch means holding those packages resident.
	//
	// The TOPOLOGY is never conditional -- see UMontageGraphGlobals.  Nothing here can change which
	// node a walk resolves to, only whether that node's montage is in memory when it gets there.

	/**
	 * Make one branch the active one, releasing whichever was active before.
	 *
	 * Replaces the previous branch claim, keeping only the consumer's current selection resident.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph|Streaming")
	void SetActiveBranch(FGameplayTag EntryTag);

	/**
	 * Take an additional claim on a branch, kept until released or until this component is torn down.
	 *
	 * For branches that are needed regardless of what is equipped — the guard branch is the standing
	 * example, since a player can raise their guard with anything in hand.
	 */
	FMGBranchHandle RequestBranch(FGameplayTag EntryTag);

	void ReleaseBranch(FMGBranchHandle& Handle);

	/** True once every payload of the active branch is in memory. */
	UFUNCTION(BlueprintPure, Category = "Montage Graph|Streaming")
	bool IsActiveBranchResident() const;

protected:
	/**
	 * A new graph has been set and every previous branch claim has been dropped.
	 *
	 * The hook for branches a subclass always needs regardless of what is equipped — claims taken
	 * here survive weapon swaps, because SetActiveBranch only ever releases the claim it owns.
	 */
	virtual void OnGraphChanged() {}

public:

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void SetAbilitySystemComponent(UAbilitySystemComponent* InASC);

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	const UMontageGraph* GetGraph() const;

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	const FMontageLink& GetActiveLink() const { return ActiveLink; }

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	const FVector GetCollisionVelocity() const;
	
	/**
	 * Arm Node's collision and gameplay-effect banks against Montage, which the caller has just
	 * started (or is about to).
	 *
	 * This is THE way a link is armed.  There is no implicit path off the anim instance's
	 * OnMontageStarted, because asset identity cannot tell two nodes that share a montage apart —
	 * and the graph has no way to know which of them the caller meant.
	 *
	 * @param StartAlpha Normalized montage position at arm time; segments entirely behind it are
	 *                   watermarked done so nothing before it is ever swept.  Negative means "ask
	 *                   the anim instance", which is correct when Montage_Play has already run.
	 */
	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void ActivateNode(FMGNodeHandle Node, UAnimMontage* MontageToPlay, float StartAlpha = -1.f);

	/**
	 * A montage the graph drives but that has nothing to sweep for — a guard loop.
	 * Sets ActiveLink.Montage, arms no bank, starts no collision tick; IsArmed() stays false.
	 */
	void ActivateMontageOnly(UAnimMontage* MontageToPlay);

	/**
	 * Stop sweeping and drop the banks, but keep ActiveLink.Montage — the animation is usually still
	 * playing and callers derive position and rate from it after the sweep window has passed.
	 *
	 * Virtual because a subclass typically mirrors "a sweep is live" into gameplay state it has to
	 * take back down.  ClearLink routes through here so that teardown runs on both paths.
	 */
	virtual void DisarmCollision();

	/** Stop sweeping AND forget the montage. */
	void ClearLink();

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	virtual void ResetActiveLink();


	/**
	 * Greedy descent over the compiled edge table.
	 *
	 * At each node the first edge whose condition passes wins — array order is the authored
	 * Priority order, baked in by the editor.  Stops when no edge matches, when the winning edge
	 * points back at the node we are on, or at MaxDepth.
	 *
	 * Returns an invalid handle if the walk never left Start: "no edge matched" and "nothing to
	 * play" are the same answer to every caller.
	 *
	 * Ctx.Tags is the COMPLETE match context.  The walk does not read the ASC's owned tags — a
	 * caller that has deliberately corrected its context (dropping a stale stance, substituting the
	 * flags of the attack it is about to commit to) would have that correction silently undone.
	 */
	FMGNodeHandle WalkGraph(FMGNodeHandle Start, const FMGWalkContext& Ctx) const;

	/** The common case: match against Tags, with this component's ASC for stack-count edges. */
	FMGNodeHandle WalkGraph(FMGNodeHandle Start, const FGameplayTagContainer& Tags) const
	{
		return WalkGraph(Start, FMGWalkContext(Tags, ASC));
	}

	/**
	 * The authoring object for a compiled node, or null.  EDITOR ONLY — a cooked build carries no
	 * UMGNode objects, so this always returns null there.  The debugger is the one caller.
	 */
	UMGNode* ResolveAuthoringNode(FMGNodeHandle Handle) const;

	/** Hand the armed link to UMGCollisionSubsystem, which evaluates it from its next tick. */
	void StartLinkedCollisionTick(const UAnimMontage* Montage);

	/** Take the link off the solver and forget who it has touched. */
	void StopLinkedCollisionTick();

	UFUNCTION(BlueprintCallable, Category = "Montage Graph")
	void StopLinkedMontage(float BlendTimeOverride = 0.f);


	/**
	 * Fires whenever the live node changes, including to nothing.
	 *
	 * Replaces OnMotionSelected, which fired from a separate "select" step that could disagree with
	 * what was actually armed — selection and activation are now the same event.
	 */
	UPROPERTY(BlueprintAssignable)
	FMGNodeActivatedDelegate OnNodeActivated;

	// ── The live node ─────────────────────────────────────────────────────────
	//
	// ActiveLink is the single source of truth for the live montage and node.

	FORCEINLINE FMGNodeHandle GetActiveNode() const { return ActiveLink.Node; }

	/** Aggregated tags of the live node, or an empty container if none. */
	const FGameplayTagContainer& GetActiveNodeTags() const;

	/** The live node's collision bank, or null.  A montage-only link (a guard) has none. */
	FORCEINLINE UCollisionTracerBank* GetActiveTracerBank() const { return ActiveLink.TracerBank; }

	const FGameplayTagContainer& GetNodeTags(FMGNodeHandle Node) const;
	UCollisionTracerBank*        GetNodeTracerBank(FMGNodeHandle Node) const;
	/** The node's montage, or null when the node has none or it is not resident. */
	UFUNCTION(BlueprintPure, Category = "Montage Graph")
	UAnimMontage*                GetNodeMontage(FMGNodeHandle Node) const;

	/**
	 * A named payload another module baked onto Node, or null.  See FMGCompiledNode::ExtendedPayloads
	 * — this is how a system the graph knows nothing about attaches per-node data and reads it back in
	 * a cooked build.
	 */
	UObject* GetNodeExtendedPayload(FMGNodeHandle Node, FName Key) const;

	template <typename T>
	T* GetNodeExtended(const FMGNodeHandle Node, const FName Key) const
	{
		return Cast<T>(GetNodeExtendedPayload(Node, Key));
	}

	// ── Per-node designer config ──────────────────────────────────────────────

	/**
	 * Tuning data authored on a node.  Returns null when the node has no config of this type — which
	 * is the common case, so callers fall back to whatever they used before rather than treating it
	 * as an error.
	 *
	 * Look up per use; never cache the pointer across frames (an in-editor re-bake moves it).
	 */
	template <typename T>
	const T* GetNodeConfig(const FMGNodeHandle Node) const
	{
		return Graph ? Graph->GetNodeConfig<T>(Node) : nullptr;
	}

	/** Config of the live node.  Null during a montage-only link (a guard) — it has no node. */
	template <typename T>
	const T* GetActiveNodeConfig() const
	{
		return GetNodeConfig<T>(ActiveLink.Node);
	}

	/**
	 * Blueprint form.  Feed the result to the engine's wildcard "Get Instanced Struct Value" node
	 * (UBlueprintInstancedStructLibrary) to unpack it.  Returns an empty struct when absent.
	 */
	UFUNCTION(BlueprintPure, Category = "Montage Graph|Config", meta = (DisplayName = "Find Node Config"))
	FInstancedStruct FindNodeConfig(FMGNodeHandle Node, UScriptStruct* ConfigType) const;

protected:

	UPROPERTY(Transient)
	FMontageLink ActiveLink;

	UPROPERTY(BlueprintReadOnly)
	TObjectPtr<UMontageGraph> Graph;

	UPROPERTY(BlueprintReadOnly)
	UAbilitySystemComponent* ASC = nullptr;

	/** Cached AnimInstance pointer - refreshed when ASC changes */
	UPROPERTY(Transient)
	TWeakObjectPtr<UAnimInstance> CachedAnimInstance;

	UAnimInstance* GetAnimInstance() const;


	virtual void UninitializeComponent() override;
	virtual void OnUnregister() override;

	/**
	 * Every branch claim this component holds, active one included.
	 *
	 * Released wholesale in EndPlay rather than relied upon to unwind through each individual path —
	 * a lost claim is a package held for the rest of the session with nothing to say so.
	 */
	TArray<FMGBranchHandle> HeldBranches;

	/** The claim SetActiveBranch owns. Also present in HeldBranches. */
	FMGBranchHandle ActiveBranch;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Drop every claim in HeldBranches. Safe to call twice. */
	void ReleaseAllBranches();

#if WITH_EDITOR
	/**
	 * The graph this component plays was re-baked in the editor while the session was running.
	 *
	 * Handles are bare indices into CompiledNodes, so a full recompile renumbers them and a stored
	 * handle silently starts naming a different action -- the live node is therefore re-resolved
	 * through its FGuid, which is stable across a re-bake.  Payloads are re-read even when the index
	 * did not move: a track-scoped re-bake refills the montage and the tracer bank in place, so the
	 * handle stays right while what it points at changes underneath.
	 */
	void HandleGraphRecompiled(UMontageGraph* RecompiledGraph);

	/**
	 * Identity of the live node, kept alongside ActiveLink.Node.
	 *
	 * The handle alone is not enough to survive a recompile: by the time the recompile is announced,
	 * the index it holds already means something else.
	 */
	FGuid ActiveNodeId;

	FDelegateHandle GraphRecompiledHandle;
#endif

	virtual void RegisterComponentTickFunctions(bool bRegister) override;

public:
	/**
	 * Where this fighter's mesh is and how its stance moves the upper body, NOW — the frame a baked sample is
	 * composed with (MGStrike::MountWorld).  Pose-free: the mesh component's transform and replicated state,
	 * never a bone.  The default is the owner's mesh transform with no posture.  A consumer with aim
	 * correction or crouch overrides it, and must feed the anim graph the same numbers.
	 */
	virtual FMGStrikeFrame GetStrikeFrame() const;

	/**
	 * The montage time the strike has reached.  Default: the anim instance's montage position.  A consumer
	 * that derives the montage from a deterministic timeline answers from that instead, so every machine
	 * sweeps the same span and a server need not tick the anim graph at all.
	 */
	virtual float GetStrikeMontageTime() const;

	/** False while the strike must not sweep: a charge hold (rate 0) or a rewind (negative rate). */
	virtual bool IsStrikeAdvancing() const;

protected:
	/**
	 * Every body this fighter currently holds, in the mount's frame, keyed by the tags collision windows match
	 * against.  Empty (the default) means every window sweeps the fighter's own bodies on its mount.
	 *
	 * The seam that keeps weapon proportions out of the bake: a montage says where the mount goes, this says
	 * what hangs off it.  Override in the consumer module; keep it a cached array.
	 */
	virtual TConstArrayView<FMGNamedCollisionBody> GetCollisionBodySet() const { return {}; }

	/**
	 * The fighter's own bodies for a window following Mount — a fist, a foot — from the owner mesh's physics
	 * asset (MGCollision::GatherSelfBodies).  Cached per mount.
	 */
	virtual TConstArrayView<FMGNamedCollisionBody> GetSelfBodies(FName Mount) const;

	/**
	 * Contact metadata for the body that hit — the consumer's own vocabulary (a damage type, say).  The
	 * plugin assigns it no meaning; it rides through to BeginIntersection.
	 */
	virtual FGameplayTag ResolveCollisionTag(const FMGResolvedBody& Body) const { return FGameplayTag(); }

	/** Optional SetByCaller key for dynamic effect duration; empty only overrides the spec duration. */
	virtual FGameplayTag GetEffectDurationTag() const { return FGameplayTag(); }


public:
	/**
	 * The bodies one window sweeps — the held set filtered by the window's BodyTag, else the fighter's own
	 * bodies on its mount.  THE resolution: the sweep and any game code that estimates reach or draws arcs all use it.
	 */
	void GatherCollisionBodies(const FCollisionSweepSegment& SegDesc, FMGResolvedBodyArray& OutBodies) const
	{
		MGCollision::GatherMatchingBodies(GetCollisionBodySet(), SegDesc.BodyTag, GetSelfBodies(SegDesc.Mount), OutBodies);
	}

	/**
	 * The bodies a window tagged WindowTag on Mount would sweep, pictured as one band (the swing arcs): the
	 * box enclosing every one.  Default when nothing resolves at all.
	 */
	FMGCollisionBody ResolveCollisionBodyEnvelope(const FGameplayTag& WindowTag, const FName Mount, const FMGCollisionBody& Default) const
	{
		FMGResolvedBodyArray Bodies;
		MGCollision::GatherMatchingBodies(GetCollisionBodySet(), WindowTag, GetSelfBodies(Mount), Bodies);
		return Bodies.IsEmpty() ? Default : MGCollision::MakeEnvelope(Bodies);
	}

	/**
	 * The mount's world transform at a montage time of one window of Bank, composed with Frame.  For callers
	 * that picture or re-run part of a swing (remote cues, cut marks, arcs): the same math the sweep uses.
	 */
	static FTransform GetMountWorldAt(const UCollisionTracerBank& Bank, const FCollisionSweepSegment& Segment, float Time,
	                                  const FMGStrikeFrame& Frame);

	/**
	 * The step of the live window that ends where Step begins — the baked sample before it, to Step's start.
	 * False at the window's first sample.  A cut that starts mid-step uses this to begin a little earlier.
	 */
	bool MakePriorSweepStep(const FMontageSweepStep& Step, FMontageSweepStep& OutPrior) const;

	/** The solver's stamp: changes whenever the link is armed or disarmed. */
	FORCEINLINE uint32 GetCollisionSweepGeneration() const { return CollisionSweepGeneration; }

	// ── Strike-vs-strike contact ──────────────────────────────────────────────
	//
	// The one interaction a world trace cannot answer: two ANIMATING strikes meeting.  The solver compares
	// every pair of strikes that want contacts, after all of them have advanced (UMGCollisionSubsystem),
	// and hands each touching pair to one of its two components.  What a contact means — a weapon clash,
	// a parry, a ring-off — is entirely the consumer's.

	/** File this strike's bodies for the contact pass this tick.  Asked every tick; default never. */
	virtual bool WantsStrikeContacts() const { return false; }

	/** May this strike interact with Other at all?  Asked of BOTH sides before a contact resolves. */
	virtual bool CanStrikeContact(const UMontageGraphComponent& Other) const { return true; }

	/**
	 * The two strikes met.  Called ONCE per pair per tick, on whichever component has the lower unique id
	 * — a contact is one event with two participants, so the consumer tells each side what happened from
	 * here, where it can see both.  Contact.Ours is this component's body.
	 */
	virtual void ResolveStrikeContact(UMontageGraphComponent& Other, const FMGStrikeContact& Contact) {}

protected:

	/** Stage 1 hook: subclasses can append transient ignored components (e.g. shattered obstacles) to the sweep query. */
	virtual void GatherStrikeIgnoredComponents(struct FCollisionQueryParams& OutQueryParams) const {}

	/**
	 * Stage 1 of a solver pass for this strike (UMGCollisionSubsystem::Solve): effect windows, then the
	 * polyline every unfinished collision window travels from where it stopped to the current montage time,
	 * its bodies, and its contact volumes, all appended to Pass.  Sweeps nothing.  Drops its own
	 * registration once the montage has played out.
	 */
	void PrepareStrike(FMGStrikeTick& Pass, int32 StrikeIndex, UMGCollisionSubsystem& Solver);

	/** Stage 4, one step: the cosmetic step delivery (NotifyCollisionSweepStep), in time order. */
	void DispatchStrikeStep(const FMGStrikeTick& Pass, const FMGStrikeStep& Step);

	/** Stage 4, one hit, in time order: first contact or repeat contact with its actor, then the contact hook. */
	void DispatchStrikeHit(const FMGStrikeTick& Pass, const FMGBodyJob& Job, const FMGStrikeStep& Step, const FHitResult& Hit);

	friend class UMGCollisionSubsystem;

	/** The public form of a solver step. */
	static FMontageSweepStep ToSweepStep(const FMGStrikeStep& Step, const FGameplayTag& BodyTag);

#if UE_ENABLE_DEBUG_DRAWING
	/**
	 * This strike's live state for MontageGraph.ShowCollisionTracers: every active window's bodies where
	 * the sweep has reached, and where the window goes next.  Drawn by the solver every tick from state,
	 * never from what the tick swept, so a frozen world still shows the blade where it froze.
	 */
	void DrawStrikeDebug(FMGCollisionDebugDraw& Draw) const;
#endif

	/** Called for newly validated forward pairs while a cosmetic consumer requests pose delivery. */
	virtual void NotifyCollisionSweepStep(const FMontageSweepStep& Step) {}

	/**
	 * Called for every hit after BeginIntersection or UpdateIntersection has handled it — or, for a hit with
	 * no actor, instead of them.  Step is the piece of swing that made it; Body the one that swept into it.
	 */
	virtual void NotifyCollisionSweepContact(const FMontageSweepStep& Step, const FMGResolvedBody& Body,
		const FHitResult& Hit, bool bFirstContact) {}

	void TickGameplayEffects(float AnimAlpha);

	/**
	 * Whether the owning client applies a window's gameplay effects itself, ahead of the server.
	 *
	 * Off by default: the server applies them and they replicate.  When on, the autonomous proxy
	 * applies them under a fresh prediction key that no ability's prediction window owns, so the
	 * server's replicated copy is not reconciled with the predicted one: a project that turns this
	 * on must remove the duplicate itself.
	 */
	virtual bool ShouldPredictGameplayEffects() const { return false; }

	virtual void UpdateIntersection(const FCollisionSweepIntersection& Intersection, const FHitResult& Hit);

	virtual void BeginIntersection(const FCollisionSweepIntersection& Intersection, const FHitResult& Hit, const FGameplayTag& CollisionTag);


	/** Announce the live node.  Override to mirror it into game state; call Super:: to keep the broadcast. */
	virtual void NotifyNodeActivated(FMGNodeHandle Node);


	UFUNCTION()
	void OnMontageBlendingOut(UAnimMontage* AnimMontage, bool bInterrupted);

public:
	FOnCollisionIntersectionDelegate     OnCollisionIntersection;

	/** First contact with an actor during a collision window (the Blueprint twin of OnCollisionIntersection). */
	UPROPERTY(BlueprintAssignable, Category = "Montage Graph|Collision")
	FMGCollisionHitDelegate OnCollisionHit;

protected:
	/* Actors that will be ignored for collision detection.  Weak: an ignored actor can be destroyed first. */
	TArray<TWeakObjectPtr<AActor>> TraceActorsToIgnore;

	/**
	 * Actors we're currently intersecting in the sweep.  Keyed by object key, not address, so a new actor
	 * allocated where a destroyed one was is not mistaken for it.
	 */
	TMap<TObjectKey<const AActor>, FCollisionSweepIntersection> ActorIntersectionMap;

	/** The bodies a window resolved to, reused across windows and ticks. */
	FMGResolvedBodyArray SegmentBodies;

	/** GetSelfBodies' cache: one entry per mount asked about, for the mesh it was built from. */
	mutable TMap<FName, TArray<FMGNamedCollisionBody>> SelfBodyCache;
	mutable TWeakObjectPtr<const USkeletalMesh> SelfBodyMesh;

	//*Debug*//
public:
	static void OnShowDebugInfo(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos);

protected:

	/** Cosmetic pose delivery is dormant until a receiver is actually being cleaved. */
	bool bWantsCollisionSweepSteps = false;

	/** Invalidates an in-progress sweep when a hit callback arms or disarms the link. */
	uint32 CollisionSweepGeneration = 0;

	virtual void DisplayDebug(class UCanvas* Canvas, const class FDebugDisplayInfo& DebugDisplay, float& YL, float& YPos);

#if !UE_BUILD_SHIPPING
	/** Bit N set once segment N produced a hit this activation.  Sized on arm. */
	TBitArray<> DebugHitSegments;
#endif
	

};
