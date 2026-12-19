#include "History/Conversation.h"

namespace AgenUnLink
{
	namespace
	{
		/** Longest title ClipTitle returns, in UTF-16 code units. */
		constexpr int32 HistConvMaxTitleUnits = 60;

		constexpr TCHAR HistConvEllipsis = TCHAR(0x2026);

		/** First half of a surrogate pair (U+D800-U+DBFF). */
		bool HistConvIsHighSurrogate(const TCHAR Unit)
		{
			return Unit >= TCHAR(0xD800) && Unit <= TCHAR(0xDBFF);
		}
	}

	FString ClipTitle(const FString& Text)
	{
		FString Title = Text;
		Title.ReplaceCharInline(TEXT('\r'), TEXT(' '), ESearchCase::CaseSensitive);
		Title.ReplaceCharInline(TEXT('\n'), TEXT(' '), ESearchCase::CaseSensitive);
		Title.TrimStartAndEndInline();
		if (Title.Len() <= HistConvMaxTitleUnits)
		{
			return Title;
		}

		// Room for the ellipsis; a cut must not leave half of a surrogate pair behind.
		int32 Keep = HistConvMaxTitleUnits - 1;
		if (HistConvIsHighSurrogate(Title[Keep - 1]))
		{
			--Keep;
		}
		Title.LeftInline(Keep);
		Title.AppendChar(HistConvEllipsis);
		return Title;
	}

	bool ParseHistoryTimestamp(const FString& Text, FDateTime& OutUtc)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return false;
		}

		FDateTime Parsed;
		if (!FDateTime::ParseIso8601(*Trimmed, Parsed))
		{
			return false;
		}

		// ParseIso8601 applies the zone offset without a range check, and an out-of-range FDateTime is
		// fatal when it is used later. Ticks 0 means "unknown" in FConversation, so it is refused as well.
		const int64 Ticks = Parsed.GetTicks();
		if (Ticks < 1 || Ticks > FDateTime::MaxValue().GetTicks())
		{
			return false;
		}

		OutUtc = Parsed;
		return true;
	}

	FString NormalizeProjectPath(const FString& Path)
	{
		FString Key = Path;
		Key.ReplaceCharInline(TEXT('/'), TEXT('\\'), ESearchCase::CaseSensitive);

		int32 Len = Key.Len();
		while (Len > 0 && Key[Len - 1] == TEXT('\\'))
		{
			--Len;
		}
		Key.LeftInline(Len);

		// FString::ToLower folds A-Z only. That is intended: it is independent of the locale and
		// needs no initialised subsystem, and this key is computed on a worker thread.
		Key.ToLowerInline();
		return Key;
	}

	int32 CountTurns(const FConversation& Conversation, const EHistoryTurnKind Kind)
	{
		int32 Count = 0;
		for (const FHistoryTurn& Turn : Conversation.Turns)
		{
			if (Turn.Kind == Kind)
			{
				++Count;
			}
		}
		return Count;
	}

	bool IsHistoryFileSizeAllowed(const int64 SizeBytes)
	{
		return SizeBytes >= 0 && SizeBytes <= MaxHistoryFileBytes;
	}
}
