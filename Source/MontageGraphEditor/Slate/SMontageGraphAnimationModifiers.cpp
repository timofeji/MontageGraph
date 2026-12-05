// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "Slate/SMontageGraphAnimationModifiers.h"

#include "Animation/MontageGraphAnimationModifiers.h"
#include "Animation/AnimSequence.h"
#include "AnimationModifier.h"
#include "AnimationModifiersAssetUserData.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "IDetailsView.h"
#include "MontageGraphEditorLog.h"
#include "PropertyEditorModule.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MontageGraphAnimationModifiersPanel"

namespace
{
	class FGraphModifierClassFilter : public IClassViewerFilter
	{
	public:
		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& Options, const UClass* Class,
			TSharedRef<FClassViewerFilterFuncs> FilterFuncs) override
		{
			return UMontageGraphAnimationModifiers::IsUsableModifierClass(Class) && !Class->HasAnyClassFlags(CLASS_Hidden);
		}
		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& Options,
			const TSharedRef<const IUnloadedBlueprintData> Class, TSharedRef<FClassViewerFilterFuncs> FilterFuncs) override
		{
			return Class->IsChildOf(UAnimationModifier::StaticClass())
				&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Hidden);
		}
	};
}

void SMontageGraphAnimationModifiers::Construct(const FArguments& InArgs)
{
	FDetailsViewArgs Args;
	Args.bUpdatesFromSelection = false;
	Args.bHideSelectionTip = true;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Args.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
	ModifierDetails = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(Args);
	// Persona's class customization assumes one object and offers project-wide apply operations.
	ModifierDetails->SetDisableCustomDetailLayouts(true);
	ModifierDetails->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateSP(this, &SMontageGraphAnimationModifiers::CanEdit));
	ModifierDetails->OnFinishedChangingProperties().AddSP(this, &SMontageGraphAnimationModifiers::OnPropertiesChanged);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(6)
		[
			SNew(STextBlock).Text(this, &SMontageGraphAnimationModifiers::GetSelectionText)
			.ToolTipText(this, &SMontageGraphAnimationModifiers::GetSequenceTooltip).AutoWrapText(true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(6, 0, 6, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SAssignNew(AddButton, SComboButton)
				.IsEnabled(this, &SMontageGraphAnimationModifiers::CanEdit)
				.OnGetMenuContent(this, &SMontageGraphAnimationModifiers::MakeClassPicker)
				.ToolTipText(LOCTEXT("AddTip", "Add a modifier to every selected sequence that lacks it. Existing instances and settings are preserved."))
				.ButtonContent()[SNew(STextBlock).Text(LOCTEXT("Add", "Add Modifier"))]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
			[
				SNew(SButton).Text(LOCTEXT("Refresh", "Refresh"))
				.OnClicked_Lambda([this]() { Refresh(); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(6, 0, 6, 6)
		[
			SAssignNew(GroupPicker, SComboBox<TSharedPtr<FMontageGraphModifierGroup>>)
			.OptionsSource(&Groups)
			.OnSelectionChanged(this, &SMontageGraphAnimationModifiers::OnGroupSelected)
			.OnGenerateWidget_Lambda([](TSharedPtr<FMontageGraphModifierGroup> Group)
			{
				return SNew(STextBlock).Text(Group->Label);
			})
			[SNew(STextBlock).Text_Lambda([this]()
			{
				return SelectedGroup.IsValid() ? SelectedGroup->Label : LOCTEXT("Pick", "Select a modifier to edit");
			}).AutoWrapText(true)]
		]
		+ SVerticalBox::Slot().FillHeight(1).Padding(2)
		[ModifierDetails.ToSharedRef()]
		+ SVerticalBox::Slot().AutoHeight().Padding(6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SButton).Text(LOCTEXT("Apply", "Apply to Sequences"))
				.ToolTipText(LOCTEXT("ApplyTip", "Apply all instances of the selected modifier class on the selected sequences, using their current settings."))
				.IsEnabled(this, &SMontageGraphAnimationModifiers::CanApply).OnClicked(this, &SMontageGraphAnimationModifiers::Apply)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
			[
				SNew(SButton).Text(LOCTEXT("Save", "Save Sequences"))
				.IsEnabled(this, &SMontageGraphAnimationModifiers::CanSave).OnClicked(this, &SMontageGraphAnimationModifiers::Save)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(6, 0, 6, 6)
		[SNew(STextBlock).Text_Lambda([this]() { return Result; }).AutoWrapText(true)]
	];
	GEditor->RegisterForUndo(this);
	RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateSP(this, &SMontageGraphAnimationModifiers::CheckForChanges));
}

SMontageGraphAnimationModifiers::~SMontageGraphAnimationModifiers()
{
	if (GEditor)
	{
		GEditor->UnregisterForUndo(this);
	}
}

void SMontageGraphAnimationModifiers::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(EditedSequences);
}

void SMontageGraphAnimationModifiers::SetSelectedNodes(const TArray<UObject*>& Nodes)
{
	SelectedNodes.Reset();
	for (UObject* Node : Nodes)
	{
		SelectedNodes.Add(Node);
	}
	Result = FText::GetEmpty();
	Refresh();
}

TArray<UAnimSequence*> SMontageGraphAnimationModifiers::GetSequences() const
{
	TArray<UObject*> Nodes;
	for (const TWeakObjectPtr<UObject>& Node : SelectedNodes)
	{
		if (Node.IsValid())
		{
			Nodes.Add(Node.Get());
		}
	}
	return UMontageGraphAnimationModifiers::CollectSequences(Nodes);
}

void SMontageGraphAnimationModifiers::Refresh(UClass* PreferredClass)
{
	UClass* PreviousClass = PreferredClass ? PreferredClass : (SelectedGroup.IsValid() ? SelectedGroup->Class.Get() : nullptr);
	Groups.Reset();
	SelectedGroup.Reset();
	SequenceSnapshot.Reset();
	ModifierSnapshot.Reset();
	const TArray<UAnimSequence*> Sequences = GetSequences();
	for (UAnimSequence* Sequence : Sequences)
	{
		SequenceSnapshot.Add(Sequence);
		if (const UAnimationModifiersAssetUserData* Data = Sequence->GetAssetUserData<UAnimationModifiersAssetUserData>())
		{
			TSet<UClass*> SequenceClasses;
			for (UAnimationModifier* Modifier : Data->GetAnimationModifierInstances())
			{
				if (!Modifier) { continue; }
				ModifierSnapshot.Add(Modifier);
				UClass* Class = Modifier->GetClass();
				TSharedPtr<FMontageGraphModifierGroup>* Found = Groups.FindByPredicate([Class](const auto& Group) { return Group->Class == Class; });
				TSharedPtr<FMontageGraphModifierGroup> Group;
				if (Found)
				{
					Group = *Found;
				}
				else
				{
					Group = MakeShared<FMontageGraphModifierGroup>();
					Group->Class = Class;
					Groups.Add(Group);
				}
				++Group->InstanceCount;
				if (!SequenceClasses.Contains(Class))
				{
					++Group->SequenceCount;
					SequenceClasses.Add(Class);
				}
			}
		}
	}
	for (const auto& Group : Groups)
	{
		Group->Label = FText::Format(LOCTEXT("Group", "{0} ({1}/{2} sequences, {3} instances)"),
			Group->Class->GetDisplayNameText(), FText::AsNumber(Group->SequenceCount),
			FText::AsNumber(Sequences.Num()), FText::AsNumber(Group->InstanceCount));
	}
	Groups.Sort([](const auto& A, const auto& B) { return A->Label.ToString() < B->Label.ToString(); });
	GroupPicker->RefreshOptions();
	TSharedPtr<FMontageGraphModifierGroup>* Preferred = Groups.FindByPredicate([PreviousClass](const auto& Group) { return Group->Class == PreviousClass; });
	if (Preferred || !Groups.IsEmpty())
	{
		GroupPicker->SetSelectedItem(Preferred ? *Preferred : Groups[0]);
	}
	else
	{
		GroupPicker->ClearSelection();
		ModifierDetails->SetObjects(TArray<UObject*>());
	}
}

EActiveTimerReturnType SMontageGraphAnimationModifiers::CheckForChanges(double Time, float DeltaTime)
{
	// Detect external additions, undo, and sequence/track changes without resetting an in-progress property edit.
	TArray<TWeakObjectPtr<UAnimSequence>> Sequences;
	TArray<TWeakObjectPtr<UAnimationModifier>> Modifiers;
	for (UAnimSequence* Sequence : GetSequences())
	{
		Sequences.Add(Sequence);
		if (const UAnimationModifiersAssetUserData* Data = Sequence->GetAssetUserData<UAnimationModifiersAssetUserData>())
		{
			for (UAnimationModifier* Modifier : Data->GetAnimationModifierInstances())
			{
				if (Modifier) { Modifiers.Add(Modifier); }
			}
		}
	}
	if (Sequences != SequenceSnapshot || Modifiers != ModifierSnapshot)
	{
		Refresh();
	}
	return EActiveTimerReturnType::Continue;
}

void SMontageGraphAnimationModifiers::PostUndo(bool bSuccess)
{
	Result = FText::GetEmpty();
	Refresh();
}

void SMontageGraphAnimationModifiers::OnGroupSelected(TSharedPtr<FMontageGraphModifierGroup> Group, ESelectInfo::Type SelectInfo)
{
	SelectedGroup = Group;
	TArray<UObject*> Objects;
	if (Group.IsValid() && Group->Class.IsValid())
	{
		for (UAnimationModifier* Modifier : UMontageGraphAnimationModifiers::GetModifiers(GetSequences(), Group->Class.Get()))
		{
			Objects.Add(Modifier);
		}
	}
	ModifierDetails->SetObjects(Objects);
}

TSharedRef<SWidget> SMontageGraphAnimationModifiers::MakeClassPicker()
{
	FClassViewerInitializationOptions Options;
	Options.Mode = EClassViewerMode::ClassPicker;
	Options.bShowUnloadedBlueprints = true;
	Options.bShowNoneOption = false;
	Options.ClassFilters.Add(MakeShared<FGraphModifierClassFilter>());
	return SNew(SBox).WidthOverride(320).HeightOverride(400)
	[
		FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer").CreateClassViewer(Options,
			FOnClassPicked::CreateSP(this, &SMontageGraphAnimationModifiers::OnClassPicked))
	];
}

void SMontageGraphAnimationModifiers::OnClassPicked(UClass* Class)
{
	AddButton->SetIsOpen(false);
	if (!CanEdit()) { return; }
	const TArray<UAnimSequence*> Sequences = GetSequences();
	const TArray<UAnimationModifier*> Modifiers = UMontageGraphAnimationModifiers::AddModifier(Sequences, Class);
	for (UAnimationModifier* Modifier : Modifiers)
	{
		EditedSequences.AddUnique(Modifier->GetTypedOuter<UAnimSequence>());
	}
	Refresh(Class);
	Result = LOCTEXT("Added", "Edit the settings below, then Apply to Sequences. Existing modifier settings were preserved.");
}

void SMontageGraphAnimationModifiers::OnPropertiesChanged(const FPropertyChangedEvent& Event)
{
	if (SelectedGroup.IsValid())
	{
		for (UAnimationModifier* Modifier : UMontageGraphAnimationModifiers::GetModifiers(GetSequences(), SelectedGroup->Class.Get()))
		{
			UAnimSequence* Sequence = Modifier->GetTypedOuter<UAnimSequence>();
			Sequence->MarkPackageDirty();
			EditedSequences.AddUnique(Sequence);
			UE_LOG(LogMontageGraphEditor, Log, TEXT("Changed %s settings on %s"), *Modifier->GetClass()->GetName(), *Sequence->GetPathName());
		}
	}
	Result = LOCTEXT("Changed", "Settings changed. Apply to Sequences to update the animation data.");
}

FReply SMontageGraphAnimationModifiers::Apply()
{
	if (CanApply())
	{
		const TArray<UAnimSequence*> Sequences = GetSequences();
		for (UAnimationModifier* Modifier : UMontageGraphAnimationModifiers::GetModifiers(Sequences, SelectedGroup->Class.Get()))
		{
			EditedSequences.AddUnique(Modifier->GetTypedOuter<UAnimSequence>());
		}
		FString Report;
		UMontageGraphAnimationModifiers::ApplyModifiers(Sequences, SelectedGroup->Class.Get(), Report);
		Result = FText::FromString(Report);
	}
	return FReply::Handled();
}

FReply SMontageGraphAnimationModifiers::Save()
{
	TArray<UPackage*> Packages;
	for (UAnimSequence* Sequence : EditedSequences)
	{
		if (Sequence && Sequence->GetOutermost()->IsDirty())
		{
			Packages.AddUnique(Sequence->GetOutermost());
		}
	}
	if (!Packages.IsEmpty())
	{
		FEditorFileUtils::PromptForCheckoutAndSave(Packages, true, false);
		EditedSequences.RemoveAll([](const auto& Sequence) { return !Sequence || !Sequence->GetOutermost()->IsDirty(); });
		Result = CanSave() ? LOCTEXT("SaveIncomplete", "Some sequences remain unsaved. Check source control and file permissions.")
			: LOCTEXT("Saved", "Edited sequences saved.");
	}
	return FReply::Handled();
}

bool SMontageGraphAnimationModifiers::CanEdit() const
{
	return GEditor && !GEditor->PlayWorld && !GetSequences().IsEmpty();
}

bool SMontageGraphAnimationModifiers::CanApply() const
{
	return CanEdit() && SelectedGroup.IsValid() && SelectedGroup->Class.IsValid()
		&& !UMontageGraphAnimationModifiers::GetModifiers(GetSequences(), SelectedGroup->Class.Get()).IsEmpty();
}

bool SMontageGraphAnimationModifiers::CanSave() const
{
	return GEditor && !GEditor->PlayWorld && EditedSequences.ContainsByPredicate([](const auto& Sequence)
	{
		return Sequence && Sequence->GetOutermost()->IsDirty();
	});
}

FText SMontageGraphAnimationModifiers::GetSelectionText() const
{
	const int32 Count = GetSequences().Num();
	return Count ? FText::Format(LOCTEXT("Sequences", "{0} unique sequences from selected nodes. Parameter edits affect all instances of the chosen modifier."), FText::AsNumber(Count))
		: LOCTEXT("Empty", "Select montage nodes with sequence segments to add or edit animation modifiers.");
}

FText SMontageGraphAnimationModifiers::GetSequenceTooltip() const
{
	TArray<FString> Paths;
	for (UAnimSequence* Sequence : GetSequences()) { Paths.Add(Sequence->GetPathName()); }
	return FText::FromString(FString::Join(Paths, TEXT("\n")));
}

#undef LOCTEXT_NAMESPACE
