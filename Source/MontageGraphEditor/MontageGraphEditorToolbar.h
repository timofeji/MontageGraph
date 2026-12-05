// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FMontageGraphEditor;
class FExtender;
class FToolBarBuilder;

class FMontageGraphEditorToolbar : public TSharedFromThis<FMontageGraphEditorToolbar>
{
public:
	FMontageGraphEditorToolbar(TSharedPtr<FMontageGraphEditor> InMontageGraphEditor)
		: MGEditor(InMontageGraphEditor) {}

	/** The picker for which PIE instance the graph follows.  Adds nothing outside a play session. */
	void AddDebuggerToolbar(TSharedPtr<FExtender> Extender);

private:
	void FillDebuggerToolbar(FToolBarBuilder& ToolbarBuilder);

protected:
	/** Pointer back to the editor that owns us */
	TWeakPtr<FMontageGraphEditor> MGEditor;
};
