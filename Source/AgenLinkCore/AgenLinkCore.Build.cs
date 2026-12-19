using UnrealBuildTool;

public class AgenLinkCore : ModuleRules
{
	public AgenLinkCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Json" });
	}
}
