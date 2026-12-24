#pragma once

#include "CoreMinimal.h"
#include "Setup/Recipes.h"

// Reads and compares version numbers, and decides when an AI program is clearly out of date. Pure.
namespace AgenUnLink
{
	enum class EAge : uint8 { Unknown, Current, Slightly, Clearly };

	/** What the makers' public files said about a program's newest version. */
	struct FLatestVersion
	{
		FString Version;         // "2.1.347"
		FString Stable;          // Claude only: the one Anthropic calls stable, behind the newest
		FString NeededFor;       // Codex only: the newest listed model that the installed Codex cannot use
		FString NeededVersion;   // and the version it needs
		bool bModelsKnown = false;   // Codex only: whether OpenAI's model list was read
	};

	/** The first a.b.c in Text. */
	AGENUNLINKCORE_API TOptional<FIntVector> ParseVersion(const FString& Text);
	/** Negative when A is older than B, positive when it is newer. */
	AGENUNLINKCORE_API int32 CompareVersions(const FIntVector& A, const FIntVector& B);

	/**
	 * How far behind Installed, any text with a version, is. Clearly is worth a message, Slightly only a small label, so that
	 * daily releases stay quiet. Programs other than the AIs are Unknown.
	 */
	AGENUNLINKCORE_API EAge JudgeAge(EProgram Program, const FString& Installed, const FLatestVersion& Latest);

	/** Body when it is a version and nothing else, else empty: a web page is not an answer. */
	AGENUNLINKCORE_API FString ExactVersion(const FString& Body);
	/** The same for the "version" field of a JSON object. */
	AGENUNLINKCORE_API FString VersionField(const FString& Json);
	/** The version in GitHub's answer about the latest release, whose tag is "v1.2.3" or "1.2.3". */
	AGENUNLINKCORE_API FString ReleaseVersion(const FString& Json);
	/** The Unreal versions that the same release has a file for, such as "5.8" for "AgenUnLink-1.2.3-UE5.8.zip". */
	AGENUNLINKCORE_API TArray<FString> ReleaseEngines(const FString& Json);
	/** The Unreal version that is running, such as "5.8". Its fixes, 5.8.1 and so on, take the same files. */
	AGENUNLINKCORE_API FString RunningEngine();

	struct FCodexModel
	{
		FString Name;
		FString Needs;   // the Codex version
	};
	/** The models in OpenAI's public list that Codex shows. Unset when Json is not that list. */
	AGENUNLINKCORE_API TOptional<TArray<FCodexModel>> ReadCodexModels(const FString& Json);
	/** Fills in NeededFor and NeededVersion: of the models Installed is too old for, the newest that Latest.Version can use. */
	AGENUNLINKCORE_API void NameMissingModel(FLatestVersion& Latest, const FString& Installed, TConstArrayView<FCodexModel> Models);

	/** "Your Claude is out of date: 1.0.0 -> 2.0.0.", and for Codex which models are missing. */
	AGENUNLINKCORE_API FString OutdatedText(EProgram Program, const FString& Installed, const FLatestVersion& Latest);
}
