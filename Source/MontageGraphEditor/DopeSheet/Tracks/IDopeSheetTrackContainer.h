// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "IDopeSheetTrackContainer.generated.h"

class UDopeSheetTrackBase;

// This class does not need to be modified.
UINTERFACE()
class UDopeSheetTrackContainer : public UInterface
{
	GENERATED_BODY()
};

/**
 * 
 */
class MONTAGEGRAPHEDITOR_API IDopeSheetTrackContainer
{
	GENERATED_BODY()

	// Add interface functions to this class. This is the class that will be inherited to implement this interface.
public:

	
	virtual UDopeSheetTrackBase*  CreateNewTrack(UClass* Class) = 0;

	/**
	 * The container's persistent root track list, in display and bake order -- what reordering tracks
	 * writes through.  Null when the container cannot hand one out, which makes its tracks immovable.
	 */
	virtual TArray<UDopeSheetTrackBase*>* GetMutableTracks() { return nullptr; }

	/** Removes a previously-created root track from this container's persistent storage. */
	virtual void                  RemoveExistingTrack(UDopeSheetTrackBase* Track) = 0;

};