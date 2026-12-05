// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class UAnimSequenceBase;
class USkeleton;

DECLARE_DELEGATE_OneParam(FOnSlotChanged, FName);
/**
 * 
 */
class MONTAGEGRAPHEDITOR_API SAnimMontageSlotPicker : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SAnimMontageSlotPicker)
		{
		}
		SLATE_EVENT(FOnSlotChanged, OnSlotChanged)

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, UAnimSequenceBase* InSequence, FName InitialSlotName);
	
	

	// slot node names


	FReply OnOpenAnimSlotManager();
	void   OnSlotListOpening();
	void   OnSlotNameChanged(TSharedPtr<FString> NewSelection, ESelectInfo::Type SelectInfo);
	void   RefreshComboLists(bool bOnlyRefreshIfDifferent /*= false*/);

private:
	/** Fills the combo labels ("Group.Slot") and the parallel slot names from the skeleton. */
	void BuildSlotLists(TArray<TSharedPtr<FString>>& OutItems, TArray<FName>& OutNames) const;

	TSharedPtr<class STextComboBox> SlotNameComboBox;
	TArray<TSharedPtr<FString>>     SlotNameComboListItems;
	TArray<FName>                   SlotNameList;
	FName                           SlotNameComboSelectedName;

	TWeakObjectPtr<USkeleton> Skeleton;
	
	FOnSlotChanged OnSlotChanged;
};
