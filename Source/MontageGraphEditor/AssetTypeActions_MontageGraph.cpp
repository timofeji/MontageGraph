// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "AssetTypeActions_MontageGraph.h"

#include "MontageGraphEditor.h"
#include "MontageGraphEditorLog.h"

#define LOCTEXT_NAMESPACE "MontageGraphAsset"

void FAssetTypeActions_MontageGraph::OpenAssetEditor(const TArray<UObject*>& InObjects,
                                                     TSharedPtr<IToolkitHost>
                                                     EditWithinLevelEditor)
{
	const EToolkitMode::Type Mode = EditWithinLevelEditor.IsValid()
		                                ? EToolkitMode::WorldCentric
		                                : EToolkitMode::Standalone;

	for (UObject* Object : InObjects)
	{
		if (UMontageGraph* GraphToEdit = Cast<UMontageGraph>(Object))
		{
			const TSharedRef<FMontageGraphEditor> NewMontageGraphEditor(new
				FMontageGraphEditor());
			NewMontageGraphEditor->InitMontageGraphEditor(Mode,
			                                        EditWithinLevelEditor,
			                                        GraphToEdit);
		}
	}
}
#undef LOCTEXT_NAMESPACE
