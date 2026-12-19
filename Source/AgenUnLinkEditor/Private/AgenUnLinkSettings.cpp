#include "AgenUnLinkSettings.h"

UAgenUnLinkSettings* UAgenUnLinkSettings::Get()
{
	return GetMutableDefault<UAgenUnLinkSettings>();
}

FString& UAgenUnLinkSettings::PathOverrideOf(const FString& ProviderId)
{
	if (ProviderId == TEXT("codex"))
	{
		return CodexPathOverride;
	}
	return ProviderId == TEXT("antigravity") ? AntigravityPathOverride : ClaudePathOverride;
}

void UAgenUnLinkSettings::ResetToDefaults()
{
	namespace Defaults = AgenUnLink::SettingsDefaults;

	CliProviderId = Defaults::CliProviderId;
	TerminalFontSize = Defaults::TerminalFontSize;
	BridgePort = Defaults::BridgePort;
	McpServerPathOverride = Defaults::McpServerPathOverride;
	ClaudePathOverride = Defaults::ClaudePathOverride;
	AntigravityPathOverride = Defaults::AntigravityPathOverride;
	CodexPathOverride = Defaults::CodexPathOverride;
	bAllowCodeExecution = Defaults::bAllowCodeExecution;
	GitHubOwner = Defaults::GitHubOwner;
	GitHubRepo = Defaults::GitHubRepo;
	GitHubBranch = Defaults::GitHubBranch;
	SelectedTab = Defaults::SelectedTab;
}
