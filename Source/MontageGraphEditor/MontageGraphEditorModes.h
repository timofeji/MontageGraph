// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "WorkflowOrientedApp/ApplicationMode.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"
#include "MontageGraphEditor.h"

/**
 * The montage graph editor's application mode: graph, Persona viewport, dope sheet and details.
 *
 * It is the only one.  The PIE instance picker that the old Debug mode carried sits on this mode's
 * toolbar instead, and only while a play session is running.
 */
class FMontageGraphEditorMode_Selection : public FApplicationMode
{
public:
	FMontageGraphEditorMode_Selection(const TSharedRef<FMontageGraphEditor>& InMontageGraphEditor);

	virtual void RegisterTabFactories(TSharedPtr<class FTabManager> InTabManager) override;

protected:
	TWeakPtr<FMontageGraphEditor> MGEditor;

	/** The Persona tabs: viewport, preview scene settings and, when there is a skeleton, the skeleton tree. */
	FWorkflowAllowedTabSet TabFactories;
};
