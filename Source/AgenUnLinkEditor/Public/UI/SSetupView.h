#pragma once

#include "Setup/SetupList.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace AgenUnLink
{
	/** The list of what AgenUnLink needs, with an Install button for each missing program. Looks things up only while it is on the screen. */
	class SSetupView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSetupView) {}
			/** The user wants to begin; the chosen AI is installed and saved in the settings. */
			SLATE_EVENT(FSimpleDelegate, OnStart)
			/** The user wants to see the terminal without starting anything. */
			SLATE_EVENT(FSimpleDelegate, OnClose)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		/** The user's own paths for the AIs, as FSetupState::Watch() takes them. */
		static TMap<EProgram, FString> PathOverrides();

	private:
		EActiveTimerReturnType Refresh(double, float);
		TSharedRef<SWidget> MakeRow(EProgram Program, const FString& Title, const FString& Purpose);
		FSetupRow RowOf(EProgram Program) const;

		FSimpleDelegate OnStart;
		TSharedPtr<SVerticalBox> List;
		FSetupSnapshot Seen;
		TSet<EProgram> Details;
		FString Drawn;
	};
}
