// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "SDopeSheetOutliner.h"

#include "DopeSheetController.h"
#include "Tracks/DopeSheetTrackBase.h"
#include "Tracks/DopeSheetTrackViewModel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Views/STreeView.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Styling/AppStyle.h"


using FTrackRowCanAcceptDrop = STableRow<FDopeSheetTrackViewModelRef>::FOnCanAcceptDrop;
using FTrackRowAcceptDrop    = STableRow<FDopeSheetTrackViewModelRef>::FOnAcceptDrop;

/** Tracks dragged in the outliner toward a new place in their own list. */
class FDopeSheetTrackDragDropOp : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FDopeSheetTrackDragDropOp, FDecoratedDragDropOp)

	/** Weak: an undo or a rebuild during the drag can take a track away. */
	TArray<TWeakObjectPtr<UDopeSheetTrackBase>> Tracks;

	TArray<UDopeSheetTrackBase*> GetTracks() const
	{
		TArray<UDopeSheetTrackBase*> Resolved;
		for (const TWeakObjectPtr<UDopeSheetTrackBase>& Track : Tracks)
		{
			if (UDopeSheetTrackBase* Live = Track.Get())
			{
				Resolved.Add(Live);
			}
		}
		return Resolved;
	}

	static TSharedRef<FDopeSheetTrackDragDropOp> New(const TArray<UDopeSheetTrackBase*>& InTracks)
	{
		TSharedRef<FDopeSheetTrackDragDropOp> Operation = MakeShared<FDopeSheetTrackDragDropOp>();
		for (UDopeSheetTrackBase* Track : InTracks)
		{
			Operation->Tracks.Add(Track);
		}

		const bool bSingle = InTracks.Num() == 1;
		Operation->CurrentHoverText = bSingle
			? InTracks[0]->GetTrackName()
			: FText::Format(NSLOCTEXT("DopeSheetOutliner", "DragTracks", "{0} Tracks"), InTracks.Num());
		Operation->CurrentIconBrush = bSingle ? InTracks[0]->GetTrackIcon().GetOptionalIcon() : nullptr;
		Operation->SetupDefaults();
		Operation->Construct();
		return Operation;
	}
};

class SDopeSheetOutlinerRow : public STableRow<FDopeSheetTrackViewModelRef>
{
	SLATE_BEGIN_ARGS(SDopeSheetOutlinerRow)
		{
		}

		SLATE_EVENT(FOnClicked, OnAddSubTrackClicked)
		SLATE_EVENT(FOnDragDetected, OnDragDetected)
		SLATE_EVENT(FOnTableRowDragLeave, OnDragLeave)
		SLATE_EVENT(FTrackRowCanAcceptDrop, OnCanAcceptDrop)
		SLATE_EVENT(FTrackRowAcceptDrop, OnAcceptDrop)
	SLATE_END_ARGS()


	TSharedPtr<SHorizontalBox> InnerRow;

	// Deliberately NOT overridden to a constant.  Returning true unconditionally drew every
	// expander arrow in the expanded state regardless of the item's real expansion, so a collapsed
	// track looked open while its children were hidden.

