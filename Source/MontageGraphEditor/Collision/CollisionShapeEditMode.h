// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once
#include "EdMode.h"

class FMontageGraphEditor;

/**
 * Active while the montage-graph viewport shows collision: a left click on a drawn body selects its window.
 * Nothing to drag — a window's bodies are the weapon's physics asset (or the fighter's own), edited in PhAT.
 */
class FCollisionShapeEditMode : public FEdMode
{
public:
	static const FEditorModeID EM_MontageCollisionShape;

	FCollisionShapeEditMode()
		: FEdMode(), Editor(nullptr)
	{
	}

	void SetEditor(FMontageGraphEditor* InEditor) { Editor = InEditor; }

	virtual bool ShouldDrawWidget() const override { return false; }
	virtual bool UsesTransformWidget() const override { return false; }

	/** A left click on a drawn collision body selects its window (FMontageGraphEditor::HandleCollisionClick). */
	virtual bool HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click) override;

private:
	FMontageGraphEditor* Editor;
};
