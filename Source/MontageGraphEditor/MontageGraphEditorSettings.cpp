// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
#include "MontageGraphEditorSettings.h"

UMontageGraphEditorSettings::UMontageGraphEditorSettings()
{
	DebugSelectedColor = FLinearColor(0.95f, 0.9f, 0.9f);

	ContentMargin          = FMargin(8.f);
	ContentInternalPadding = FMargin(12.f, 12.f);
}
