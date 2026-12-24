#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/**
	 * The configuration an MCP client needs to launch our Node MCP server against this editor: one compact JSON
	 * object, no trailing newline. It holds the session token. Paths are written with forward slashes; an empty
	 * NodeExe is written as "node".
	 *
	 * {"mcpServers":{"agenunlink":{"command":"<NodeExe>","args":["<McpServerJs>"],"env":{"AGEN_UNLINK_PORT":"<Port>",
	 * "AGEN_UNLINK_TOKEN":"<Token>","AGEN_UNLINK_PROJECT_ROOT":"<ProjectRoot>","AGEN_UNLINK_CLI":"<CliId>"}}}}
	 */
	AGENUNLINKEDITOR_API FString BuildMcpClientConfigJson(const FString& NodeExe, const FString& McpServerJs, int32 Port, const FString& Token, const FString& ProjectRoot, const FString& CliId);

	/** <PluginDir>/Helpers/mcp-server/index.cjs, absolute, forward slashes. */
	AGENUNLINKEDITOR_API FString DefaultMcpServerJs();
}
