#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "AgenLinkSettings.generated.h"

/**
 * The default value of every UAgenLinkSettings field. This is the only place the defaults are
 * written: the member initializers and UAgenLinkSettings::ResetToDefaults() both read it.
 */
namespace AgenLink::SettingsDefaults
{
	inline constexpr const TCHAR* CliProviderId = TEXT("claude");
	inline constexpr int32 TerminalFontSize = 13;
	inline constexpr int32 BridgePort = 6578;
	inline constexpr const TCHAR* McpServerPathOverride = TEXT("");
	inline constexpr const TCHAR* ClaudePathOverride = TEXT("");
	inline constexpr const TCHAR* AntigravityPathOverride = TEXT("");
	inline constexpr const TCHAR* CodexPathOverride = TEXT("");
	inline constexpr bool bAllowCodeExecution = false;
	inline constexpr const TCHAR* GitHubOwner = TEXT("");
	inline constexpr const TCHAR* GitHubRepo = TEXT("");
	inline constexpr const TCHAR* GitHubBranch = TEXT("main");
	inline constexpr int32 SelectedTab = 0;
}

UCLASS(config=EditorPerProjectUserSettings, meta=(DisplayName="Agen-Link"))
class AGENLINKEDITOR_API UAgenLinkSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString CliProviderId = AgenLink::SettingsDefaults::CliProviderId;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link", meta=(ClampMin=8, ClampMax=28))
	int32 TerminalFontSize = AgenLink::SettingsDefaults::TerminalFontSize;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link", meta=(ClampMin=1, ClampMax=65535))
	int32 BridgePort = AgenLink::SettingsDefaults::BridgePort;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString McpServerPathOverride = AgenLink::SettingsDefaults::McpServerPathOverride;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString ClaudePathOverride = AgenLink::SettingsDefaults::ClaudePathOverride;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString AntigravityPathOverride = AgenLink::SettingsDefaults::AntigravityPathOverride;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString CodexPathOverride = AgenLink::SettingsDefaults::CodexPathOverride;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	bool bAllowCodeExecution = AgenLink::SettingsDefaults::bAllowCodeExecution;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString GitHubOwner = AgenLink::SettingsDefaults::GitHubOwner;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString GitHubRepo = AgenLink::SettingsDefaults::GitHubRepo;

	UPROPERTY(config, EditAnywhere, Category="Agen-Link")
	FString GitHubBranch = AgenLink::SettingsDefaults::GitHubBranch;

	UPROPERTY(config)
	int32 SelectedTab = AgenLink::SettingsDefaults::SelectedTab;

	static UAgenLinkSettings* Get();

	/** The executable path set for a provider (an id of AgenLink::CliProviders()); empty = auto-detect. */
	FString& PathOverrideOf(const FString& ProviderId);
	const FString& PathOverrideOf(const FString& ProviderId) const { return const_cast<UAgenLinkSettings*>(this)->PathOverrideOf(ProviderId); }

	/**
	 * Sets every field of this instance to its value in AgenLink::SettingsDefaults.
	 * Reads no config and writes none: a saved ini value has no effect on the result.
	 */
	void ResetToDefaults();
};
