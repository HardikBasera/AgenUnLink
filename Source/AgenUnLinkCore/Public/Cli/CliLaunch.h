#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Key of the AgenUnLink MCP server in every CLI's configuration. A valid TOML bare key. */
	inline constexpr const TCHAR* McpServerKey = TEXT("agenunlink");

	/** What an MCP server entry is built from. Plain data; nothing here is validated. */
	struct FMcpLaunchInfo
	{
		FString McpServerJs;   // absolute path of the MCP server script (build/index.js), either slash direction. Empty = no MCP server: the builders wire nothing.
		FString NodeExe;       // full path of node.exe, written as given. Empty = "node", found on the PATH of whoever starts the server.
		int32 Port = 0;        // bridge port, written in decimal
		FString Token;         // bridge session token, written as given; may be empty. Goes into configuration files only, never into argv.
		FString TokenFile;     // absolute path of a file that holds Token, either slash direction; the caller writes it. For CLIs configured through argv (Codex).
		FString ProjectRoot;   // absolute project root, either slash direction
		FString CliId;         // id of the provider being launched. Not read by the builders below: each writes its own id.
	};

	/**
	 * Content of the file passed to `claude --mcp-config`: one compact JSON object, no trailing newline.
	 * Returns an empty string when Info.McpServerJs is empty. Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API FString BuildClaudeMcpConfigJson(const FMcpLaunchInfo& Info);

	/**
	 * File name (no directory) of the per-project Claude config: agenunlink-mcp-<8 lower-case hex>.json.
	 * The hash depends on ProjectRoot exactly as spelled (ASCII letter case aside), so pass the same spelling every time.
	 */
	AGENUNLINKCORE_API FString ClaudeMcpConfigFileName(const FString& ProjectRoot);

	/**
	 * argv for claude. ConfigFilePath is the file written from BuildClaudeMcpConfigJson; empty = MCP not wired, result is empty.
	 * bSupportsAppendSystemPrompt: `claude --help` mentions --append-system-prompt (probed by the caller).
	 */
	AGENUNLINKCORE_API TArray<FString> BuildClaudeArgs(const FString& ConfigFilePath, bool bSupportsAppendSystemPrompt, const FString& SystemPrompt);

	/**
	 * New content for Antigravity's mcp_config.json: ExistingJsonText with mcpServers["agenunlink"] set, every other
	 * key and server kept. Indented, no trailing newline. Blank, unparsable, non-object or too deeply nested existing text, and
	 * text whose mcpServers is neither an object nor null, is replaced by a fresh object. bOutExistingDiscarded (optional) is set to true only when non-blank existing text could not
	 * be kept, so the caller can leave the file alone; false otherwise. Returns an empty string (write nothing) when
	 * Info.McpServerJs is empty. Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API FString MergeAntigravityMcpConfig(const FString& ExistingJsonText, const FMcpLaunchInfo& Info, bool* bOutExistingDiscarded = nullptr);

	/**
	 * argv for codex: `-c`, `key=value` pairs (two entries per override) that register the MCP server and pass SystemPrompt
	 * as developer_instructions. Empty when Info.McpServerJs is empty. Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API TArray<FString> BuildCodexArgs(const FMcpLaunchInfo& Info, const FString& SystemPrompt);

	/** Steering for a CLI connected to the editor: one line, no double quotes. For BuildClaudeArgs and BuildCodexArgs. */
	AGENUNLINKCORE_API const FString& AgentSystemPrompt();
	/** The same for the Chat view, whose user may be new to Unreal. */
	AGENUNLINKCORE_API const FString& ChatSystemPrompt();

	/** Value of the UBPTY_ARGS environment variable: a compact JSON array of strings that JSON.parse turns back into Args. */
	AGENUNLINKCORE_API FString SerializeArgvJson(TConstArrayView<FString> Args);
}
