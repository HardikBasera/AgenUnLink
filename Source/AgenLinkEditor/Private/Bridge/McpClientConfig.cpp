#include "Bridge/McpClientConfig.h"
#include "AgenLinkPaths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

FString AgenLink::BuildMcpClientConfigJson(const FString& McpServerJs, int32 Port, const FString& Token, const FString& ProjectRoot, const FString& CliId)
{
	const auto Forward = [](const FString& Path) { return Path.Replace(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive); };

	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteObjectStart(TEXT("mcpServers"));
	Writer->WriteObjectStart(TEXT("agenlink-unreal"));
	Writer->WriteValue(TEXT("command"), TEXT("node"));
	Writer->WriteArrayStart(TEXT("args"));
	Writer->WriteValue(Forward(McpServerJs));
	Writer->WriteArrayEnd();
	Writer->WriteObjectStart(TEXT("env"));
	Writer->WriteValue(TEXT("AGEN_LINK_PORT"), FString::FromInt(Port));
	Writer->WriteValue(TEXT("AGEN_LINK_TOKEN"), Token);
	Writer->WriteValue(TEXT("AGEN_LINK_PROJECT_ROOT"), Forward(ProjectRoot));
	Writer->WriteValue(TEXT("AGEN_LINK_CLI"), CliId);
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Json;
}

FString AgenLink::DefaultMcpServerJs()
{
	return PluginDir() / TEXT("Node/mcp-server/build/index.js");
}
