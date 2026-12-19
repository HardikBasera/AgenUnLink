#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/**
	 * The configuration an MCP client needs to launch our Node MCP server against this editor: one compact JSON
	 * object, no trailing newline. It holds the session token. Paths are written with forward slashes.
	 *
	 * {"mcpServers":{"agenunlink":{"command":"node","args":["<McpServerJs>"],"env":{"AGEN_UNLINK_PORT":"<Port>",
	 * "AGEN_UNLINK_TOKEN":"<Token>","AGEN_UNLINK_PROJECT_ROOT":"<ProjectRoot>","AGEN_UNLINK_CLI":"<CliId>"}}}}
	 */
	AGENUNLINKEDITOR_API FString BuildMcpClientConfigJson(const FString& McpServerJs, int32 Port, const FString& Token, const FString& ProjectRoot, const FString& CliId);

	/** <PluginDir>/Node/mcp-server/build/index.js, absolute, forward slashes. */
	AGENUNLINKEDITOR_API FString DefaultMcpServerJs();
}
