#pragma once

#include "CoreMinimal.h"

/** Which files Git LFS takes. Pure: nothing here runs git or touches a file. */
namespace AgenUnLink
{
	/** GitHub rejects a file that is LARGER than this. */
	inline constexpr int64 LfsLargeFileThresholdBytes = 100 * 1024 * 1024;

	/** The filter rules of the .gitattributes at the repository root. Quoted patterns and macros are not read. */
	class AGENUNLINKCORE_API FLfsAttributes
	{
	public:
		FLfsAttributes() = default;
		explicit FLfsAttributes(const FString& AttributesText);

		/** Whether the last rule that matches Path sets filter=lfs. Path is relative to the root, with / or \. */
		bool Covers(const FString& Path) const;
		/** Whether the last rule with exactly this pattern (letter case ignored) sets filter=lfs. */
		bool HasLfsRuleForPattern(const FString& Pattern) const;
		int32 NumRules() const { return Rules.Num(); }

	private:
		struct FRule
		{
			FString Pattern;
			bool bSetsLfs = false;
		};
		TArray<FRule> Rules;
	};

	struct FLfsFileEntry
	{
		FString Path;          // relative to the repository root
		int64 SizeBytes = 0;   // negative = unknown
	};

	/** The files GitHub would reject: over the limit and not covered, in input order, each once. */
	AGENUNLINKCORE_API TArray<FLfsFileEntry> FindLargeFilesNotInLfs(TConstArrayView<FLfsFileEntry> Files, const FString& AttributesText);

	/** The output of git ls-files -z. */
	AGENUNLINKCORE_API TArray<FString> ParseNulSeparatedPaths(TConstArrayView<uint8> Utf8Bytes);
}
