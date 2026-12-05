// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SMontageGraphDopeSheet.h"

#include "SlateOptMacros.h"
#include "DopeSheet/DopeSheetController.h"
#include "DopeSheet/SAnimDopeSheet.h"
#include "DopeSheet/Tracks/DopeSheetTrackBase.h"
#include "DopeSheet/Tracks/DopeSheetTrackViewModel.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/EdNodes/MGEdNode_Montage.h"
#include "Graph/MontageEdGraph.h"
#include "Styling/AppStyle.h"
#include "Tracks/MontageTrack_Sequences.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "SMontageGraphDopeSheet"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SMontageGraphDopeSheet::Construct(const FArguments&                 InArgs,
                                          TSharedPtr<FDopeSheetController> TimelineController)
{
	Controller = TimelineController;

	ChildSlot
	[
		SNew(SBorder)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(0)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(DopeSheetWidget, SAnimDopeSheet, Controller)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Bottom)
			.Padding(4.f, 4.f)
			[
				SNew(SComboButton)
				.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.HasDownArrow(false)
				.ToolTipText(LOCTEXT("DopeSheetOptionsTooltip", "DopeSheet view options"))
				.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
				{
					FMenuBuilder MenuBuilder(false, nullptr);
					MenuBuilder.AddMenuEntry(
						LOCTEXT("HorizontalLayoutLabel", "Side by Side"),
						LOCTEXT("HorizontalLayoutTooltip", "Show selected nodes side by side with blend-time overlap"),
						FSlateIcon(),
						// The menu is a floating window that can outlive this widget.
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this]()
							{
								bHorizontalLayout = !bHorizontalLayout;
								RefreshLayout();
							}),
							FCanExecuteAction(),
							FIsActionChecked::CreateSPLambda(this, [this]() { return bHorizontalLayout; })
						),
						NAME_None,
						EUserInterfaceActionType::ToggleButton
					);
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Settings"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

int32 SMontageGraphDopeSheet::OnPaint(const FPaintArgs&        Args, const FGeometry& AllottedGeometry,
                                         const FSlateRect&        MyCullingRect,
                                         FSlateWindowElementList& OutDrawElements, int32 LayerId,
                                         const FWidgetStyle&      InWidgetStyle,
                                         bool                     bParentEnabled) const
{
	LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
	                         bParentEnabled);


	return LayerId;
}

/** Depth-first walk of a node's tracks, sub-tracks included. */
static void CollectTracksRecursive(UDopeSheetTrackBase* Track, TArray<UDopeSheetTrackBase*>& Out)
{
	if (!Track || Out.Contains(Track))
	{
		return;
	}

	Out.Add(Track);
	for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
	{
		CollectTracksRecursive(SubTrack, Out);
	}
}

void SMontageGraphDopeSheet::BindTrackDelegates()
{
	// Every track, not just MontageTracks[0].
	//
	// Only the sequences track used to be bound, so editing a collision window or a gameplay event
	// marked nothing stale and the change appeared only after a manual save — which is the reported
	// bug.  Sub-tracks are bound too: they are edited through their parent's row and never appear in
	// CombinedTracks, so binding by row would have missed them again.
	for (UMGEdNode_Montage* Node : SelectedNodes)
	{
		if (!Node)
		{
			continue;
		}

		// The node as well as its tracks: a track added to it is by definition not bound yet.
		Node->OnTracksChanged.AddSP(this, &SMontageGraphDopeSheet::OnNodeTracksChanged);
		BoundNodes.Add(Node);

		TArray<UDopeSheetTrackBase*> NodeTracks;
		for (UDopeSheetTrackBase* Track : Node->MontageTracks)
		{
			CollectTracksRecursive(Track, NodeTracks);
		}

		for (UDopeSheetTrackBase* Track : NodeTracks)
		{
			// Payload binding rather than a capturing lambda so RemoveAll(this) still unbinds it —
			// a lambda would need its own handle kept per track, and one missed handle is a
			// dangling call into a destroyed widget.
			Track->OnTrackPropertiesChanged.AddSP(
				this, &SMontageGraphDopeSheet::OnTrackChanged,
				TWeakObjectPtr<UMGEdNode_Montage>(Node), TWeakObjectPtr<UDopeSheetTrackBase>(Track));

			BoundTracks.Add(Track);
		}
	}
}

