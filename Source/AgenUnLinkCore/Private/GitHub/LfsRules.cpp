#include "GitHub/LfsRules.h"

namespace AgenUnLink
{
	namespace LfsRulesPrivate
	{
		TCHAR Fold(TCHAR Char)
		{
			return Char >= 'A' && Char <= 'Z' ? TCHAR(Char + ('a' - 'A')) : Char;
		}

		bool IsBetween(TCHAR Char, TCHAR First, TCHAR Last)
		{
			return Char >= First && Char <= Last;
		}

		/** One character of [...]: single characters and ranges as First..Last, classes by name. */
		struct FMember
		{
			TCHAR First = 0;
			TCHAR Last = 0;
			FString Class;
		};

		bool IsInClass(TCHAR C, const FString& Name)
		{
			const bool bLetter = IsBetween(Fold(C), 'a', 'z');
			const bool bDigit = IsBetween(C, '0', '9');
			const bool bGraph = IsBetween(C, 0x21, 0x7E);
			return Name == TEXT("alnum") ? bLetter || bDigit
				: Name == TEXT("alpha") || Name == TEXT("lower") || Name == TEXT("upper") ? bLetter
				: Name == TEXT("blank") ? C == ' ' || C == '\t'
				: Name == TEXT("cntrl") ? C < 0x20 || C == 0x7F
				: Name == TEXT("digit") ? bDigit
				: Name == TEXT("graph") ? bGraph
				: Name == TEXT("print") ? bGraph || C == ' '
				: Name == TEXT("punct") ? bGraph && !bLetter && !bDigit
				: Name == TEXT("space") ? C == ' ' || IsBetween(C, 0x09, 0x0D)
				: bDigit || IsBetween(Fold(C), 'a', 'f');
		}

		bool IsClassName(const FString& Name)
		{
			static const TCHAR* const Names[] = { TEXT("alnum"), TEXT("alpha"), TEXT("blank"), TEXT("cntrl"), TEXT("digit"), TEXT("graph"), TEXT("lower"), TEXT("print"), TEXT("punct"), TEXT("space"), TEXT("upper"), TEXT("xdigit") };
			for (const TCHAR* Known : Names)
			{
				if (Name.Equals(Known, ESearchCase::CaseSensitive))
				{
					return true;
				}
			}
			return false;
		}

		enum class EToken : uint8 { Char, AnyChar, AnyRun, Set };
		struct FToken
		{
			EToken Kind = EToken::Char;
			TCHAR Char = 0;
			bool bNegated = false;
			TArray<FMember> Members;

			bool Matches(TCHAR C) const
			{
				if (Kind == EToken::AnyChar)
				{
					return true;
				}
				if (Kind == EToken::Char)
				{
					return Fold(C) == Fold(Char);
				}
				const TCHAR Lower = Fold(C);
				const TCHAR Upper = IsBetween(Lower, 'a', 'z') ? TCHAR(Lower - ('a' - 'A')) : Lower;
				bool bIn = false;
				for (const FMember& Member : Members)
				{
					bIn |= Member.Class.IsEmpty() ? IsBetween(C, Member.First, Member.Last) || IsBetween(Lower, Member.First, Member.Last) || IsBetween(Upper, Member.First, Member.Last)
						: IsInClass(C, Member.Class);
				}
				return bIn != bNegated;
			}
		};

		/** Reads [...] from At, which is just behind the bracket. False when it is malformed. */
		bool ReadSet(const FString& Text, int32& At, FToken& Out)
		{
			Out.Kind = EToken::Set;
			if (At < Text.Len() && (Text[At] == '!' || Text[At] == '^'))
			{
				Out.bNegated = true;
				++At;
			}
			// The last single character, which a - may turn into the start of a range.
			TOptional<TCHAR> Before;
			for (bool bFirst = true; At < Text.Len(); bFirst = false)
			{
				TCHAR Char = Text[At++];
				if (Char == ']' && !bFirst)
				{
					return true;
				}
				if (Char == '[' && At < Text.Len() && Text[At] == ':')
				{
					int32 End = At + 1;
					while (End < Text.Len() && Text[End] != ']')
					{
						++End;
					}
					if (End < Text.Len() && End - 1 > At && Text[End - 1] == ':')
					{
						const FString Name = Text.Mid(At + 1, End - At - 2);
						if (!IsClassName(Name))
						{
							return false;
						}
						Out.Members.Add({ 0, 0, Name });
						At = End + 1;
						Before.Reset();
						continue;
					}
				}
				else if (Char == '-' && Before.IsSet() && At < Text.Len() && Text[At] != ']')
				{
					TCHAR Last = Text[At++];
					if (Last == '\\')
					{
						if (At >= Text.Len())
						{
							return false;
						}
						Last = Text[At++];
					}
					if (Before.GetValue() <= Last)
					{
						Out.Members.Add({ Before.GetValue(), Last, FString() });
					}
					Before.Reset();
					continue;
				}
				else if (Char == '\\')
				{
					if (At >= Text.Len())
					{
						return false;
					}
					Char = Text[At++];
				}
				Out.Members.Add({ Char, Char, FString() });
				Before = Char;
			}
			return false;
		}

