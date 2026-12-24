using UnrealBuildTool;

public class AgenUnLinkCore : ModuleRules
{
	public AgenUnLinkCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Json", "Projects" });
	}
}