	void Construct(const FArguments&           InArgs, const TSharedRef<STableViewBase>& InOwnerTable,
	               FDopeSheetTrackViewModelRef TrackModel)
	{
		STableRow<FDopeSheetTrackViewModelRef>::Construct(
			STableRow<FDopeSheetTrackViewModelRef>::FArguments()
			.Padding(0.0f)
			.OnDragDetected(InArgs._OnDragDetected)
			.OnDragLeave(InArgs._OnDragLeave)
			.OnCanAcceptDrop(InArgs._OnCanAcceptDrop)
			.OnAcceptDrop(InArgs._OnAcceptDrop),
			InOwnerTable);

		UDopeSheetTrackBase* TrackPtr = TrackModel->ObjPtr;
		if (!TrackPtr) { return; }




		// Separator + content, mirroring the timeline row exactly.  The two panes are separate
		// widget hierarchies scrolled in lockstep, so a divider that exists in only one of them is
		// a permanent vertical offset between them.
		ChildSlot
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride_Lambda([TrackModel] { return FOptionalSize(TrackModel->GetSeparatorAbove()); })
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("WhiteBrush"))
					.ColorAndOpacity_Lambda([TrackModel] { return FSlateColor(TrackModel->GetSeparatorColor()); })
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.MinDesiredHeight_Lambda([TrackModel] { return FOptionalSize(TrackModel->GetTrackHeight()); })
				.MaxDesiredHeight_Lambda([TrackModel] { return FOptionalSize(TrackModel->GetTrackHeight()); })
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(TrackPtr->GetSectionColor().Desaturate(.75f))
				.Padding(0.f)
				.VAlign(VAlign_Fill)
				.HAlign(HAlign_Fill)
				[
					SAssignNew(InnerRow, SHorizontalBox)
					+ SHorizontalBox::Slot()
					.MinWidth(15.f)
					.MaxWidth(15.f)
					.FillWidth(1.f)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("WhiteBrush"))
						.ColorAndOpacity(TrackPtr->GetTrackColor())
					]
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Fill)
					.AutoWidth()
					.Padding(2.0f, 0.f)
					[
						SNew(SExpanderArrow, SharedThis(this))
						.IndentAmount(10.0f)
						.ShouldDrawWires(true)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Left)
					.AutoWidth()
					[
						SNew(SScaleBox)
						.Stretch(EStretch::ScaleToFit)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
							.Image(TrackPtr->GetTrackIcon().GetSmallIcon())
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Fill)
					.Padding(4.0f, 0.f)
					[
						SNew(STextBlock)
						.Justification(ETextJustify::Left)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.AutoWrapText(false)
						.WrapTextAt(300.f)
						.Text(TrackPtr->GetTrackName())
					]
				
					]
				]
			]
		];

		if (TrackModel->ObjPtr->CanCreateSubTracks())
		{
			FSlateFontInfo SmallLayoutFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);
			InnerRow->AddSlot()
					.FillWidth(1.f)
					.VAlign(VAlign_Fill)
					.HAlign(HAlign_Right)
					.Padding(4.0f, 4.f)
			[
				SNew(SButton)
				.HAlign(HAlign_Fill)
				.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.ForegroundColor(FSlateColor::UseForeground())
				.OnClicked(InArgs._OnAddSubTrackClicked)
				.ToolTipText(NSLOCTEXT("DopeSheetOutliner", "AddSubTrackButton", "Add a new sub-track"))
				.ContentPadding(2)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Fill)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Plus"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Right)
					.FillWidth(1.f)
					[
						SNew(STextBlock)
						.Text(FText(NSLOCTEXT("DopeSheetOutliner", "AddSubTrackButton", "Track")))
						.Font(SmallLayoutFont)
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			];
		}
	}
};


TSharedRef<ITableRow> SDopeSheetOutliner::MakeTableRowWidget(
	FDopeSheetTrackViewModelRef       InItem,
	const TSharedRef<STableViewBase>& TableViewBase)
{
	return SNew(SDopeSheetOutlinerRow, TableViewBase, InItem)
		.OnAddSubTrackClicked(this, &SDopeSheetOutliner::OnAddTrackClicked, InItem)
		.OnDragDetected(this, &SDopeSheetOutliner::OnRowDragDetected, InItem)
		.OnDragLeave(this, &SDopeSheetOutliner::OnRowDragLeave)
		.OnCanAcceptDrop(this, &SDopeSheetOutliner::OnRowCanAcceptDrop)
		.OnAcceptDrop(this, &SDopeSheetOutliner::OnRowAcceptDrop);
}

void SDopeSheetOutliner::HandleGetChildren(FDopeSheetTrackViewModelRef          InItem,
                                                TArray<FDopeSheetTrackViewModelRef>& OutChildren)
{
	OutChildren.Append(InItem->Children);
}

