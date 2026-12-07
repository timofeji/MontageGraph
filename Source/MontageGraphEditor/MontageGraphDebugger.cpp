// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphDebugger.h"

#include "Editor/UnrealEdEngine.h"
#include "MontageGraphEditor.h"
#include "UnrealEdGlobals.h"
#include "Engine/Selection.h"
#include "EngineUtils.h"
#include "Graph/EdNodes/MGEdNode_Entry.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "MontageGraph/MontageGraph.h"
#include "MontageGraph/MontageGraphComponent.h"
#include "MontageGraph/MontageGraphDelegates.h"

static void ForEachGameWorld(const TFunction<void(UWorld*)>& Func)
{
	for (const FWorldContext& Context : GUnrealEd->GetWorldContexts())
	{
		if (UWorld* World = Context.World(); World != nullptr && World->IsGameWorld())
		{
			Func(World);
		}
	}
}

FMontageGraphDebugger::FMontageGraphDebugger()
{
	FEditorDelegates::BeginPIE.AddRaw(this, &FMontageGraphDebugger::OnBeginPIE);
	FEditorDelegates::EndPIE.AddRaw(this, &FMontageGraphDebugger::OnEndPIE);
}

FMontageGraphDebugger::~FMontageGraphDebugger()
{
	FEditorDelegates::BeginPIE.RemoveAll(this);
	FEditorDelegates::EndPIE.RemoveAll(this);

	// Closing the editor mid-PIE used to leave these bound to a deleted debugger, and the next node
	// the running game selected called into freed memory.
	UnbindPlayDelegates();
}

void FMontageGraphDebugger::UnbindPlayDelegates()
{
	USelection::SelectObjectEvent.RemoveAll(this);
	FMontageGraphDelegates::OnGraphNodeSelected.RemoveAll(this);
	FMontageGraphDelegates::OnGraphInitialized.RemoveAll(this);
}

void FMontageGraphDebugger::RegenerateEditorToolbar() const
{
	if (bInSetup)
	{
		return;
	}

	if (const TSharedPtr<FMontageGraphEditor> Editor = EditorOwner.Pin())
	{
		Editor->RegenerateMenusAndToolbars();
	}
}

void FMontageGraphDebugger::Setup(UMontageGraph* InMontageGraphAsset,
                                  TSharedRef<FMontageGraphEditor, ESPMode::ThreadSafe> InEditorOwner)
{
	TGuardValue<bool> SetupGuard(bInSetup, true);

	EditorOwner       = InEditorOwner;
	MontageGraphAsset = InMontageGraphAsset;
	KnownInstances.Reset();

#if WITH_EDITORONLY_DATA
	if (IsPIESimulating())
	{
		// Subscribe to delegates for future events.
		OnBeginPIE(GEditor->bIsSimulatingInEditor);

		// Components that were already running before the editor opened have already broadcast
		// OnGraphInitialized and won't do so again.  Scan all game-world actors now and
		// register any MontageGraphComponent that is using this asset.
		ForEachGameWorld([this](UWorld* World)
		{
			for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
			{
				if (UMontageGraphComponent* MGC = (*ActorIt)->FindComponentByClass<UMontageGraphComponent>())
				{
					// OnGraphInitialized filters by graph and deduplicates.
					OnGraphInitialized(MGC);
				}
			}
		});
	}
#endif
}

bool FMontageGraphDebugger::IsDebuggerReady() const
{
	return bIsPIEActive;
}

bool FMontageGraphDebugger::IsDebuggingGraphOf(const UMontageGraphComponent* Component) const
{
	const UMontageGraph* Graph = MontageGraphAsset.Get();
	return Component && Graph && Component->GetGraph() == Graph;
}

UMGEdNode* FMontageGraphDebugger::FindEdNode(const UMGNode& Node) const
{
	const UMontageGraph* Graph = MontageGraphAsset.Get();
	if (!Graph || !Graph->EditorGraph)
	{
		return nullptr;
	}

	for (UEdGraphNode* EdNode : Graph->EditorGraph->Nodes)
	{
		UMGEdNode* MGEdNode = Cast<UMGEdNode>(EdNode);
		if (MGEdNode && MGEdNode->RuntimeNode == &Node)
		{
			return MGEdNode;
		}
	}
	return nullptr;
}

