// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphFactory.h"
#include "MontageGraph/MontageGraph.h"

#define LOCTEXT_NAMESPACE "UMontageGraphFactory"

UMontageGraphFactory::UMontageGraphFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UMontageGraph::StaticClass();
}

bool UMontageGraphFactory::ConfigureProperties()
{
	return Super::ConfigureProperties();
}

UObject* UMontageGraphFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	check(Class->IsChildOf(UMontageGraph::StaticClass()));
	return NewObject<UObject>(InParent, Class, Name, Flags | RF_Transactional);
}

#undef LOCTEXT_NAMESPACE