void SDopeSheetOutliner::SetExpansionRecursive(FDopeSheetTrackViewModelRef InItem, bool bShouldBeExpanded)
{
	SetItemExpansion(InItem, bShouldBeExpanded);
	
	for (FDopeSheetTrackViewModelRef ChildModel : InItem->Children)
	{
		if (ChildModel->ObjPtr)
		{
			ChildModel->ObjPtr->bIsExpanded = bShouldBeExpanded;

			SetExpansionRecursive(ChildModel, bShouldBeExpanded);
		}
	}
}

void SDopeSheetOutliner::OnExpansionChanged(TSharedRef<FDopeSheetTrackViewModel> ItemExpanded, bool bShouldBeExpanded)
{
	if (Controller.IsValid())
	{
		Controller->OnTrackExpanded(ItemExpanded, bShouldBeExpanded);
	}
}

void SDopeSheetOutliner::Construct(const FArguments& InArgs, TSharedPtr<FDopeSheetController> InController)
{
	check(InController)
	Controller = InController;
	Controller->OnUpdate.AddSPLambda(this, [this](EDopeSheetFlags UpdatedFlags)
	{
		if (EnumHasAnyFlags(UpdatedFlags, EDopeSheetFlags::RebuildTracks | EDopeSheetFlags::VLayoutChanged))
		{
			RequestTreeRefresh();
		}
	});

	
	STreeView<FDopeSheetTrackViewModelRef>::FArguments SuperArgs;
	SuperArgs.TreeViewStyle(&FAppStyle::Get().GetWidgetStyle<FTableViewStyle>("PropertyTable.InViewport.ListView"));
	SuperArgs.TreeItemsSource(&Controller->RootTracks);
	SuperArgs.SelectionMode(ESelectionMode::Multi);
	SuperArgs.OnExpansionChanged(this, &SDopeSheetOutliner::OnExpansionChanged);
	SuperArgs.OnSetExpansionRecursive(this, &SDopeSheetOutliner::SetExpansionRecursive);
	SuperArgs.OnGenerateRow(this, &SDopeSheetOutliner::MakeTableRowWidget);
	SuperArgs.OnGetChildren(this, &SDopeSheetOutliner::HandleGetChildren);
	SuperArgs.ExternalScrollbar(InArgs._ExternalScrollbar);
	SuperArgs.AllowOverscroll(EAllowOverscroll::No);
	SuperArgs.OnContextMenuOpening(this, &SDopeSheetOutliner::OnContextMenuOpening);
	SuperArgs.OnSelectionChanged(this, &SDopeSheetOutliner::OnSelectionChanged);

	STreeView<FDopeSheetTrackViewModelRef>::Construct(SuperArgs);
}

void SDopeSheetOutliner::OnSelectionChanged(TSharedPtr<FDopeSheetTrackViewModel> Item, ESelectInfo::Type SelectInfo)
{
	if (!Controller.IsValid())
	{
		return;
	}

	Controller->SelectedTracks.Reset();
	for (const FDopeSheetTrackViewModelRef& Selected : GetSelectedItems())
	{
		if (Selected->ObjPtr)
		{
			Controller->SelectedTracks.Add(Selected->ObjPtr);
		}
	}
}

FReply SDopeSheetOutliner::OnAddTrackClicked(FDopeSheetTrackViewModelRef ParentTrack)
{
	
	TArray<UClass*> TrackClasses;
	ParentTrack->ObjPtr->GetSubTrackClasses(TrackClasses);
	
	const bool   bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

	MenuBuilder.BeginSection("AddTrack", NSLOCTEXT("DopeSheetOutliner", "AddTrackMenuHeader", "Add New Track"));
	{
		
		// Iterate over all loaded UClasses to find subclasses of UDopeSheetTrackBase
		for (UClass* Class : TrackClasses)
		{
			if (!Class->HasAnyClassFlags(CLASS_Abstract) && Class->IsChildOf(UDopeSheetTrackBase::StaticClass()))
			{
				UDopeSheetTrackBase* TrackCDO = Class->GetDefaultObject<UDopeSheetTrackBase>();
				MenuBuilder.AddMenuEntry(
					TrackCDO->GetTrackName(),
					TrackCDO->GetTrackName(),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SDopeSheetOutliner::OnAddTrackSelected, Class, ParentTrack))
					);

			}
		}
	}
	MenuBuilder.EndSection();


	// Show the menu anchored to the add button
	FSlateApplication::Get().PushMenu(
		AsShared(),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
		);

	return FReply::Handled();
}

