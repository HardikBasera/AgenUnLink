#include "Neuron/GraphSource.h"

namespace AgenUnLink
{
	namespace
	{
		bool GraphIsWordChar(TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); }

		/** Splits C++ into words, "::" and single characters. */
		class FGraphLexer
		{
		public:
			explicit FGraphLexer(FStringView InText) : Text(InText) {}

			/** False at the end. bOutColumnZero: the token starts its line. */
			bool Next(FStringView& Out)
			{
				Skip();
				if (At >= Text.Len())
				{
					return false;
				}
				bColumnZero = At == 0 || Text[At - 1] == TEXT('\n');
				const int32 Start = At;
				if (GraphIsWordChar(Text[At]))
				{
					// The digit separator of 1'000 belongs to the number.
					const bool bNumber = FChar::IsDigit(Text[At]);
					while (At < Text.Len() && (GraphIsWordChar(Text[At]) || (bNumber && (Text[At] == TEXT('\'') || Text[At] == TEXT('.')))))
					{
						++At;
					}
				}
				else
				{
					At += Text[At] == TEXT(':') && At + 1 < Text.Len() && Text[At + 1] == TEXT(':') ? 2 : 1;
				}
				Out = Text.Mid(Start, At - Start);
				return true;
			}
			FStringView Peek()
			{
				const TGuardValue<int32> Back(At, At);
				const TGuardValue<bool> BackColumn(bColumnZero, bColumnZero);
				FStringView Token;
				Next(Token);
				return Token;
			}
			bool IsAtColumnZero() const { return bColumnZero; }

		private:
			void Skip()
			{
				while (At < Text.Len())
				{
					const TCHAR C = Text[At];
					const TCHAR Then = At + 1 < Text.Len() ? Text[At + 1] : TEXT('\0');
					if (FChar::IsWhitespace(C))
					{
						++At;
					}
					else if (C == TEXT('/') && Then == TEXT('/'))
					{
						SkipLine();
					}
					else if (C == TEXT('/') && Then == TEXT('*'))
					{
						const int32 End = Text.Mid(At + 2).Find(TEXTVIEW("*/"));
						At = End == INDEX_NONE ? Text.Len() : At + End + 4;
					}
					else if (C == TEXT('#'))
					{
						SkipLine();
					}
					else if (C == TEXT('"'))
					{
						const bool bRaw = At > 0 && Text[At - 1] == TEXT('R');
						bRaw ? SkipRaw() : SkipQuoted(C);
					}
					else if (C == TEXT('\''))
					{
						SkipQuoted(C);
					}
					else
					{
						return;
					}
				}
			}
			/** To the end of the line, or of the last line when lines go on with a backslash. */
			void SkipLine()
			{
				while (At < Text.Len())
				{
					if (Text[At] == TEXT('\n'))
					{
						int32 Last = At - 1;
						Last -= Last >= 0 && Text[Last] == TEXT('\r') ? 1 : 0;
						if (Last < 0 || Text[Last] != TEXT('\\'))
						{
							return;
						}
					}
					++At;
				}
			}
			void SkipQuoted(TCHAR Quote)
			{
				for (++At; At < Text.Len() && Text[At] != Quote && Text[At] != TEXT('\n'); ++At)
				{
					At += Text[At] == TEXT('\\') ? 1 : 0;
				}
				++At;
			}
			void SkipRaw()
			{
				const FStringView Rest = Text.Mid(At + 1);
				int32 Open = INDEX_NONE;
				if (!Rest.FindChar(TEXT('('), Open) || Open > 16)
				{
					SkipQuoted(TEXT('"'));
					return;
				}
				const FString End = FString(TEXT(")")) + FString(Rest.Left(Open)) + TEXT("\"");
				const int32 Found = Rest.Find(End);
				At = Found == INDEX_NONE ? Text.Len() : At + 1 + Found + End.Len();
			}

			FStringView Text;
			int32 At = 0;
			bool bColumnZero = false;
		};

