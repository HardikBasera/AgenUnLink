#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Lowest Node.js major version AgenUnLink runs on. */
	inline constexpr int32 MinNodeMajorVersion = 20;

	/** Stable issue ids, in the order CheckPrerequisites reports them. */
	namespace PrereqId
	{
		inline constexpr const TCHAR* NodeMissing         = TEXT("node-missing");
		inline constexpr const TCHAR* NodeTooOld          = TEXT("node-too-old");
		inline constexpr const TCHAR* PtyHostNotInstalled = TEXT("pty-host-not-installed");
		inline constexpr const TCHAR* McpNotBuilt         = TEXT("mcp-not-built");
		inline constexpr const TCHAR* CliNotFound         = TEXT("cli-not-found");
	}

	/** Facts the caller has already probed. Every flag defaults to false, so a default-constructed value reports every issue. */
	struct FPrereqInputs
	{
		bool bNodeFound = false;            // a node executable was located
		FString NodeVersionOutput;          // raw stdout of `node --version`; read only when bNodeFound
		bool bPtyHostEntryExists = false;   // <Plugin>/Node/pty-host/index.js exists
		bool bNodePtyInstalled = false;     // <Plugin>/Node/pty-host/node_modules/node-pty is installed
		bool bMcpServerBuilt = false;       // the MCP server entry script (override or <Plugin>/Node/mcp-server/build/index.js) exists
		bool bCliFound = false;             // the selected CLI executable was resolved
		FString CliNotFoundMessage;         // provider's "not found" text; read only when !bCliFound
		FString CliDisplayName;             // e.g. "Claude"; read only when !bCliFound
	};

	/** One launch blocker. Id is one of PrereqId. Message says what is wrong, FixHint says what to do. Both are single-line UI text (the cli-not-found Message is whatever the caller passed). */
	struct FPrereqIssue
	{
		FString Id;
		FString Message;
		FString FixHint;
	};

	/**
	 * Major version from the output of `node --version`: "v18.19.0" -> 18. Returns 0 when the text does not
	 * start with a version (after leading whitespace), and for a major of 0. Range of results: 0..9999.
	 * Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API int32 ParseNodeMajorVersion(const FString& VersionOutput);

	/**
	 * Launch blockers for the given facts, in the fixed order node-missing, node-too-old, pty-host-not-installed,
	 * mcp-not-built, cli-not-found. At most one issue per id, 0 to 4 issues in total (node-missing and node-too-old
	 * never appear together). Empty array = ready to launch. Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API TArray<FPrereqIssue> CheckPrerequisites(const FPrereqInputs& Inputs);
}