FReply SDopeSheetOutliner::OnRemoveTrackClicked()
{
	const FScopedTransaction Transaction(NSLOCTEXT("DopeSheet", "RemoveDopeSheetTracks_Transaction", "Remove DopeSheet Tracks"), !GIsTransacting);
	for (auto TrackModelRef : SelectedItems)
	{
		Controller->RemoveTrack(TrackModelRef);
	}

	return FReply::Handled();
}

void SDopeSheetOutliner::OnAddTrackSelected(UClass* TrackClass, FDopeSheetTrackViewModelRef ModelRef)
{
	Controller->AddSubTrackToSelected(TrackClass, ModelRef);
}

void SDopeSheetOutliner::SetFilterText(const FText& Text)
{
	// NOT WIRED UP.  The search box calls this on every keystroke but nothing filters: the tree's
	// items source is the controller's RootTracks, and hiding rows would have to happen there so
	// that VisibleTracks, Rows and the timeline pane agree -- filtering only the tree would put the
	// two panes permanently out of step.  Left as a refresh so the box is at least harmless.
	RequestTreeRefresh();
};

TSharedPtr<SWidget> SDopeSheetOutliner::OnContextMenuOpening()
{
	if (SelectedItems.IsEmpty())
	{
		// Empty-space right-click: offer adding a new root-level track
		TArray<UClass*> RootTrackClasses;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->HasAnyClassFlags(CLASS_Abstract) && Class->IsChildOf(UDopeSheetTrackBase::StaticClass()))
			{
			
				RootTrackClasses.Add(Class);
			}
		}

		if (RootTrackClasses.IsEmpty())
		{
			return nullptr;
		}

		FMenuBuilder MenuBuilder(true, nullptr);
		MenuBuilder.BeginSection("AddTrack", NSLOCTEXT("DopeSheetOutliner", "AddTrackHeader", "Add Track"));
		{
			for (UClass* Class : RootTrackClasses)
			{
				UDopeSheetTrackBase* CDO = Class->GetDefaultObject<UDopeSheetTrackBase>();
				if (CDO->bAllowAdd)
				{
					MenuBuilder.AddMenuEntry(
						CDO->GetTrackName(),
						CDO->GetTrackName(),
						CDO->GetTrackIcon(),
						FUIAction(FExecuteAction::CreateSP(this, &SDopeSheetOutliner::OnAddRootTrackSelected, Class))
						);
				}
			}
		}
		MenuBuilder.EndSection();
		return MenuBuilder.MakeWidget();
	}

	FMenuBuilder MenuBuilder(true, nullptr);

	// ---------------------------------------------------------------
	// Collections section
	// ---------------------------------------------------------------
	MenuBuilder.BeginSection("Collections", NSLOCTEXT("DopeSheetOutliner", "CollectionsSectionHeader", "Move to Collection"));
	{
		// Existing collections
		TSet<FName> ExistingCollections = Controller->GetAllCollectionNames();
		for (const FName& Name : ExistingCollections)
		{
			MenuBuilder.AddMenuEntry(
				FText::FromName(Name),
				NSLOCTEXT("DopeSheetOutliner", "MoveToCollectionTip", "Move selected tracks to this collection"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SDopeSheetOutliner::AssignSelectedTracksToCollection, Name))
			);
		}

		// Inline "New Collection" text entry
		TSharedRef<SEditableTextBox> NameBox =
			SNew(SEditableTextBox)
			.HintText(NSLOCTEXT("DopeSheetOutliner", "NewCollectionHint", "New collection name..."))
			.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
			{
				if (CommitType == ETextCommit::OnEnter && !Text.IsEmpty())
				{
					AssignSelectedTracksToCollection(FName(*Text.ToString()));
					FSlateApplication::Get().DismissAllMenus();
				}
			});

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(4.f, 2.f)
			.FillWidth(1.f)
			[
				NameBox
			],
			NSLOCTEXT("DopeSheetOutliner", "NewCollectionLabel", "New Collection"),
			/*bNoIndent=*/false
		);
	}
	MenuBuilder.EndSection();

	// ---------------------------------------------------------------
	// Track-specific actions (deduplicated by class)
	// ---------------------------------------------------------------
	bool bAllSelectedDeletable = true;
	TSet<UClass*> VisitedClasses;
	bool bAddedTrackSection = false;
	for (const FDopeSheetTrackViewModelRef& TrackModel : SelectedItems)
	{
		UDopeSheetTrackBase* Track = TrackModel->ObjPtr;
		if (!Track) { continue; }

		if (!Track->bAllowDelete)
		{
			bAllSelectedDeletable = false;
		}

		if (VisitedClasses.Contains(Track->GetClass())) { continue; }
		VisitedClasses.Add(Track->GetClass());

		if (!bAddedTrackSection)
		{
			MenuBuilder.BeginSection("TrackActions", NSLOCTEXT("DopeSheetOutliner", "TrackActionsSectionHeader", "Track"));
			bAddedTrackSection = true;
		}
		Track->BuildContextMenuActions(MenuBuilder);
	}

	// "Delete Track" — only shown when every selected track permits deletion.
	if (bAllSelectedDeletable)
	{
		if (!bAddedTrackSection)
		{
			MenuBuilder.BeginSection("TrackActions", NSLOCTEXT("DopeSheetOutliner", "TrackActionsSectionHeader", "Track"));
			bAddedTrackSection = true;
		}
		MenuBuilder.AddMenuEntry(
			NSLOCTEXT("DopeSheetOutliner", "DeleteTrack", "Delete Track"),
			NSLOCTEXT("DopeSheetOutliner", "DeleteTrackTip", "Remove the selected track(s) from this node"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateSPLambda(this, [this]() { OnRemoveTrackClicked(); }))
		);
	}

	if (bAddedTrackSection)
	{
		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

void SDopeSheetOutliner::AssignSelectedTracksToCollection(FName CollectionName)
{
	TArray<UDopeSheetTrackBase*> Tracks;
	for (const FDopeSheetTrackViewModelRef& Item : SelectedItems)
	{
		if (Item->ObjPtr)
		{
			Tracks.Add(Item->ObjPtr);
		}
	}
	Controller->MoveTracksToCollection(Tracks, CollectionName);
}

void SDopeSheetOutliner::OnAddRootTrackSelected(UClass* TrackClass)
{
	if (Controller.IsValid())
	{
		Controller->AddTrackToSelected(TrackClass);
	}
}

FReply SDopeSheetOutliner::OnRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent,
											 FDopeSheetTrackViewModelRef Item)
{
	UDopeSheetTrackBase* const Grabbed = Item->ObjPtr;
	if (!Grabbed || !Controller.IsValid() || !MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return FReply::Unhandled();
	}

	// A selected row carries the rest of the selection along, as far as it shares the row's list; an
	// unselected row moves alone.
	TArray<UDopeSheetTrackBase*> Candidates;
	if (IsItemSelected(Item))
	{
		for (const FDopeSheetTrackViewModelRef& Selected : GetSelectedItems())
		{
			if (Selected->ObjPtr)
			{
				Candidates.AddUnique(Selected->ObjPtr);
			}
		}
	}

	const TArray<UDopeSheetTrackBase*> Dragged = Controller->GetMovableSiblings(Grabbed, Candidates);
	if (Dragged.IsEmpty())
	{
		return FReply::Unhandled();
	}

	return FReply::Handled().BeginDragDrop(FDopeSheetTrackDragDropOp::New(Dragged));
}