void FMontageGraphDebugger::CollectPathToEntry(UMGEdNode* Node, TArray<TWeakObjectPtr<const UMGEdNode>>& OutPath)
{
	// Visited guards an authored loop; the walk also stops at any node with nothing wired into it.
	TSet<const UMGEdNode*> Visited;
	UMGEdNode* CurEdNode = Node;
	while (CurEdNode && !Visited.Contains(CurEdNode))
	{
		Visited.Add(CurEdNode);
		OutPath.Add(CurEdNode);

		if (CurEdNode->IsA<UMGEdNode_Entry>())
		{
			break;
		}

		const UEdGraphPin* InputPin = CurEdNode->GetInputPin();
		const UEdGraphPin* LinkedTo = InputPin && InputPin->LinkedTo.Num() > 0 ? InputPin->LinkedTo[0] : nullptr;
		CurEdNode = LinkedTo ? Cast<UMGEdNode>(LinkedTo->GetOwningNode()) : nullptr;
	}
}

void FMontageGraphDebugger::OnGraphInitialized(const UMontageGraphComponent* InitializedGraphComponent)
{
	if (!IsDebuggingGraphOf(InitializedGraphComponent))
	{
		return;
	}

	// Guard against duplicates (can happen when scanning existing PIE actors at editor-open time)
	const bool bAlreadyKnown = KnownInstances.ContainsByPredicate(
		[&](const TWeakObjectPtr<UMontageGraphComponent>& Existing)
		{
			return Existing.Get() == InitializedGraphComponent;
		});
	if (!bAlreadyKnown)
	{
		KnownInstances.Add(const_cast<UMontageGraphComponent*>(InitializedGraphComponent));
	}

	// Auto-select first component if nothing is selected yet
	if (!CurrentlyDebuggedActor.IsValid() && InitializedGraphComponent->GetOwner())
	{
		CurrentlyDebuggedActor = InitializedGraphComponent->GetOwner();
		RegenerateEditorToolbar();
	}
}

void FMontageGraphDebugger::OnBeginPIE(const bool bIsSimulating)
{
	bIsPIEActive = true;
	RegenerateEditorToolbar();

	// remove these delegates first as we can get multiple calls to OnBeginPIE()
	UnbindPlayDelegates();

	USelection::SelectObjectEvent.AddRaw(this, &FMontageGraphDebugger::OnObjectSelected);
	FMontageGraphDelegates::OnGraphNodeSelected.AddRaw(this, &FMontageGraphDebugger::OnGraphNodeSelected);
	FMontageGraphDelegates::OnGraphInitialized.AddRaw(this, &FMontageGraphDebugger::OnGraphInitialized);
}

void FMontageGraphDebugger::OnEndPIE(const bool bIsSimulating)
{
	SelectedNode = nullptr;
	SelectedNodes.Empty();
	KnownInstances.Empty();

	bIsPIEActive = false;
	RegenerateEditorToolbar();

	UnbindPlayDelegates();
}

void FMontageGraphDebugger::OnObjectSelected(UObject* Object)
{
	if (Object && Object->IsSelected())
	{
		// Already the target: OnInstanceSelectedInDropdown selects the actor it just switched to.
		AActor* Actor = Cast<AActor>(Object);
		if (!Actor || Actor == CurrentlyDebuggedActor.Get())
		{
			return;
		}

		// Only switch debug target if the actor has a known MontageGraphComponent
		for (const TWeakObjectPtr<UMontageGraphComponent>& Instance : KnownInstances)
		{
			if (Instance.IsValid() && Instance->GetOwner() == Actor)
			{
				CurrentlyDebuggedActor = Actor;

				// Clear stale debug state from previous actor
				SelectedNode = nullptr;
				SelectedNodes.Empty();

				RegenerateEditorToolbar();
				return;
			}
		}
	}
}