		/** One part of a pattern, between two slashes. */
		struct FSegment
		{
			bool bAnyDepth = false;   // ** : any number of parts, none too
			TArray<FToken> Tokens;

			bool Parse(const FString& Text)
			{
				for (int32 At = 0; At < Text.Len();)
				{
					const TCHAR Char = Text[At++];
					if (Char == '*')
					{
						if (Tokens.IsEmpty() || Tokens.Last().Kind != EToken::AnyRun)
						{
							Tokens.AddDefaulted_GetRef().Kind = EToken::AnyRun;
						}
						continue;
					}
					FToken& Token = Tokens.AddDefaulted_GetRef();
					if (Char == '?')
					{
						Token.Kind = EToken::AnyChar;
					}
					else if (Char == '[')
					{
						if (!ReadSet(Text, At, Token))
						{
							return false;
						}
					}
					else if (Char == '\\')
					{
						if (At >= Text.Len())
						{
							return false;
						}
						Token.Char = Text[At++];
					}
					else
					{
						Token.Char = Char;
					}
				}
				return true;
			}
		};

		/**
		 * Wildcard matching without recursion: after a mismatch only the last run is made longer, so the time is at most
		 * the product of the two lengths.
		 */
		bool MatchRuns(int32 NumPatterns, int32 NumItems, TFunctionRef<bool(int32)> IsRun, TFunctionRef<bool(int32, int32)> Matches)
		{
			int32 Pattern = 0, Item = 0, Run = INDEX_NONE, RunItem = 0;
			while (Item < NumItems)
			{
				if (Pattern < NumPatterns && IsRun(Pattern))
				{
					Run = Pattern++;
					RunItem = Item;
				}
				else if (Pattern < NumPatterns && Matches(Pattern, Item))
				{
					++Pattern;
					++Item;
				}
				else if (Run != INDEX_NONE)
				{
					Pattern = Run + 1;
					Item = ++RunItem;
				}
				else
				{
					return false;
				}
			}
			while (Pattern < NumPatterns && IsRun(Pattern))
			{
				++Pattern;
			}
			return Pattern == NumPatterns;
		}

		bool MatchSegment(const FSegment& Segment, const FString& Piece)
		{
			return MatchRuns(Segment.Tokens.Num(), Piece.Len(), [&](int32 Index) { return Segment.Tokens[Index].Kind == EToken::AnyRun; },
				[&](int32 Index, int32 At) { return Segment.Tokens[Index].Matches(Piece[At]); });
		}

		bool MatchPattern(FString Pattern, TConstArrayView<FString> Pieces)
		{
			TArray<FString> Parts;
			const bool bAnywhere = !Pattern.Contains(TEXT("/"));
			if (bAnywhere)
			{
				Parts.Add(Pattern);
			}
			else
			{
				Pattern.RemoveFromStart(TEXT("/"));
				Pattern.ParseIntoArray(Parts, TEXT("/"), false);
			}
			TArray<FSegment> Segments;
			for (int32 Index = 0; Index < Parts.Num(); ++Index)
			{
				if (Parts[Index].IsEmpty())
				{
					return false;
				}
				if (!bAnywhere && Parts[Index] == TEXT("**"))
				{
					if (Index == Parts.Num() - 1)
					{
						// At the end it stands for at least one part.
						Segments.AddDefaulted_GetRef().Parse(TEXT("*"));
					}
					Segments.AddDefaulted_GetRef().bAnyDepth = true;
				}
				else if (!Segments.AddDefaulted_GetRef().Parse(Parts[Index]))
				{
					return false;
				}
			}
			if (bAnywhere)
			{
				return MatchSegment(Segments[0], Pieces.Last());
			}
			return MatchRuns(Segments.Num(), Pieces.Num(), [&](int32 Index) { return Segments[Index].bAnyDepth; }, [&](int32 Index, int32 At) { return MatchSegment(Segments[Index], Pieces[At]); });
		}
	}

