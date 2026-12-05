// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"
#include "Textures/SlateIcon.h"
#include "UObject/Interface.h"
#include "IDopeSheetTrack.generated.h"


class FDopeSheetTrackViewModel;

UINTERFACE(BlueprintType, meta=(CannotImplementInterfaceInBlueprint), MinimalAPI)
class UDopeSheetTrack: public UInterface
{
	GENERATED_BODY()
};


DECLARE_MULTICAST_DELEGATE(FTrackDataUpdatedDelegate);

class IDopeSheetTrack
{		
public:
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
//////////////////////////////////////////////////////////////////////////////////
///* Timeline
	virtual TSharedRef<SWidget> MakeTrackTimelineWidget(TSharedPtr<FDopeSheetTrackViewModel> TrackModelPtr) const
	{
		return SNullWidget::NullWidget;
	};
	
	virtual void DroppedAssetsOnTrack(TArray<FAssetData> AssetArr){};

	
	// ** Gets the Track Label/Title */
	virtual const FText GetTrackName() const = 0;
	
	// ** Gets the Track Color*/
	virtual const FLinearColor GetTrackColor() const = 0;

	
	// ** Gets the Section Color usually accented*/
	virtual const FLinearColor  GetSectionColor() const = 0;
	
	// ** Gets the Track Icon*/
	virtual FSlateIcon GetTrackIcon() const = 0;

	/**
	 * Repaint hook for widgets showing this track.  UDopeSheetTrackBase::NotifyTrackPropertiesChanged
	 * broadcasts it AFTER queueing the bake -- an edit must go through that, never broadcast this
	 * directly, or it repaints the rows and bakes nothing.
	 */
	FTrackDataUpdatedDelegate OnTrackPropertiesChanged;
#endif
};