void SMontageGraphDopeSheet::UnbindTrackDelegates()
{
	for (const TWeakObjectPtr<UDopeSheetTrackBase>& Weak : BoundTracks)
	{
		if (UDopeSheetTrackBase* Track = Weak.Get())
		{
			Track->OnTrackPropertiesChanged.RemoveAll(this);
		}
	}
	BoundTracks.Empty();

	for (const TWeakObjectPtr<UMGEdNode_Montage>& Weak : BoundNodes)
	{
		if (UMGEdNode_Montage* Node = Weak.Get())
		{
			Node->OnTracksChanged.RemoveAll(this);
		}
	}
	BoundNodes.Empty();
}

void SMontageGraphDopeSheet::OnTrackChanged(TWeakObjectPtr<UMGEdNode_Montage> WeakNode,
                                            TWeakObjectPtr<UDopeSheetTrackBase> WeakTrack)
{
	UDopeSheetTrackBase* Track = WeakTrack.Get();
	if (!WeakNode.IsValid())
	{
		return;
	}

	// Nothing to schedule and nothing to dirty here: the track did both before it broadcast.  Doing it
	// from this widget as well is what made the bake depend on which tracks the widget had bound -- and
	// a track added after the node was selected never was, so its collision windows never baked.

	// A reordered list -- a drag, or the undo of one -- reports here like any other track change.
	bTrackSyncPending = true;

	// Only a structural change moves the rows or the section layout; a decorator edit repaints
	// itself.  Re-framing the view on every property change fights the designer's own scroll.
	if (Track && Track->IsStructuralBake())
	{
		RefreshLayout();
	}
}

void SMontageGraphDopeSheet::OnNodeTracksChanged()
{
	// Rows and bindings are re-read on the next tick, never inside the broadcast: the controller that
	// added the track may still be walking its view models.
	bTrackSyncPending = true;
}

void SMontageGraphDopeSheet::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bTrackSyncPending)
	{
		bTrackSyncPending = false;
		SyncTracksWithNodes();
	}
}

