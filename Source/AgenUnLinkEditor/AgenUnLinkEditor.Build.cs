using UnrealBuildTool;

public class AgenUnLinkEditor : ModuleRules
{
	public AgenUnLinkEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "UnrealEd", "Slate", "SlateCore", "Json", "DeveloperSettings", "Projects", "AgenUnLinkCore" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Sockets", "InputCore", "ApplicationCore", "ToolMenus", "DesktopPlatform", "ImageCore", "ImageWrapper", "AssetRegistry", "ContentBrowser", "LiveCoding", "SubobjectDataInterface", "MaterialEditor", "LevelEditor" });
		// Looked up at run time: the Python plugin may be switched off.
		PrivateIncludePathModuleNames.Add("PythonScriptPlugin");
	}
}
