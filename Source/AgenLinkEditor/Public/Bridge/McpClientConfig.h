#pragma once

#include "CoreMinimal.h"

namespace AgenLink
{
	/**
	 * The configuration an MCP client needs to launch our Node MCP server against this editor: one compact JSON
	 * object, no trailing newline. It holds the session token. Paths are written with forward slashes.
	 *
	 * {"mcpServers":{"agenlink-unreal":{"command":"node","args":["<McpServerJs>"],"env":{"AGEN_LINK_PORT":"<Port>",
	 * "AGEN_LINK_TOKEN":"<Token>","AGEN_LINK_PROJECT_ROOT":"<ProjectRoot>","AGEN_LINK_CLI":"<CliId>"}}}}
	 */
	AGENLINKEDITOR_API FString BuildMcpClientConfigJson(const FString& McpServerJs, int32 Port, const FString& Token, const FString& ProjectRoot, const FString& CliId);

	/** <PluginDir>/Node/mcp-server/build/index.js, absolute, forward slashes. */
	AGENLINKEDITOR_API FString DefaultMcpServerJs();
}
