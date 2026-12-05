// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.


#include "SAnimMontageSlotPicker.h"

#include "SlateOptMacros.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/Skeleton.h"
#include "Widgets/Input/STextComboBox.h"

#define LOCTEXT_NAMESPACE "SAnimMontageSlotPicker"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SAnimMontageSlotPicker::Construct(const FArguments& InArgs, UAnimSequenceBase* InSequence, FName InitialSlotName)
{
	OnSlotChanged             = InArgs._OnSlotChanged;
	SlotNameComboSelectedName = InitialSlotName;
	Skeleton                  = InSequence ? InSequence->GetSkeleton() : nullptr;

	BuildSlotLists(SlotNameComboListItems, SlotNameList);

	const int32               FoundIndex       = FMath::Max(SlotNameList.Find(InitialSlotName), 0);
	const TSharedPtr<FString> InitialSelection =
		SlotNameComboListItems.IsValidIndex(FoundIndex) ? SlotNameComboListItems[FoundIndex] : nullptr;

	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SAssignNew(SlotNameComboBox, STextComboBox)
			.OptionsSource(&SlotNameComboListItems)
			.OnSelectionChanged(this, &SAnimMontageSlotPicker::OnSlotNameChanged)
			.OnComboBoxOpening(this, &SAnimMontageSlotPicker::OnSlotListOpening)
			.InitiallySelectedItem(InitialSelection)
			.ContentPadding(2.f)
			.ToolTipText(InitialSelection.IsValid() ? FText::FromString(*InitialSelection) : FText::GetEmpty())
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SButton)
			.Text(LOCTEXT("AnimSlotNode_DetailPanelManageButtonLabel", "Anim Slot Manager"))
			.ToolTipText(LOCTEXT("AnimSlotNode_DetailPanelManageButtonToolTipText",
			                     "Open Anim Slot Manager to edit Slots and Groups."))
			.OnClicked(this, &SAnimMontageSlotPicker::OnOpenAnimSlotManager)
			.Content()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("MeshPaint.FindInCB"))
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SAnimMontageSlotPicker::BuildSlotLists(TArray<TSharedPtr<FString>>& OutItems, TArray<FName>& OutNames) const
{
	const USkeleton* SkeletonPtr = Skeleton.Get();
	if (!SkeletonPtr)
	{
		return;
	}

	for (const FAnimSlotGroup& SlotGroup : SkeletonPtr->GetSlotGroups())
	{
		for (const FName& SlotName : SlotGroup.SlotNames)
		{
			OutNames.Add(SlotName);
			OutItems.Add(MakeShared<FString>(FString::Printf(TEXT("%s.%s"), *SlotGroup.GroupName.ToString(),
			                                                 *SlotName.ToString())));
		}
	}
}

void SAnimMontageSlotPicker::RefreshComboLists(bool bOnlyRefreshIfDifferent /*= false*/)
{
	USkeleton* SkeletonPtr = Skeleton.Get();
	if (!SkeletonPtr)
	{
		return;
	}

	// Make sure slot node exists in our skeleton.
	if (SlotNameComboSelectedName != NAME_None)
	{
		SkeletonPtr->RegisterSlotNode(SlotNameComboSelectedName);
	}

	// Refresh Slot Names
	{
		TArray<TSharedPtr<FString>> NewSlotNameComboListItems;
		TArray<FName>               NewSlotNameList;
		BuildSlotLists(NewSlotNameComboListItems, NewSlotNameList);

		bool bIsSlotNameListDifferent = NewSlotNameComboListItems.Num() != SlotNameComboListItems.Num();
		for (int32 Index = 0; !bIsSlotNameListDifferent && Index < NewSlotNameComboListItems.Num(); ++Index)
		{
			bIsSlotNameListDifferent = !SlotNameComboListItems[Index].IsValid()
				|| *SlotNameComboListItems[Index] != *NewSlotNameComboListItems[Index];
		}

		// Refresh if needed
		if (bIsSlotNameListDifferent || !bOnlyRefreshIfDifferent || (NewSlotNameComboListItems.Num() == 0))
		{
			SlotNameComboListItems = NewSlotNameComboListItems;
			SlotNameList           = NewSlotNameList;

			if (SlotNameComboBox.IsValid())
			{
				const int32 FoundIndex = SlotNameList.Find(SlotNameComboSelectedName);
				if (SlotNameComboListItems.IsValidIndex(FoundIndex))
				{
					TSharedPtr<FString> ComboItem = SlotNameComboListItems[FoundIndex];

					SlotNameComboBox->SetSelectedItem(ComboItem);
					SlotNameComboBox->SetToolTipText(FText::FromString(*ComboItem));
				}
				SlotNameComboBox->RefreshOptions();
			}
		}
	}
}

////////////////////////////////////////////////////////////////

void SAnimMontageSlotPicker::OnSlotNameChanged(TSharedPtr<FString> NewSelection, ESelectInfo::Type SelectInfo)
{
	// if it's set from code, we did that on purpose
	if (SelectInfo != ESelectInfo::Direct)
	{
		int32 ItemIndex = SlotNameComboListItems.Find(NewSelection);
		if (SlotNameList.IsValidIndex(ItemIndex))
		{
			SlotNameComboSelectedName = SlotNameList[ItemIndex];
			if (SlotNameComboBox.IsValid())
			{
				SlotNameComboBox->SetToolTipText(FText::FromString(*NewSelection));
			}

			if (Skeleton.IsValid() && Skeleton->ContainsSlotName(SlotNameComboSelectedName))
			{
				OnSlotChanged.ExecuteIfBound(SlotNameComboSelectedName);
			}
		}
	}
}

void SAnimMontageSlotPicker::OnSlotListOpening()
{
	// Refresh Slot Names, in case we used the Anim Slot Manager to make changes.
	RefreshComboLists(true);
}

FReply SAnimMontageSlotPicker::OnOpenAnimSlotManager()
{
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