void SDopeSheetOutliner::OnRowDragLeave(const FDragDropEvent& DragDropEvent)
{
	if (const TSharedPtr<FDopeSheetTrackDragDropOp> Operation = DragDropEvent.GetOperationAs<FDopeSheetTrackDragDropOp>())
	{
		Operation->ResetToDefaultToolTip();
	}
}

TOptional<EItemDropZone> SDopeSheetOutliner::OnRowCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone,
															   FDopeSheetTrackViewModelRef TargetItem)
{
	const TSharedPtr<FDopeSheetTrackDragDropOp> Operation = DragDropEvent.GetOperationAs<FDopeSheetTrackDragDropOp>();
	if (!Operation.IsValid() || !Controller.IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	const TArray<UDopeSheetTrackBase*> Dragged = Operation->GetTracks();
	UDopeSheetTrackBase* const         Target  = TargetItem->ObjPtr;

	// A reorder has nothing to drop "onto".  The middle of a row resolves along the direction of travel, so a
	// track dragged down lands under the row it is over and one dragged up lands above it.
	bool bAfter = DropZone == EItemDropZone::BelowItem;
	if (DropZone == EItemDropZone::OntoItem && !Dragged.IsEmpty())
	{
		bAfter = Controller->GetTrackListIndex(Target) > Controller->GetTrackListIndex(Dragged[0]);
	}

	const bool bCanDrop = Controller->CanMoveTracks(Dragged, Target, bAfter);
	Operation->SetToolTip(Operation->GetDefaultHoverText(),
		FAppStyle::GetBrush(bCanDrop ? TEXT("Graph.ConnectorFeedback.OK") : TEXT("Graph.ConnectorFeedback.Error")));

	if (!bCanDrop)
	{
		return TOptional<EItemDropZone>();
	}
	return bAfter ? EItemDropZone::BelowItem : EItemDropZone::AboveItem;
}

FReply SDopeSheetOutliner::OnRowAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone,
										   FDopeSheetTrackViewModelRef TargetItem)
{
	const TSharedPtr<FDopeSheetTrackDragDropOp> Operation = DragDropEvent.GetOperationAs<FDopeSheetTrackDragDropOp>();
	if (!Operation.IsValid() || !Controller.IsValid())
	{
		return FReply::Unhandled();
	}

	// The move rebuilds every row's view model, and the tree keys expansion and selection by view model, so
	// both are carried across by track.
	TSet<const UDopeSheetTrackBase*> Expanded;
	for (const FDopeSheetTrackViewModelRef& Root : Controller->RootTracks)
	{
		if (IsItemExpanded(Root))
		{
			Expanded.Add(Root->ObjPtr);
		}
	}

	const TArray<UDopeSheetTrackBase*> Dragged = Operation->GetTracks();
	if (!Controller->MoveTracks(Dragged, TargetItem->ObjPtr, DropZone == EItemDropZone::BelowItem))
	{
		return FReply::Unhandled();
	}

	ClearSelection();
	for (const FDopeSheetTrackViewModelRef& Root : Controller->RootTracks)
	{
		if (Expanded.Contains(Root->ObjPtr))
		{
			SetItemExpansion(Root, true);
		}
		if (Dragged.Contains(Root->ObjPtr))
		{
			SetItemSelection(Root, true, ESelectInfo::Direct);
		}
		for (const FDopeSheetTrackViewModelRef& Child : Root->Children)
		{
			if (Dragged.Contains(Child->ObjPtr))
			{
				SetItemSelection(Child, true, ESelectInfo::Direct);
			}
		}
	}
	return FReply::Handled();
}
