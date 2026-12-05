// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"

class IDetailsView;
class SComboButton;
class UAnimSequence;
class UAnimationModifier;
template<typename ItemType> class SComboBox;

struct FMontageGraphModifierGroup
{
	TWeakObjectPtr<UClass> Class;
	int32 SequenceCount = 0;
	int32 InstanceCount = 0;
	FText Label;
};

/** Multi-object editing of native sequence modifier instances, scoped to graph selection. */
class SMontageGraphAnimationModifiers : public SCompoundWidget, public FEditorUndoClient, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SMontageGraphAnimationModifiers) {}
	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs);
	virtual ~SMontageGraphAnimationModifiers() override;
	void SetSelectedNodes(const TArray<UObject*>& Nodes);
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("MontageGraphAnimationModifiersPanel"); }

private:
	friend class FMontageGraphModifiersBulkTest;
	TArray<TWeakObjectPtr<UObject>> SelectedNodes;
	TArray<TWeakObjectPtr<UAnimSequence>> SequenceSnapshot;
	TArray<TWeakObjectPtr<UAnimationModifier>> ModifierSnapshot;
	// Retain edited sequences across selection changes until they can be saved.
	TArray<TObjectPtr<UAnimSequence>> EditedSequences;
	TArray<TSharedPtr<FMontageGraphModifierGroup>> Groups;
	TSharedPtr<FMontageGraphModifierGroup> SelectedGroup;
	TSharedPtr<SComboBox<TSharedPtr<FMontageGraphModifierGroup>>> GroupPicker;
	TSharedPtr<SComboButton> AddButton;
	TSharedPtr<IDetailsView> ModifierDetails;
	FText Result;

	TArray<UAnimSequence*> GetSequences() const;
	void Refresh(UClass* PreferredClass = nullptr);
	EActiveTimerReturnType CheckForChanges(double Time, float DeltaTime);
	void OnGroupSelected(TSharedPtr<FMontageGraphModifierGroup> Group, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> MakeClassPicker();
	void OnClassPicked(UClass* Class);
	void OnPropertiesChanged(const FPropertyChangedEvent& Event);
	FReply Apply();
	FReply Save();
	bool CanEdit() const;
	bool CanApply() const;
	bool CanSave() const;
	FText GetSelectionText() const;
	FText GetSequenceTooltip() const;
};
