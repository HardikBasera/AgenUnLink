#pragma once

#include "CoreMinimal.h"
#include "Cli/CliLaunch.h"
#include "Cli/CliProviders.h"

// What starting a CLI needs from this machine: programs, folders and the files that carry the bridge's address.
// Everything here may be called from any thread and blocks on files; nothing touches engine objects.
namespace AgenUnLink
{
	/**
	 * The folders of PATH: the editor's own, then those of the user's and the machine's PATH in the registry that it lacks,
	 * so that a program installed after the editor started is found. Each folder once, compared without case.
	 */
	AGENUNLINKEDITOR_API TArray<FString> FreshPathDirs();

	/** This machine's values for CliExeCandidates. */
	AGENUNLINKEDITOR_API FCliEnv ReadCliEnv(const FString& PathOverride);

	/** The first candidate that is a file; empty when none is. */
	AGENUNLINKEDITOR_API FString ResolveExecutable(TConstArrayView<FCliExeCandidate> Candidates);

	/** %LOCALAPPDATA%\AgenUnLink: what AgenUnLink keeps for this Windows user, shared by all projects. */
	AGENUNLINKEDITOR_API FString UserDataRoot();

	struct FNodeProgram
	{
		FString Exe;             // empty = there is none
		FString VersionOutput;   // what "node --version" printed; empty when it can't be asked
	};

	/** Every node.exe there is, best first: AgenUnLink's own copy below Root, those on PATH, the default folder. */
	AGENUNLINKEDITOR_API TArray<FString> NodeCandidates(const FString& Root);

	/** What "<Exe> --version" prints. Asked once per file and kept until the file changes; empty when it can't be asked. */
	AGENUNLINKEDITOR_API FString NodeVersionOf(const FString& Exe);

	/** The first candidate that is new enough; when none is, the first one, so that the user can be told that it is too old. */
	AGENUNLINKEDITOR_API FNodeProgram PickNode(TConstArrayView<FString> Candidates, TFunctionRef<FString(const FString&)> VersionOf);

	/** The Node.js that AgenUnLink runs on this machine. */
	AGENUNLINKEDITOR_API FNodeProgram FindNode();

	/** FindNode().Exe */
	AGENUNLINKEDITOR_API FString ResolveNodeExe();

	/** gh.exe, GitHub's command line; empty when there is none. */
	AGENUNLINKEDITOR_API FString ResolveGitHubExe();

	/** The provider's executable. Empty, with a message for the user in OutError, when there is none. */
	AGENUNLINKEDITOR_API FString ResolveCliExe(const FString& ProviderId, const FString& PathOverride, FString& OutError);

	/** Whether "<Exe> --help" mentions Needle. Asked once per program and kept for this run of the editor; false when it cannot be asked. */
	AGENUNLINKEDITOR_API bool CliHelpMentions(const FString& Exe, const FString& Needle);

	/**
	 * Folder of this editor process for files that hold the bridge token, created on demand: in the user's local
	 * application data, which other users of the machine cannot read.
	 */
	AGENUNLINKEDITOR_API FString SessionFilesDir();

	/** Deletes SessionFilesDir() and those of editors that are no longer running. */
	AGENUNLINKEDITOR_API void DeleteSessionFiles();

	/** %USERPROFILE%/.gemini/config/mcp_config.json, the one file Antigravity reads its MCP servers from. */
	AGENUNLINKEDITOR_API FString AntigravityConfigPath();

	/**
	 * Connects a CLI to the MCP server in Info and returns the arguments that do it. Files with the token go to FilesDir;
	 * for Antigravity the user's own AntigravityConfig is extended, or left alone when it cannot be read. Info.TokenFile is
	 * ignored. OutProblem is empty on success; otherwise it says why the CLI starts without the tools, and the result is empty.
	 */
	AGENUNLINKEDITOR_API TArray<FString> WireCli(const FString& ProviderId, FMcpLaunchInfo Info, const FString& FilesDir,
		const FString& AntigravityConfig, bool bSupportsAppendSystemPrompt, FString& OutProblem, const FString& SystemPrompt = AgentSystemPrompt());
}
