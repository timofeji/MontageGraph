// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "CollisionShapeEditMode.h"

#include "MontageGraphEditor.h"

const FEditorModeID FCollisionShapeEditMode::EM_MontageCollisionShape = TEXT("EM_MontageCollisionShape");

bool FCollisionShapeEditMode::HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click)
{
	// Picked on the CPU against what the overlay drew this frame, not through hit proxies: the volumes are
	// translucent with depth testing off, and a body is usually inside the mesh that would win the pick.
	return Editor && Editor->HandleCollisionClick(Click);
}
