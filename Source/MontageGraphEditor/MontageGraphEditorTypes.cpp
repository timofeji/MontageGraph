// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphEditorTypes.h"

const FName UMontageGraphPinNames::PinCategory_EntryOut("Entry");
const FName UMontageGraphPinNames::PinCategory_MultipleNodes("MultipleNodes");
const FName UMontageGraphPinNames::PinCategory_Transition("Transition");
const FName UMontageGraphPinNames::PinCategory_Edge("Edge");

const FName UMontageGraphPinNames::PinName_In("Input");
const FName UMontageGraphPinNames::PinName_Out("Output");

UMontageGraphPinNames::UMontageGraphPinNames(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
}
