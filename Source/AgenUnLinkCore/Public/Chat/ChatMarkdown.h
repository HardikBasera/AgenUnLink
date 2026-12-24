#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	enum class EChatBlock : uint8 { Paragraph, Heading, Bullet, Number, Code, Table, Rule };

	/** One block of an AI's reply. */
	struct FChatBlock
	{
		EChatBlock Kind = EChatBlock::Paragraph;
		FString Text;   // Slate rich text (styles b, i, bi, code); for Code the raw code
		FString Tag;    // Number: "1."; Code: the language
		int32 Indent = 0;   // Heading: its level, 1 to 6; Bullet and Number: how deep, 0 = outermost
		TArray<TArray<FString>> Rows;   // Table: rich text cells, the header first
	};

	/** Splits a reply into blocks. The text may stop anywhere: a code block that is still being written counts as one. Pure. */
	AGENUNLINKCORE_API TArray<FChatBlock> ParseChatMarkdown(const FString& Source);

	/** The marks inside a line as rich text. A web link keeps its address in view; one to a file only shows its name. Pure. */
	AGENUNLINKCORE_API FString ChatRichText(const FString& Line);
}