void SMontageGraphDopeSheet::SyncTracksWithNodes()
{
	if (!Controller || SelectedNodes.IsEmpty())
	{
		return;
	}

	TArray<UDopeSheetTrackBase*> NodeTracks;
	for (UMGEdNode_Montage* Node : SelectedNodes)
	{
		if (!Node)
		{
			continue;
		}
		for (UDopeSheetTrackBase* Track : Node->MontageTracks)
		{
			if (Track)
			{
				NodeTracks.Add(Track);
			}
		}
	}

	// Compared against the view models, not CombinedTracks: a restored sub-track list only shows up there,
	// because CombinedTracks holds the roots and reads their children live.
	TArray<const UDopeSheetTrackBase*> Shown;
	for (const FDopeSheetTrackViewModelRef& Root : Controller->RootTracks)
	{
		Shown.Add(Root->ObjPtr);
		for (const FDopeSheetTrackViewModelRef& Child : Root->Children)
		{
			Shown.Add(Child->ObjPtr);
		}
	}

	TArray<const UDopeSheetTrackBase*> Authored;
	for (UDopeSheetTrackBase* Track : NodeTracks)
	{
		if (!Controller->IsCollectionVisible(Track->CollectionName))
		{
			continue;
		}
		Authored.Add(Track);
		for (UDopeSheetTrackBase* SubTrack : Track->SubTracks)
		{
			Authored.Add(SubTrack);
		}
	}

	if (Shown == Authored)
	{
		// The rows already match, but a track the controller added is shown without having been bound
		// here.  Re-bind so its broadcasts reach OnTrackChanged like every other track's.
		bool bAllBound = true;
		for (UMGEdNode_Montage* Node : SelectedNodes)
		{
			if (!Node)
			{
				continue;
			}

			TArray<UDopeSheetTrackBase*> NodeAll;
			for (UDopeSheetTrackBase* Track : Node->MontageTracks)
			{
				CollectTracksRecursive(Track, NodeAll);
			}

			for (const UDopeSheetTrackBase* Track : NodeAll)
			{
				if (!BoundTracks.ContainsByPredicate(
					[Track](const TWeakObjectPtr<UDopeSheetTrackBase>& Bound) { return Bound.Get() == Track; }))
				{
					bAllBound = false;
					break;
				}
			}

			if (!bAllBound)
			{
				break;
			}
		}

		if (!bAllBound)
		{
			UnbindTrackDelegates();
			BindTrackDelegates();
		}
		return;
	}

	UnbindTrackDelegates();
	CombinedTracks = MoveTemp(NodeTracks);
	BindTrackDelegates();

	Controller->SetTracksSource(CombinedTracks, SelectedNodes[0]);
	RefreshTrackOffsets();
}
void SMontageGraphDopeSheet::SetMontageCellViews()
{
	if (!Controller || SelectedNodes.Num() == 0)
	{
		return;
	}

	Controller->Reset();

	const auto GetSequenceTrack = [](const UMGEdNode_Montage* Node) -> UMontageTrack_Sequences*
	{
		return Node && Node->MontageTracks.Num() > 0 ? Cast<UMontageTrack_Sequences>(Node->MontageTracks[0]) : nullptr;
	};

	const auto GetNodeDuration = [](const UMontageTrack_Sequences* SeqTrack)
	{
		double Duration = 0.0;
		for (const UDopeSheetTrackSegment* Segment : SeqTrack->Segments)
		{
			const UMontageTrackAnimSegment* MontagePart = Cast<UMontageTrackAnimSegment>(Segment);
			if (MontagePart && MontagePart->AnimSequence)
			{
				Duration += MontagePart->AnimSequence->GetPlayLength();
			}
		}
		return Duration;
	};

	// The view sections are one contiguous run of frame cells, starting at zero.
	const auto AddNodeSections = [this](const UMontageTrack_Sequences* SeqTrack, double StartTime)
	{
		double NodeDuration = 0.0;
		for (const UDopeSheetTrackSegment* Segment : SeqTrack->Segments)
		{
			const UMontageTrackAnimSegment* MontagePart = Cast<UMontageTrackAnimSegment>(Segment);
			if (!MontagePart || !MontagePart->AnimSequence)
			{
				continue;
			}

			const double PlayLength = MontagePart->AnimSequence->GetPlayLength();
			Controller->AddViewSection(FDopeSheetViewSection(
				FMath::Max(1, MontagePart->AnimSequence->GetNumberOfSampledKeys() - 1),
				StartTime + NodeDuration,
				StartTime + NodeDuration + PlayLength));

			NodeDuration += PlayLength;
		}
	};

	if (!bHorizontalLayout)
	{
		// Stacked: every node's rows start at zero, so the cells follow the longest node rather than
		// running every node end to end past rows that stopped long before.
		const UMontageTrack_Sequences* Longest = nullptr;
		double LongestDuration = -1.0;
		for (const UMGEdNode_Montage* Node : SelectedNodes)
		{
			if (const UMontageTrack_Sequences* SeqTrack = GetSequenceTrack(Node))
			{
				const double Duration = GetNodeDuration(SeqTrack);
				if (Duration > LongestDuration)
				{
					LongestDuration = Duration;
					Longest         = SeqTrack;
				}
			}
		}

		if (Longest)
		{
			AddNodeSections(Longest, 0.0);
		}
		return;
	}

	double AccumulatedPlayTime = 0.0;
	for (int32 NodeIdx = 0; NodeIdx < SelectedNodes.Num(); NodeIdx++)
	{
		const UMontageTrack_Sequences* SeqTrack = GetSequenceTrack(SelectedNodes[NodeIdx]);
		if (!SeqTrack)
		{
			continue;
		}

		AddNodeSections(SeqTrack, AccumulatedPlayTime);

		// The next node starts (blend out) seconds before this one ends.
		const double NodeDuration = GetNodeDuration(SeqTrack);
		const double Advance = NodeIdx < SelectedNodes.Num() - 1
			? FMath::Max(0.0, NodeDuration - static_cast<double>(SeqTrack->BlendOutSettings.Blend.BlendTime))
			: NodeDuration;

		AccumulatedPlayTime += Advance;
	}
}


