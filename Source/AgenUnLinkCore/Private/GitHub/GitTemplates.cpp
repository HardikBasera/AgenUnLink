#include "GitHub/GitTemplates.h"
#include "GitHub/LfsRules.h"

namespace AgenUnLink
{
	namespace GitTemplatesPrivate
	{
		// Anchored with a slash: a content folder that is called Saved is not a generated one.
		const TCHAR* const Generated =
			TEXT("# Unreal generated / cache folders\n")
			TEXT("/Binaries/\n")
			TEXT("/DerivedDataCache/\n")
			TEXT("/Intermediate/\n")
			TEXT("/Saved/\n")
			TEXT("/Plugins/**/Binaries/\n")
			TEXT("/Plugins/**/Intermediate/\n");
		const TCHAR* const History =
			TEXT("# AgenUnLink local history (never commit)\n")
			TEXT(".agenunlink/\n");
	}

	FString UnrealGitignoreTemplate()
	{
		return FString(
			TEXT("# ----- AgenUnLink: generated .gitignore for Unreal Engine projects -----\n")
			TEXT("\n"))
			+ GitTemplatesPrivate::Generated + FString(
			TEXT("\n")
			TEXT("# Generated project files (regenerate them from the .uproject)\n")
			TEXT("*.sln\n")
			TEXT("*.slnx\n")
			TEXT("*.suo\n")
			TEXT("*.user\n")
			TEXT("*.userprefs\n")
			TEXT("*.sdf\n")
			TEXT("*.opensdf\n")
			TEXT("*.opendb\n")
			TEXT("*.VC.db\n")
			TEXT("*.xcodeproj\n")
			TEXT("*.xcworkspace\n")
			TEXT("*.code-workspace\n")
			TEXT("\n")
			TEXT("# Packaged builds\n")
			TEXT("*.apk\n")
			TEXT("*.aab\n")
			TEXT("*.ipa\n")
			TEXT("\n")
			TEXT("# Visual Studio / Rider / VS Code\n")
			TEXT(".vs/\n")
			TEXT(".idea/\n")
			TEXT(".vscode/\n")
			TEXT("\n")
			TEXT("# Node dependencies\n")
			TEXT("node_modules/\n")
			TEXT("\n")
			TEXT("# OS files\n")
			TEXT(".DS_Store\n")
			TEXT("Thumbs.db\n")
			TEXT("\n"))
			+ GitTemplatesPrivate::History;
	}

	FGitignorePlan PlanGitignore(bool bFileExists, const FString& ExistingText)
	{
		if (!bFileExists)
		{
			return { true, UnrealGitignoreTemplate() };
		}
		FGitignorePlan Out;
		const auto Mentions = [&ExistingText](const TCHAR* Text) { return ExistingText.Contains(Text, ESearchCase::CaseSensitive); };
		// Without any rule for them the first commit would take gigabytes of files that Unreal makes again by itself.
		if (!Mentions(TEXT("Intermediate")) && !Mentions(TEXT("DerivedDataCache")) && !Mentions(TEXT("Saved")) && !Mentions(TEXT("Binaries")))
		{
			Out.Text += FString(TEXT("\n")) + GitTemplatesPrivate::Generated;
		}
		if (!Mentions(TEXT(".agenunlink")))
		{
			Out.Text += FString(TEXT("\n")) + GitTemplatesPrivate::History;
		}
		if (!Out.Text.IsEmpty() && !ExistingText.IsEmpty() && !ExistingText.EndsWith(TEXT("\n")))
		{
			Out.Text.InsertAt(0, TEXT('\n'));
		}
		return Out;
	}

	const TArray<FString>& LfsTrackedPatterns()
	{
		static const TArray<FString> Patterns = {
			TEXT("*.uasset"), TEXT("*.umap"), TEXT("*.png"), TEXT("*.jpg"), TEXT("*.jpeg"), TEXT("*.tga"), TEXT("*.exr"), TEXT("*.hdr"), TEXT("*.psd"), TEXT("*.tif"), TEXT("*.tiff"), TEXT("*.bmp"), TEXT("*.wav"), TEXT("*.mp3"), TEXT("*.ogg"), TEXT("*.flac"), TEXT("*.mp4"), TEXT("*.mov"), TEXT("*.fbx"), TEXT("*.obj"), TEXT("*.abc"), TEXT("*.blend"), TEXT("*.max"), TEXT("*.ma"), TEXT("*.mb"), TEXT("*.ztl"), TEXT("*.spp"), TEXT("*.sbsar"), TEXT("*.bin"), TEXT("*.zip"), TEXT("*.7z") };
		return Patterns;
	}

	TArray<FString> MissingLfsPatterns(const FString& Existing)
	{
		const FLfsAttributes Attributes(Existing);
		return LfsTrackedPatterns().FilterByPredicate([&Attributes](const FString& Pattern) { return !Attributes.HasLfsRuleForPattern(Pattern); });
	}

	FString MergeGitattributes(const FString& Existing)
	{
		const TArray<FString> Missing = MissingLfsPatterns(Existing);
		if (Missing.IsEmpty())
		{
			return Existing;
		}
		const TCHAR* LineEnd = Existing.Contains(TEXT("\r\n")) ? TEXT("\r\n") : TEXT("\n");
		FString Out = Existing;
		if (!Existing.IsEmpty())
		{
			Out += Existing.EndsWith(TEXT("\n")) ? TEXT("") : LineEnd;
			Out += LineEnd;
		}
		Out += FString(TEXT("# Git LFS (added by AgenUnLink)")) + LineEnd;
		for (const FString& Pattern : Missing)
		{
			Out += Pattern + TEXT(" filter=lfs diff=lfs merge=lfs -text") + LineEnd;
		}
		return Out;
	}
}
