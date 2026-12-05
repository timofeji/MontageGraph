// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#include "MontageGraphPayloadPackages.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Animation/AnimMontage.h"
#include "FileHelpers.h"
#include "MontageGraphEditorLog.h"
#include "MontageGraph/MontageGraph.h"
#include "ObjectTools.h"
#include "UObject/Package.h"

FString FMontageGraphPayloadPackages::GetGeneratedFolder(const UMontageGraph* Graph)
{
	const UPackage* Package = Graph ? Graph->GetOutermost() : nullptr;
	if (!Package || Package == GetTransientPackage())
	{
		return FString();
	}

	// Sibling folder rather than a subfolder of the graph's own package path: a package path is not a
	// folder that can contain other packages, so `<path>/<Graph>_Generated/...` and
	// `<path>/<Graph>` coexist as siblings under the same directory.
	return Package->GetName() + TEXT("_Generated");
}

FString FMontageGraphPayloadPackages::GetPayloadAssetName(const FString& NodeBaseName)
{
	// MG_ prefix so these are obviously generated in the content browser and sort together, and so a
	// payload can never collide with a hand-authored montage a designer put in the same folder.
	return FString(TEXT("MG_")) + ObjectTools::SanitizeObjectName(NodeBaseName);
}

UPackage* FMontageGraphPayloadPackages::GetOrCreatePayloadPackage(const UMontageGraph* Graph,
                                                                  const FString& NodeBaseName)
{
	const FString Folder = GetGeneratedFolder(Graph);
	if (Folder.IsEmpty())
	{
		return nullptr;
	}

	const FString PackageName = Folder / GetPayloadAssetName(NodeBaseName);

	// CreatePackage returns the existing one when it is already in memory, so this is find-or-create
	// and a re-bake keeps writing to the same package -- which is what keeps every soft path in the
	// compiled table stable across bakes.
	UPackage* Package = CreatePackage(*PackageName);
	if (Package)
	{
		Package->FullyLoad();
	}

	return Package;
}

void FMontageGraphPayloadPackages::DeleteOrphanedPayloadPackages(const UMontageGraph* Graph)
{
	const FString Folder = GetGeneratedFolder(Graph);
	if (Folder.IsEmpty())
	{
		return;
	}

	// With the separator, so a sibling folder that merely starts with the same name is not "inside".
	const FString FolderPrefix     = Folder + TEXT("/");
	const FName   GraphPackageName = Graph->GetOutermost()->GetFName();

	// What the graph currently claims.  Compared as soft paths rather than as objects so a node whose
	// payload is not resident still counts as a live reference -- otherwise the first sweep after a
	// fresh load would delete every package that had not happened to be streamed in.
	TSet<FString> LivePackages;
	for (const FMGCompiledNode& Node : Graph->CompiledNodes)
	{
		if (!Node.Montage.IsNull())
		{
			LivePackages.Add(Node.Montage.ToSoftObjectPath().GetLongPackageName());
		}
	}

	const IAssetRegistry& AssetRegistry =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();

	TArray<FAssetData> Existing;
	AssetRegistry.GetAssetsByPath(FName(*Folder), Existing, /*bRecursive=*/true);

	TArray<UObject*> ToDelete;
	for (const FAssetData& Asset : Existing)
	{
		const FString PackageName = Asset.PackageName.ToString();
		if (LivePackages.Contains(PackageName))
		{
			continue;
		}

		// Referenced from outside the generated folder means something in the project points at this
		// montage directly -- a montage graph payload is not supposed to be referenced that way, but
		// deleting an asset out from under a reference is far worse than leaving a stale file.
		//
		// The graph's own package is not outside: its saved compiled table still names the package a
		// node baked into before it was renamed or deleted, until the graph is saved again.
		TArray<FName> Referencers;
		AssetRegistry.GetReferencers(Asset.PackageName, Referencers);

		const bool bExternallyReferenced = Referencers.ContainsByPredicate(
			[&FolderPrefix, GraphPackageName](const FName& Referencer)
			{
				return Referencer != GraphPackageName && !Referencer.ToString().StartsWith(FolderPrefix);
			});

		if (bExternallyReferenced)
		{
			UE_LOG(LogMontageGraphEditor, Warning,
				TEXT("[%s]: generated payload '%s' is no longer claimed by any node but is referenced "
				     "from outside the generated folder; leaving it in place. Fix the reference, then "
				     "delete it by hand."),
				*GetNameSafe(Graph), *PackageName);
			continue;
		}

		if (UObject* Object = Asset.FastGetAsset(/*bLoad=*/true))
		{
			ToDelete.Add(Object);
		}
	}

	if (ToDelete.IsEmpty())
	{
		return;
	}

	// ForceDeleteObjects rather than a package delete: these have RF_Standalone and inner objects,
	// and the asset registry has to be told.  bShowConfirmation off -- this runs inside a bake, and a
	// modal dialog in the middle of one is how a save turns into a hang.
	const int32 NumDeleted = ObjectTools::ForceDeleteObjects(ToDelete, /*ShowConfirmation=*/false);

	UE_LOG(LogMontageGraphEditor, Log,
		TEXT("[%s]: deleted %d orphaned generated payload package(s) of %d candidate(s)."),
		*GetNameSafe(Graph), NumDeleted, ToDelete.Num());
}
