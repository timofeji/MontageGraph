// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#pragma once

#include "CoreMinimal.h"


MONTAGEGRAPHEDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogMontageGraphEditor, Log, All);
MONTAGEGRAPHEDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogMontageGraphEditorError, Error, All)

#define MG_LOG(Msg, ...) \
do \
{ \
    UE_LOG(LogMontageGraphEditor, Log,  TEXT("[%s]:%s" ), *FString(__FUNCTION__), *FString::Printf( TEXT(Msg), ##__VA_ARGS__ )); \
} while (0)


#define MG_ERROR(Msg, ...) \
do \
{ \
    UE_LOG(LogMontageGraphEditorError, Error,  TEXT("[%s]:%s" ), *FString(__FUNCTION__), *FString::Printf( TEXT(Msg), ##__VA_ARGS__ )); \
} while (0)

