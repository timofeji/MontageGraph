// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "MGCollisionDebug.h"

#include "MGCollisionDebugComponent.generated.h"

class UCanvas;
class UMaterialInterface;

/**
 * Renders a world's collision debug (FMGCollisionDebugFrame): shaded volumes and swept surfaces through
 * M_MGCollisionVolume, outlines as screen-space lines, labels through UDebugDrawService.
 *
 * Owner-less and transient, like a world's line batchers.  The game's solver keeps one per world
 * (UMGCollisionSubsystem::AcquireDebugDraw), the montage-graph editor one per preview scene, so a body
 * looks the same wherever it is drawn.  It holds whatever was last submitted: a world that stops ticking
 * (`pause`) keeps showing its last frame rather than going blank.
 *
 * Draws nothing in a build without debug drawing (UE_ENABLE_DEBUG_DRAWING).
 */
UCLASS(Transient, MinimalAPI, ClassGroup=Debug)
class UMGCollisionDebugComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	MONTAGEGRAPH_API UMGCollisionDebugComponent(const FObjectInitializer& ObjectInitializer);

	/** Replace what is drawn.  Game thread. */
	MONTAGEGRAPH_API void Submit(const FMGCollisionDebugFrame& Frame);

	/** The shaded material, or null when it could not be loaded — then only outlines are drawn. */
	UMaterialInterface* GetVolumeMaterial() const { return VolumeMaterial; }

	//~ UPrimitiveComponent
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void SendRenderDynamicData_Concurrent() override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> VolumeMaterial;

	/** What was last submitted.  The game thread's copy: labels draw from it, a new proxy starts from it. */
	FMGCollisionDebugFrame Frame;

	/** Set by Submit, consumed by the next render-data send. */
	bool bFrameDirty = false;

	FDelegateHandle GameLabelsHandle;
	FDelegateHandle EditorLabelsHandle;

	void DrawLabels(UCanvas* Canvas, APlayerController* PlayerController, bool bEditorPass);
};
