#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class SWidgetSwitcher;

namespace AgenUnLink
{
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

	private:
		TSharedRef<SWidget> MakeTerminal();
		TSharedRef<SWidget> MakeSettings();
		TSharedRef<SWidget> MakeProviderPicker();
		/** One banner for each thing that keeps the CLI or its tools from running. */
		void RefreshBanners();

		TSharedPtr<SWidgetSwitcher> Switcher;
		TSharedPtr<STerminalView> TerminalView;
		TSharedPtr<SVerticalBox> Banners;
		FString BannerState;
		FDelegateHandle ChangedHandle;
		TArray<TSharedPtr<FString>> ProviderIds;
	};

	/** Registers the dockable tab and its entry Window > AgenUnLink. Game thread. */
	void RegisterAgenUnLinkTab();
	void UnregisterAgenUnLinkTab();
	/** Opens the tab, or brings it to the front. TabIndex below 0 keeps the page it shows. */
	void OpenAgenUnLinkTab(int32 TabIndex = -1);
	/** Saves a picture of the tab as it is on the screen to a PNG file. */
	bool SaveAgenUnLinkTabPicture(const FString& Path);
}
