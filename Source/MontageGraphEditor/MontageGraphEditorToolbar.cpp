// Copyright Epic Games, Inc. All Rights Reserved.

#include "MontageGraphEditorToolbar.h"

#include "MontageGraphEditor.h"
#include "MontageGraph/MontageGraph.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "MontageGraphEditorToolbar"

void FMontageGraphEditorToolbar::AddDebuggerToolbar(TSharedPtr<FExtender> Extender)
{
	check(MGEditor.IsValid());
	const TSharedPtr<FMontageGraphEditor> MGEditorPtr = MGEditor.Pin();

	Extender->AddToolBarExtension(
		"Asset",
		EExtensionHook::After,
		MGEditorPtr->GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateSP(this, &FMontageGraphEditorToolbar::FillDebuggerToolbar));
}

void FMontageGraphEditorToolbar::FillDebuggerToolbar(FToolBarBuilder& ToolbarBuilder)
{
	const TSharedPtr<FMontageGraphEditor> MGEditorPtr = MGEditor.Pin();
	if (!MGEditorPtr.IsValid())
	{
		return;
	}
	ToolbarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateSP(MGEditorPtr.ToSharedRef(), &FMontageGraphEditor::OpenAnimationModifiers)),
		NAME_None, LOCTEXT("Modifiers", "Modifiers"),
		LOCTEXT("ModifiersTip", "Add and bulk edit animation modifiers on the sequences used by selected graph nodes."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

	// Nothing to pick outside a play session.  The debugger regenerates the toolbar when PIE begins and
	// ends, which is what shows and hides this.
	if (!MGEditorPtr.IsValid() || !MGEditorPtr->IsDebuggerReady())
	{
		return;
	}

	const TWeakPtr<FMontageGraphEditor> WeakEditor = MGEditorPtr;

	ToolbarBuilder.BeginSection("Debugger");
	{
		ToolbarBuilder.AddWidget(
			SNew(SComboButton)
			.OnGetMenuContent(MGEditorPtr.Get(), &FMontageGraphEditor::OnGetDebuggerActorsMenu)
			.ButtonContent()
			[
				SNew(STextBlock)
				.ToolTipText(LOCTEXT("SelectDebugActor", "Pick actor to debug"))
				.Text_Lambda([WeakEditor]()
				{
					if (const TSharedPtr<FMontageGraphEditor> Editor = WeakEditor.Pin())
					{
						return Editor->GetDebuggerActorDesc();
					}
					return FText::GetEmpty();
				})
			]);
	}
	ToolbarBuilder.EndSection();
}

#undef LOCTEXT_NAMESPACE