void FMontageGraphDebugger::OnGraphNodeSelected(const UMontageGraphComponent* EvaluatedGraphComponent,
                                                const UMGNode& EvaluatedNode)
{
	// Every running graph broadcasts this; only this editor's graph is of interest.
	if (!IsDebuggingGraphOf(EvaluatedGraphComponent))
	{
		return;
	}

	// Filter: only process events from the currently debugged actor
	if (CurrentlyDebuggedActor.IsValid() && EvaluatedGraphComponent->GetOwner() != CurrentlyDebuggedActor.Get())
	{
		return;
	}

	SelectedNode = const_cast<UMGNode*>(&EvaluatedNode);

	UMGEdNode* EvaluatedEdNode = FindEdNode(EvaluatedNode);
	if (!EvaluatedEdNode)
	{
		return;
	}

	SelectedNodes.Reset();
	CollectPathToEntry(EvaluatedEdNode, SelectedNodes);
}

bool FMontageGraphDebugger::IsPIESimulating()
{
	return GEditor->bIsSimulatingInEditor || GEditor->PlayWorld;
}

FString FMontageGraphDebugger::GetDebuggedInstanceDesc() const
{
	AActor* Actor = CurrentlyDebuggedActor.Get();
	if (Actor)
	{
		return DescribeInstance(*Actor);
	}

	return NSLOCTEXT("MontageGraphAssetEditor", "DebugActorNothingSelected", "No debug object selected").ToString();
}

FString FMontageGraphDebugger::GetActorLabel(const AActor* InActor, const bool bIncludeNetModeSuffix,
                                             const bool bIncludeSpawnedContext) const
{
	if (!InActor)
	{
		return TEXT_NULL;
	}

	// "Label (Client 2, spawned)": which PIE world the actor lives in, and whether it was spawned at runtime.
	TArray<FString> Notes;
	if (bIncludeNetModeSuffix)
	{
		const ENetMode NetMode = InActor->GetNetMode();
		if (NetMode == NM_ListenServer || NetMode == NM_DedicatedServer)
		{
			Notes.Add(NSLOCTEXT("MontageGraphDebugger", "ServerWorld", "Server").ToString());
		}
		else if (NetMode == NM_Client)
		{
			// The number the PIE window's title gives this client ("NetMode: Client 1"), so the two match.
			const FWorldContext* PieContext = GEngine->GetWorldContextFromWorld(InActor->GetWorld());
			const int32 ClientNumber = PieContext ? PieContext->PIEInstance : 0;
			FString Client = NSLOCTEXT("MontageGraphDebugger", "ClientWorld", "Client").ToString();
			if (ClientNumber > 0)
			{
				Client.Appendf(TEXT(" %d"), ClientNumber);
			}
			Notes.Add(MoveTemp(Client));
		}
	}
	if (bIncludeSpawnedContext)
	{
		Notes.Add(NSLOCTEXT("MontageGraphDebugger", "SpawnedActor", "spawned").ToString());
	}

	const FString Label = InActor->GetActorLabel();
	return Notes.IsEmpty() ? Label : FString::Printf(TEXT("%s (%s)"), *Label, *FString::Join(Notes, TEXT(", ")));
}

FString FMontageGraphDebugger::DescribeInstance(const AActor& ActorToDescribe) const
{
	return FString::Printf(TEXT("%s"), *GetActorLabel(&ActorToDescribe));
}

void FMontageGraphDebugger::OnInstanceSelectedInDropdown(AActor* SelectedActor)
{
	if (SelectedActor)
	{
		USelection* SelectedActors = GEditor ? GEditor->GetSelectedActors() : nullptr;
		if (SelectedActors)
		{
			SelectedActors->DeselectAll();
		}

		CurrentlyDebuggedActor = SelectedActor;

		// Clear stale debug state from previous actor
		SelectedNode = nullptr;
		SelectedNodes.Empty();

		RegenerateEditorToolbar();

		if (SelectedActors)
		{
			SelectedActors->Select(SelectedActor);
		}
	}
}

void FMontageGraphDebugger::GetMatchingInstances(TArray<UMontageGraphComponent*>& MatchingInstances)
{
	for (int32 i = KnownInstances.Num() - 1; i >= 0; i--)
	{
		UMontageGraphComponent* ActiveComponent = KnownInstances[i].Get();
		if (ActiveComponent == nullptr)
		{
			KnownInstances.RemoveAt(i);
			continue;
		}

		MatchingInstances.Add(ActiveComponent);
	}
}
