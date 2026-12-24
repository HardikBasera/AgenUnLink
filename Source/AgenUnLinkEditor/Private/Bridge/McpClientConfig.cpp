#include "Bridge/McpClientConfig.h"
#include "AgenUnLinkPaths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

FString AgenUnLink::BuildMcpClientConfigJson(const FString& NodeExe, const FString& McpServerJs, int32 Port, const FString& Token, const FString& ProjectRoot, const FString& CliId)
{
	const auto Forward = [](const FString& Path) { return Path.Replace(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive); };

	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteObjectStart(TEXT("mcpServers"));
	Writer->WriteObjectStart(TEXT("agenunlink"));
	Writer->WriteValue(TEXT("command"), NodeExe.IsEmpty() ? FString(TEXT("node")) : Forward(NodeExe));
	Writer->WriteArrayStart(TEXT("args"));
	Writer->WriteValue(Forward(McpServerJs));
	Writer->WriteArrayEnd();
	Writer->WriteObjectStart(TEXT("env"));
	Writer->WriteValue(TEXT("AGEN_UNLINK_PORT"), FString::FromInt(Port));
	Writer->WriteValue(TEXT("AGEN_UNLINK_TOKEN"), Token);
	Writer->WriteValue(TEXT("AGEN_UNLINK_PROJECT_ROOT"), Forward(ProjectRoot));
	Writer->WriteValue(TEXT("AGEN_UNLINK_CLI"), CliId);
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Json;
}

FString AgenUnLink::DefaultMcpServerJs()
{
	return PluginDir() / TEXT("Helpers/mcp-server/index.cjs");
}
