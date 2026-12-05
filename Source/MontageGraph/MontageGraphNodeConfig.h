// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "MontageGraphNodeConfig.generated.h"

/**
 * Base for per-node designer tuning data.
 *
 * A node's montage, collision bank and tags describe HOW it plays; a config describes what its
 * numbers are.  Those numbers differ per use case — an attack wants damage and cleave, a grapple
 * wants knockback magnitude — so this is a marker base to derive from rather than a struct to grow
 * into the union of everything anyone ever needed.
 *
 * Author them on UMGEdNode_Montage::NodeConfigs; read them with UMontageGraph::GetNodeConfig<T>().
 *
 * Deliberately empty and NON-VIRTUAL: TInstancedStruct constructs, copies and destroys through
 * UScriptStruct, so no vtable is needed, and keeping configs POD means they carry no per-instance
 * vptr.  Add behaviour on the systems that read a config, not on the config.
 */
USTRUCT()
struct MONTAGEGRAPH_API FMGNodeConfig
{
	GENERATED_BODY()
};
