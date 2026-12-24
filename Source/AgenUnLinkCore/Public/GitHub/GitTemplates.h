#pragma once

#include "CoreMinimal.h"

/** The texts written into .gitignore and .gitattributes. Pure: the caller reads and writes the files (UTF-8, no BOM). */
namespace AgenUnLink
{
	/** For a project that has no .gitignore. */
	AGENUNLINKCORE_API FString UnrealGitignoreTemplate();

	struct FGitignorePlan
	{
		bool bCreate = false;   // Text is the whole file; otherwise it goes to the end
		FString Text;           // empty = nothing to do
	};
	/**
	 * What to do about the project's .gitignore. An existing file is only added to: the local history folder, and the folders
	 * Unreal generates when it names none of them.
	 */
	AGENUNLINKCORE_API FGitignorePlan PlanGitignore(bool bFileExists, const FString& ExistingText);

	/** The file patterns that go to Git LFS. */
	AGENUNLINKCORE_API const TArray<FString>& LfsTrackedPatterns();
	/** Those that Existing does not send to LFS yet. */
	AGENUNLINKCORE_API TArray<FString> MissingLfsPatterns(const FString& Existing);
	/** Existing with the missing patterns added at the end. Nothing in it is changed. */
	AGENUNLINKCORE_API FString MergeGitattributes(const FString& Existing);
}
