// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.

#pragma once

#include "CoreMinimal.h"

class UMontageGraph;

/**
 * Where a montage node's baked payloads live on disk.
 *
 * Payloads used to be inner objects of the graph itself, which made the graph package the unit of
 * loading: a large graph hard-referenced every AnimSequence of every branch, pulled in whole by a
 * pawn that only ever plays one branch of it.  Giving each node its own package is what makes
 * a payload streamable at all — a soft pointer into the graph's own package streams nothing, because
 * resolving it loads the package it already came from.
 *
 * Layout, one package per montage node:
 *
 *     /Game/Animations/
 *       MontageGraph_Example.uasset                     compiled table only
 *       MontageGraph_Example_Generated/
 *         MG_2H_Heavy_L.uasset                         UAnimMontage (the package's primary asset)
 *           +- UCollisionTracerBank  "..._Collision"
 *           +- consumer-defined extension payloads
 *           +- UGameplayEffectBank   "GameplayEffectBank"
 *           +- UMG_AnimNotify_GameplayEvent ...
 *
 * Only the montage moves.  Everything else is already outered to the montage and travels with it, so
 * a node's whole payload set is exactly one package.  One package is one LOAD, not one lifetime: the
 * montage does not reference its bank or extensions, so a branch request has to name each of them to keep
 * them -- see UMontageGraph::GetBranchPayloadPaths.
 *
 * GENERATED, and regenerated in place.  These packages are derived data with a stable path; nothing
 * should be authored into one by hand, and the bake refills the objects it finds rather than
 * replacing them (see UMontageTrack_Sequences::GenerateNewDataAsset for why identity matters).
 */
struct FMontageGraphPayloadPackages
{
	/** `<GraphPackagePath>_Generated` — the folder every one of this graph's payload packages sits in. */
	static FString GetGeneratedFolder(const UMontageGraph* Graph);

	/** The asset name a node's payload package uses, derived from the node's baked base name. */
	static FString GetPayloadAssetName(const FString& NodeBaseName);

	/**
	 * Find or create the package a node's payloads belong in.
	 *
	 * Returns null only when the graph has no package of its own (a transient graph in a test), in
	 * which case the caller should fall back to the graph as outer and stay in memory.
	 */
	static UPackage* GetOrCreatePayloadPackage(const UMontageGraph* Graph, const FString& NodeBaseName);

	/**
	 * Delete payload packages under this graph's generated folder that no compiled node points at.
	 *
	 * A renamed or deleted node leaves its package behind, and unlike an orphaned inner object there
	 * is nothing to clear RF_Standalone on — the file simply stays. Called by an explicit full
	 * rebuild and before the graph editor saves, never from the edit-driven drain.
	 * Reports what it would remove and only removes packages it can prove are unreferenced from
	 * outside the graph.
	 */
	static void DeleteOrphanedPayloadPackages(const UMontageGraph* Graph);
};
