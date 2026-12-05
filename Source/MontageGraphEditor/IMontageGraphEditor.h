// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.



#pragma once

#include "PersonaAssetEditorToolkit.h"
#include "IHasPersonaToolkit.h"

class IMontageGraphEditor:
	public FPersonaAssetEditorToolkit,
	public IHasPersonaToolkit
{
public:
	virtual ~IMontageGraphEditor() override = default;
};
