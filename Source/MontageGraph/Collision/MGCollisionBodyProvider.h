// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "MGCollisionBody.h"

#include "MGCollisionBodyProvider.generated.h"

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UMGCollisionBodyProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Anything that can say what hangs off a sampled socket — a weapon family, an unarmed body set.
 *
 * The plugin never needs to know what a weapon is.  It needs one question answered: "for a collision
 * window tagged T, which shapes does it sweep?"  At runtime the consumer answers through
 * UMontageGraphComponent::GetCollisionBodySet.  This interface is the same answer for assets, so the
 * montage-graph editor can preview a montage swinging a real weapon's bodies (UMontageGraph's
 * PreviewBodyProvider) and so validation can check a graph against one (`montagegraph.bodies`).
 *
 * Bodies are returned in the sampled socket's frame, with any attach offset already composed — the
 * exact form the sweep consumes — so a preview cannot be right while the sweep is wrong.
 */
class MONTAGEGRAPH_API IMGCollisionBodyProvider
{
	GENERATED_BODY()

public:
	virtual void GetCollisionBodies(TArray<FMGNamedCollisionBody>& OutBodies) const = 0;
};
