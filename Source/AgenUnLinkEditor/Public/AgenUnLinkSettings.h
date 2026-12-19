#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "AgenUnLinkSettings.generated.h"

/**
 * The default value of every UAgenUnLinkSettings field. This is the only place the defaults are
 * written: the member initializers and UAgenUnLinkSettings::ResetToDefaults() both read it.
 */
namespace AgenUnLink::SettingsDefaults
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

UCLASS(config=EditorPerProjectUserSettings, meta=(DisplayName="AgenUnLink"))
class AGENUNLINKEDITOR_API UAgenUnLinkSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString CliProviderId = AgenUnLink::SettingsDefaults::CliProviderId;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink", meta=(ClampMin=8, ClampMax=28))
	int32 TerminalFontSize = AgenUnLink::SettingsDefaults::TerminalFontSize;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink", meta=(ClampMin=1, ClampMax=65535))
	int32 BridgePort = AgenUnLink::SettingsDefaults::BridgePort;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString McpServerPathOverride = AgenUnLink::SettingsDefaults::McpServerPathOverride;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString ClaudePathOverride = AgenUnLink::SettingsDefaults::ClaudePathOverride;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString AntigravityPathOverride = AgenUnLink::SettingsDefaults::AntigravityPathOverride;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString CodexPathOverride = AgenUnLink::SettingsDefaults::CodexPathOverride;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	bool bAllowCodeExecution = AgenUnLink::SettingsDefaults::bAllowCodeExecution;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString GitHubOwner = AgenUnLink::SettingsDefaults::GitHubOwner;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString GitHubRepo = AgenUnLink::SettingsDefaults::GitHubRepo;

	UPROPERTY(config, EditAnywhere, Category="AgenUnLink")
	FString GitHubBranch = AgenUnLink::SettingsDefaults::GitHubBranch;

	UPROPERTY(config)
	int32 SelectedTab = AgenUnLink::SettingsDefaults::SelectedTab;

	static UAgenUnLinkSettings* Get();

	/** The executable path set for a provider (an id of AgenUnLink::CliProviders()); empty = auto-detect. */
	FString& PathOverrideOf(const FString& ProviderId);
	const FString& PathOverrideOf(const FString& ProviderId) const { return const_cast<UAgenUnLinkSettings*>(this)->PathOverrideOf(ProviderId); }

	/**
	 * Sets every field of this instance to its value in AgenUnLink::SettingsDefaults.
	 * Reads no config and writes none: a saved ini value has no effect on the result.
	 */
	void ResetToDefaults();
};
