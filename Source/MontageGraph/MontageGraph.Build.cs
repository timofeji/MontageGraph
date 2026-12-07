// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
using UnrealBuildTool;

public class MontageGraph : ModuleRules
{
	public MontageGraph(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"GameplayAbilities",
		});

		// Chaos/PhysicsCore: the narrowphase a target's bodies are swept with (Collision/MGNarrowPhase).
		// RenderCore/RHI: the collision debug's scene proxy (Collision/MGCollisionDebugComponent).
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"Chaos",
			"PhysicsCore",
			"RenderCore",
			"RHI",
		});
	}
}
