#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class SWidgetSwitcher;

namespace AgenUnLink
{
	class SChatView;
	class STerminalView;

	/** The content of the AgenUnLink editor tab: Terminal, History, Analysis, GitHub, Neuron, Settings. */
	class AGENUNLINKEDITOR_API SAgenUnLinkWindow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAgenUnLinkWindow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SAgenUnLinkWindow() override;

		static const TArray<FString>& TabNames();
		/** Index into TabNames(). bRemember: the tab opens again next time. */
		void ShowTab(int32 Index, bool bRemember = true);
		/** Shows the list of what has to be installed on the first page, or again the chat or the terminal, as chosen. */
		void ShowSetup(bool bShow);
		/** Shows the terminal on the first page, also when the chat is chosen. */
		void ShowTerminal();

	private:
		TSharedRef<SWidget> MakeTerminal();
		TSharedRef<SWidget> MakeSettings();
		TSharedRef<SWidget> MakeProviderPicker();
		/** One banner for each thing that keeps the CLI or its tools from running. */
		void RefreshBanners();

		TSharedPtr<SWidgetSwitcher> Switcher;
		TSharedPtr<SWidgetSwitcher> FirstPage;   // terminal, setup list, chat
		TSharedPtr<SChatView> ChatView;
		TSharedPtr<STerminalView> TerminalView;
		TSharedPtr<SVerticalBox> Banners;
		FString BannerState;
		FDelegateHandle ChangedHandle;
		TArray<TSharedPtr<FString>> ProviderIds;
	};

	/** Registers the dockable tab and its entry Window > AgenUnLink and the one for the setup, and the toolbar button. Game thread. */
	void RegisterAgenUnLinkTab();
	void UnregisterAgenUnLinkTab();
	/** Opens the tab, or brings it to the front. TabIndex below 0 keeps the page it shows. */
	void OpenAgenUnLinkTab(int32 TabIndex = -1);
	/** Opens the tab with the setup list. */
	void OpenAgenUnLinkSetup();
	/** Opens the tab by itself the first time in each project, so that a new user finds it. */
	void OpenAgenUnLinkTabOnce();
	/** Saves a picture of the tab as it is on the screen to a PNG file. */
	bool SaveAgenUnLinkTabPicture(const FString& Path);
}
