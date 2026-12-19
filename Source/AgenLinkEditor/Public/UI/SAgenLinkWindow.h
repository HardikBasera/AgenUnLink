#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class SWidgetSwitcher;

namespace AgenLink
{
	class STerminalView;

	/** The content of the Agen-Link editor tab: Terminal, History, Analysis, GitHub, Neuron, Settings. */
	class AGENLINKEDITOR_API SAgenLinkWindow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAgenLinkWindow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SAgenLinkWindow() override;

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

	/** Registers the dockable tab and its entry Window > Agen-Link. Game thread. */
	void RegisterAgenLinkTab();
	void UnregisterAgenLinkTab();
	/** Opens the tab, or brings it to the front. TabIndex below 0 keeps the page it shows. */
	void OpenAgenLinkTab(int32 TabIndex = -1);
	/** Saves a picture of the tab as it is on the screen to a PNG file. */
	bool SaveAgenLinkTabPicture(const FString& Path);
}