void SMontageGraphDopeSheet::SetSelection(UMGEdNode_Montage* NewSelection)
{
	TArray<TArray<UMGEdNode_Montage*>> SingleChain;
	SingleChain.Add({NewSelection});
	SetMultiSelection(SingleChain);
}

void SMontageGraphDopeSheet::SetMultiSelection(const TArray<TArray<UMGEdNode_Montage*>>& OrderedChains)
{
	UnbindTrackDelegates();

	SelectedNodes.Empty();
	CombinedTracks.Empty();

	// Flatten all chains into SelectedNodes and build CombinedTracks
	for (const TArray<UMGEdNode_Montage*>& Chain : OrderedChains)
	{
		for (UMGEdNode_Montage* Node : Chain)
		{
			if (!Node)
			{
				continue;
			}

			SelectedNodes.Add(Node);

			for (UDopeSheetTrackBase* Track : Node->MontageTracks)
			{
				if (Track)
				{
					CombinedTracks.Add(Track);
				}
			}
		}
	}

	BindTrackDelegates();

	if (CombinedTracks.Num() > 0)
	{
		SetMontageCellViews();
		Controller->SetTracksSource(CombinedTracks, SelectedNodes.Num() > 0 ? SelectedNodes[0] : nullptr);
		RefreshTrackOffsets();
		Controller->FrameViewRange();
	}
}

void SMontageGraphDopeSheet::RefreshLayout()
{
	if (!Controller || SelectedNodes.Num() == 0)
	{
		return;
	}

	SetMontageCellViews();
	RefreshTrackOffsets();
	Controller->FrameViewRange();
}

void SMontageGraphDopeSheet::RefreshTrackOffsets()
{
	if (!Controller)
	{
		return;
	}

	// Reset all offsets — vertical mode keeps every track at 0
	for (auto& TrackModel : Controller->RootTracks)
	{
		TrackModel->DisplayTimeOffset = 0.0;
		for (const FDopeSheetTrackViewModelRef& Child : TrackModel->Children)
		{
			Child->DisplayTimeOffset = 0.0;
		}
	}

	if (!bHorizontalLayout || SelectedNodes.Num() <= 1)
	{
		return;
	}

	double AccumulatedOffset = 0.0;
	for (int32 NodeIdx = 0; NodeIdx < SelectedNodes.Num(); NodeIdx++)
	{
		UMGEdNode_Montage* Node = SelectedNodes[NodeIdx];

		// Apply offset to every track ViewModel belonging to this node
		for (UDopeSheetTrackBase* Track : Node->MontageTracks)
		{
			for (auto& TrackModel : Controller->RootTracks)
			{
				if (TrackModel->ObjPtr == Track)
				{
					// Sub-tracks sit on the same node timeline as their parent.
					TrackModel->DisplayTimeOffset = AccumulatedOffset;
					for (const FDopeSheetTrackViewModelRef& Child : TrackModel->Children)
					{
						Child->DisplayTimeOffset = AccumulatedOffset;
					}
					break;
				}
			}
		}

		// Compute offset for the next node: this node's duration minus its blend-out time
		if (NodeIdx < SelectedNodes.Num() - 1 && Node->MontageTracks.Num() > 0)
		{
			if (UMontageTrack_Sequences* SeqTrack = Cast<UMontageTrack_Sequences>(Node->MontageTracks[0]))
			{
				double NodeDuration = 0.0;
				float  BlendOutTime = 0.f;
				for (UDopeSheetTrackSegment* Sec : SeqTrack->Segments)
				{
					if (UMontageTrackAnimSegment* SeqSec = Cast<UMontageTrackAnimSegment>(Sec))
					{
						if (SeqSec->AnimSequence)
						{
							NodeDuration += SeqSec->AnimSequence->GetPlayLength();
						}
						BlendOutTime = SeqTrack->BlendOutSettings.Blend.BlendTime;
					}
				}
				AccumulatedOffset += FMath::Max(0.0, NodeDuration - static_cast<double>(BlendOutTime));
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
