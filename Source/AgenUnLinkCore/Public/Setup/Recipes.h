#pragma once

#include "CoreMinimal.h"

// What AgenUnLink can install for the user, and the scripts that do it. Pure text: nothing here runs anything.
namespace AgenUnLink
{
	enum class EProgram : uint8 { Node, Claude, Codex, Antigravity, GitHub };

	/** All programs in the order of the setup list. */
	AGENUNLINKCORE_API TConstArrayView<EProgram> AllPrograms();
	/** The three AIs, in the order in which one is picked for the user. */
	AGENUNLINKCORE_API TConstArrayView<EProgram> AiPrograms();
	/** Stable name of a program, also of its run folder: "Node", "Claude", ... */
	AGENUNLINKCORE_API const TCHAR* ProgramKey(EProgram Program);
	/** The id of an AI among CliProviders(); empty for the others. */
	AGENUNLINKCORE_API FString ProviderIdOf(EProgram Program);

	/** The Node.js version AgenUnLink installs as its own copy. */
	inline constexpr const TCHAR* PrivateNodeVersion = TEXT("26.15.0");

	struct FRecipe
	{
		FString Name;        // "ChatGPT (Codex)"
		FString Publisher;   // "OpenAI"
		FString Size;        // about how much is downloaded
		FString Page;        // the maker's download page, for when the install fails
		FString Script;      // what WrapRecipe() takes
	};

	struct FRecipeEnv
	{
		FString Root;          // %LOCALAPPDATA%\AgenUnLink
		FString UserProfile;   // %USERPROFILE%
		/** The key below HKEY_CURRENT_USER with the user's PATH. Tests use a throwaway key. */
		FString EnvironmentKey = TEXT("Environment");
	};

	/** The recipe that installs Program: the maker's own script or file, for the user's account only. */
	AGENUNLINKCORE_API FRecipe InstallRecipe(EProgram Program, const FRecipeEnv& Env);

	/**
	 * The recipe that updates Program, installed at Exe, with its own updater. Its Script is empty when only a command can be
	 * shown: installs from winget, and GitHub. Without Exe it installs.
	 */
	AGENUNLINKCORE_API FRecipe UpdateRecipe(EProgram Program, const FString& Exe, const FRecipeEnv& Env);
	/** What a person can type in a terminal to update it; empty for Node.js. */
	AGENUNLINKCORE_API FString ManualUpdateCommand(EProgram Program, const FString& Exe);

	/** Downloads a Node.js zip, checks it against Sha256, and unpacks it to Root\node\(version). Does nothing when that is there. */
	AGENUNLINKCORE_API FString NodeInstallScript(const FString& Url, const FString& Sha256, const FString& Root);

	/** Adds Folder at the end of the user's PATH in the registry, keeping the value's type and every entry as it is written. */
	AGENUNLINKCORE_API FString AddToUserPathScript(const FString& Folder, const FString& EnvironmentKey);

	/**
	 * Script inside the frame that every run has: output to log.txt, the exit code to exit.txt, both beside the script file,
	 * and the functions Write-Log, Save-File, Save-Script, Invoke-Native and Invoke-Script. Any error ends the run as failed.
	 */
	AGENUNLINKCORE_API FString WrapRecipe(const FString& Script);

	/** Text as a PowerShell string literal. */
	AGENUNLINKCORE_API FString QuotePowerShell(const FString& Text);
}
