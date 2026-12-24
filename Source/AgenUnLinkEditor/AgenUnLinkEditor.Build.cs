using UnrealBuildTool;

public class AgenUnLinkEditor : ModuleRules
{
	public AgenUnLinkEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "UnrealEd", "Slate", "SlateCore", "Json", "DeveloperSettings", "Projects", "AgenUnLinkCore" });
		PrivateDependencyModuleNames.AddRange(new string[] { "HTTP", "PhysicsCore", "Settings", "RenderCore", "RHI", "Sockets", "InputCore", "ApplicationCore", "ToolMenus", "DesktopPlatform", "ImageCore", "ImageWrapper", "AssetRegistry", "ContentBrowser", "LiveCoding", "SubobjectDataInterface", "MaterialEditor", "LevelEditor", "MainFrame" });
		// FPackageReader: what a package holds, without loading it.
		PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Source", "Runtime", "AssetRegistry", "Internal"));
		// Looked up at run time: the Python plugin may be switched off.
		PrivateIncludePathModuleNames.Add("PythonScriptPlugin");
	}
}