		struct FGraphScope
		{
			bool bNamespace = false;
			FString Owner;	// the class whose code is in here
		};
	}

	FGraphSourceFile ReadGraphSource(FStringView Text, const FString& Home, const TSet<FString>& Known)
	{
		FGraphSourceFile Out;
		TSet<TPair<FString, FString>> Seen;
		const auto IsKnown = [&Known](FStringView Word)
		{
			// The set ignores case, C++ does not.
			const FString* const Found = Known.FindByHash(GetTypeHash(Word), Word);
			return Found != nullptr && Word.Equals(*Found, ESearchCase::CaseSensitive);
		};
		const auto AddUse = [&](const FString& User, const FString& Used)
		{
			bool bAlready = User.IsEmpty() || User == Used;
			if (!bAlready)
			{
				Seen.Add({ User, Used }, &bAlready);
			}
			if (!bAlready)
			{
				Out.Uses.Add({ User, Used });
			}
		};

		FGraphLexer Lexer(Text);
		TArray<FGraphScope> Scopes;
		// A statement outside of all classes and functions: whose it is, is known at its end.
		FString Owner = Home;
		TArray<FString> Mentioned;
		bool bNamespaceNext = false;
		FStringView Previous;
		const auto EndStatement = [&]
		{
			for (const FString& Word : Mentioned)
			{
				AddUse(Owner, Word);
			}
			Mentioned.Reset();
		};

		FStringView Token;
		while (Lexer.Next(Token))
		{
			const FStringView Before = Previous;
			Previous = Token;
			const bool bOutside = !Scopes.ContainsByPredicate([](const FGraphScope& Scope) { return !Scope.bNamespace; });
			if (Token == TEXTVIEW("{"))
			{
				if (bOutside && !bNamespaceNext)
				{
					EndStatement();
				}
				Scopes.Add({ bOutside && bNamespaceNext, bOutside ? Owner : Scopes.Last().Owner });
				bNamespaceNext = false;
				continue;
			}
			if (Token == TEXTVIEW("}"))
			{
				if (Lexer.IsAtColumnZero())
				{
					Scopes.Reset();	// also heals what #if made uneven
				}
				else if (Scopes.Num() > 0)
				{
					Scopes.Pop();
				}
				const FStringView Then = Lexer.Peek();
				const bool bGoesOn = Then == TEXTVIEW(",") || Then == TEXTVIEW("{");	// AGun::AGun() : Ammo{ 3 }, Range{ 5 } {
				if (!bOutside && !bGoesOn && !Scopes.ContainsByPredicate([](const FGraphScope& Scope) { return !Scope.bNamespace; }))
				{
					Owner = Home;
				}
				continue;
			}
			if (!GraphIsWordChar(Token[0]))
			{
				if (bOutside && Token == TEXTVIEW(";"))
				{
					EndStatement();
					Owner = Home;
					bNamespaceNext = false;
				}
				continue;
			}
			if (bOutside && (Token == TEXTVIEW("namespace") || Token == TEXTVIEW("extern")))
			{
				bNamespaceNext = Before != TEXTVIEW("using");
				continue;
			}
			const bool bClass = Token == TEXTVIEW("class");
			if (bOutside && (bClass || Token == TEXTVIEW("struct") || Token == TEXTVIEW("union"))
				&& Before != TEXTVIEW("enum") && Before != TEXTVIEW("<") && Before != TEXTVIEW(",") && Before != TEXTVIEW("("))
			{
				// class [macros] Name [final] [: bases] {      or something else, that is no definition.
				FStringView Name;
				FStringView Part;
				bool bRead = Lexer.Next(Part);
				while (bRead && (GraphIsWordChar(Part[0]) || Part == TEXTVIEW("(")))
				{
					if (Part == TEXTVIEW("("))
					{
						for (int32 Depth = 1; Depth > 0 && Lexer.Next(Part); )
						{
							Depth += Part == TEXTVIEW("(") ? 1 : Part == TEXTVIEW(")") ? -1 : 0;
						}
						Name = FStringView();	// the word before was a macro
					}
					else if (Part != TEXTVIEW("final"))
					{
						Name = Part;
					}
					bRead = Lexer.Next(Part);
				}
				Previous = Part;
				TArray<FString> Bases;
				if (bRead && Part == TEXTVIEW(":"))
				{
					int32 Angles = 0;
					while (Lexer.Next(Part) && Part != TEXTVIEW("{") && Part != TEXTVIEW(";"))
					{
						Angles += Part == TEXTVIEW("<") ? 1 : Part == TEXTVIEW(">") ? -1 : 0;
						if (IsKnown(Part))
						{
							Angles == 0 ? (void)Bases.AddUnique(FString(Part)) : AddUse(FString(Name), FString(Part));
						}
					}
				}
				if (Part == TEXTVIEW("{") && !Name.IsEmpty())
				{
					EndStatement();
					if (bClass)
					{
						Out.Classes.Add({ FString(Name), MoveTemp(Bases) });
					}
					Scopes.Add({ false, bClass ? FString(Name) : Owner });
				}
				else if (Part == TEXTVIEW("{"))
				{
					Scopes.Add({ false, Owner });
				}
				continue;
			}
			if (!IsKnown(Token))
			{
				continue;
			}
			if (!bOutside)
			{
				AddUse(Scopes.Last().Owner, FString(Token));
				continue;
			}
			if (Lexer.Peek() == TEXTVIEW("::"))
			{
				Owner = FString(Token);	// AGun::Fire(...): the last one of the statement is the function's class
			}
			Mentioned.AddUnique(FString(Token));
		}
		EndStatement();
		return Out;
	}
}
