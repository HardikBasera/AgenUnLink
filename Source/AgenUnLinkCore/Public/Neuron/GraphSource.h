#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** What one C++ file says about classes, by their C++ names. */
	struct FGraphSourceFile
	{
		struct FClass
		{
			FString Name;
			TArray<FString> Bases;
		};
		struct FUse
		{
			FString User;
			FString Used;
		};
		TArray<FClass> Classes;	// defined here, outside of other classes; no structs
		TArray<FUse> Uses;	// each pair once; a class using itself is left out
	};

	/**
	 * Reads one file, without comments, strings and preprocessor lines. Uses are the names in Known that a class mentions in
	 * its body or in its functions (AGun::Fire); code outside of them counts for Home, the class that the file is named after.
	 * A forward declaration is no use. This reads names, not meaning: good for a map, not for a compiler. Pure.
	 */
	AGENUNLINKCORE_API FGraphSourceFile ReadGraphSource(FStringView Text, const FString& Home, const TSet<FString>& Known);
}