	FLfsAttributes::FLfsAttributes(const FString& AttributesText)
	{
		TArray<FString> Lines;
		AttributesText.ParseIntoArray(Lines, TEXT("\n"), false);
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			FString& Line = Lines[Index];
			Line.RemoveFromEnd(TEXT("\r"));
			if (Index == 0 && !Line.IsEmpty() && Line[0] == 0xFEFF)
			{
				Line.RightChopInline(1);
			}
			const TCHAR* const Blanks[] = { TEXT(" "), TEXT("\t") };
			TArray<FString> Words;
			Line.ParseIntoArray(Words, Blanks, UE_ARRAY_COUNT(Blanks), true);
			if (Words.IsEmpty() || Words[0][0] == '#' || Words[0][0] == '"' || Words[0][0] == '!' || Words[0].StartsWith(TEXT("[attr]"), ESearchCase::CaseSensitive) || Words[0].EndsWith(TEXT("/")))
			{
				continue;
			}
			TOptional<bool> Sets;
			for (int32 Word = 1; Word < Words.Num(); ++Word)
			{
				const FString& Attribute = Words[Word];
				const auto Is = [&Attribute](const TCHAR* Text) { return Attribute.Equals(Text, ESearchCase::CaseSensitive); };
				if (Is(TEXT("filter=lfs")))
				{
					Sets = true;
				}
				else if (Is(TEXT("filter")) || Is(TEXT("-filter")) || Is(TEXT("!filter")) || Attribute.StartsWith(TEXT("filter="), ESearchCase::CaseSensitive))
				{
					Sets = false;
				}
			}
			if (Sets.IsSet())
			{
				Rules.Add({ Words[0], Sets.GetValue() });
			}
		}
	}

	bool FLfsAttributes::Covers(const FString& Path) const
	{
		FString Clean = Path.Replace(TEXT("\\"), TEXT("/"));
		Clean.RemoveFromStart(TEXT("./"));
		TArray<FString> Pieces;
		Clean.ParseIntoArray(Pieces, TEXT("/"), true);
		if (Pieces.IsEmpty())
		{
			return false;
		}
		// The last one that matches decides.
		for (int32 Index = Rules.Num() - 1; Index >= 0; --Index)
		{
			if (LfsRulesPrivate::MatchPattern(Rules[Index].Pattern, Pieces))
			{
				return Rules[Index].bSetsLfs;
			}
		}
		return false;
	}

	bool FLfsAttributes::HasLfsRuleForPattern(const FString& Pattern) const
	{
		const int32 Index = Rules.FindLastByPredicate([&Pattern](const FRule& Rule) { return Rule.Pattern.Equals(Pattern, ESearchCase::IgnoreCase); });
		return Index != INDEX_NONE && Rules[Index].bSetsLfs;
	}

	TArray<FLfsFileEntry> FindLargeFilesNotInLfs(TConstArrayView<FLfsFileEntry> Files, const FString& AttributesText)
	{
		const FLfsAttributes Attributes(AttributesText);
		TArray<FLfsFileEntry> Out;
		for (const FLfsFileEntry& File : Files)
		{
			if (!File.Path.IsEmpty() && File.SizeBytes > LfsLargeFileThresholdBytes && !Attributes.Covers(File.Path)
				&& !Out.ContainsByPredicate([&File](const FLfsFileEntry& Other) { return Other.Path.Equals(File.Path, ESearchCase::CaseSensitive); }))
			{
				Out.Add(File);
			}
		}
		return Out;
	}

	TArray<FString> ParseNulSeparatedPaths(TConstArrayView<uint8> Utf8Bytes)
	{
		TArray<FString> Out;
		for (int32 Start = 0, At = 0; At <= Utf8Bytes.Num(); ++At)
		{
			if (At == Utf8Bytes.Num() || Utf8Bytes[At] == 0)
			{
				if (At > Start)
				{
					const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData() + Start), At - Start);
					Out.Add(FString::ConstructFromPtrSize(Text.Get(), Text.Length()));
				}
				Start = At + 1;
			}
		}
		return Out;
	}
}
