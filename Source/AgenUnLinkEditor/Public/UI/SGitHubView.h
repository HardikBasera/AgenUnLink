#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SVerticalBox;

namespace AgenUnLink
{
	class FGitHubModel;

	/** The GitHub page: the account, the project's repository, commit and push, and Git LFS. */
	class AGENUNLINKEDITOR_API SGitHubView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SGitHubView) : _Model(nullptr) {}
			/** Null = the editor's own. */
			SLATE_ARGUMENT(FGitHubModel*, Model)
			SLATE_EVENT(FSimpleDelegate, OnOpenSetup)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		/** Builds the page again. */
		void Rebuild();
		void AddAccount(SVerticalBox& To);
		void AddRepository(SVerticalBox& To);
		void AddLink(SVerticalBox& To);
		void AddCreate(SVerticalBox& To);
		void AddAdvanced(SVerticalBox& To);
		void AddTooLarge(SVerticalBox& To);
		void AddLfs(SVerticalBox& To);
		void Create();
		void Push();
		TSharedRef<SWidget> MakeButton(const FString& Text, TFunction<void()> Click, TFunction<bool()> Enabled = nullptr);

		FGitHubModel* Model = nullptr;
		FSimpleDelegate OnOpenSetup;
		TSharedPtr<SBox> Page;
		TArray<TSharedPtr<FString>> AccountOptions;
		TArray<TSharedPtr<FString>> RepoOptions;
		int32 AccountPick = 0;
		int32 RepoPick = 0;
		bool bCreateNew = false;
		bool bAdvanced = false;
		FString NewName;
		FString NewDescription;
		bool bNewPrivate = true;
		bool bNewPush = true;
		FString ToldCode;
	};
}
