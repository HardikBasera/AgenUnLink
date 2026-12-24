#include "Chat/ChatMarkdown.h"

#include "History/HistoryList.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const ChatMdFence = TEXT("```");

		/** Links become marks that HistoryRichText knows. Looks at every character once, however odd the line is. */
		FString ChatMdLinks(const FString& In)
		{
			FString Out;
			int32 Close = -1;   // the next ']' at or after the current place; Len when there is none
			int32 LastAddress = In.Len();   // the last ')'
			In.FindLastChar(TEXT(')'), LastAddress);
			bool bTicks = true;
			int32 At = 0;
			while (At < In.Len())
			{
				if (In[At] == TEXT('`') && bTicks)
				{
					const int32 End = In.Find(TEXT("`"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
					if (End != INDEX_NONE)
					{
						Out += In.Mid(At, End - At + 1);
						At = End + 1;
						continue;
					}
					bTicks = false;
				}
				else if (In[At] == TEXT('['))
				{
					if (Close <= At)
					{
						for (Close = At + 1; Close < In.Len() && In[Close] != TEXT(']'); ++Close)
						{
						}
					}
					if (Close > At + 1 && Close + 2 < In.Len() && In[Close + 1] == TEXT('(') && LastAddress > Close + 2)
					{
						int32 End = Close + 2;
						while (End < In.Len() && In[End] != TEXT(')') && !FChar::IsWhitespace(In[End]))
						{
							++End;
						}
						if (End < In.Len() && In[End] == TEXT(')') && End > Close + 2)
						{
							const FString Label = In.Mid(At + 1, Close - At - 1);
							const FString Address = In.Mid(Close + 2, End - Close - 2);
							int32 Ignored = 0;
							if (Address.StartsWith(TEXT("http")))
							{
								Out += Label + (Address.FindChar(TEXT('`'), Ignored) ? TEXT(" (") + Address + TEXT(")") : TEXT(" (`") + Address + TEXT("`)"));
							}
							else   // a file on this PC: its address is only noise
							{
								Out += Label.FindChar(TEXT('*'), Ignored) || Label.FindChar(TEXT('`'), Ignored) ? Label : TEXT("**") + Label + TEXT("**");
							}
							At = End + 1;
							continue;
						}
					}
				}
				Out.AppendChar(In[At++]);
			}
			return Out;
		}

		TArray<FString> ChatMdCells(const FString& Row)
		{
			int32 From = 0, To = Row.Len();
			while (From < To && Row[From] == TEXT('|')) { ++From; }
			while (To > From && Row[To - 1] == TEXT('|') && !(To - 2 >= From && Row[To - 2] == TEXT('\\'))) { --To; }
			TArray<FString> Cells;
			FString Cell;
			for (int32 At = From; At < To; ++At)
			{
				if (Row[At] == TEXT('\\') && At + 1 < To && Row[At + 1] == TEXT('|'))
				{
					Cell.AppendChar(Row[++At]);
				}
				else if (Row[At] == TEXT('|'))
				{
					Cells.Add(MoveTemp(Cell));
					Cell.Reset();
				}
				else
				{
					Cell.AppendChar(Row[At]);
				}
			}
			Cells.Add(MoveTemp(Cell));
			return Cells;
		}

		bool ChatMdHasPipe(const FString& Line)
		{
			int32 Ignored = 0;
			return Line.FindChar(TEXT('|'), Ignored);
		}

		/** The line between a table's header and its rows: | --- | :--: | */
		bool ChatMdIsDivider(const FString& Line)
		{
			if (!ChatMdHasPipe(Line))
			{
				return false;
			}
			for (FString Cell : ChatMdCells(Line.TrimStartAndEnd()))
			{
				Cell.TrimStartAndEndInline();
				Cell.RemoveFromStart(TEXT(":"));
				Cell.RemoveFromEnd(TEXT(":"));
				if (Cell.Len() < 2)
				{
					return false;
				}
				for (const TCHAR C : Cell)
				{
					if (C != TEXT('-'))
					{
						return false;
					}
				}
			}
			return true;
		}

		/** "- text", "* text", "+ text", "1. text" or "1) text", with spaces before it. */
		bool ChatMdItem(const FString& Line, FChatBlock& Out)
		{
			int32 At = 0;
			int32 Spaces = 0;
			while (At < Line.Len() && FChar::IsWhitespace(Line[At]))
			{
				Spaces += Line[At] == TEXT('\t') ? 4 : 1;
				++At;
			}
			const int32 Mark = At;
			while (At < Line.Len() && At - Mark < 3 && FChar::IsDigit(Line[At]))
			{
				++At;
			}
			const bool bNumber = At > Mark;
			if (At >= Line.Len() || !(bNumber ? Line[At] == TEXT('.') || Line[At] == TEXT(')') : Line[At] == TEXT('-') || Line[At] == TEXT('*') || Line[At] == TEXT('+')))
			{
				return false;
			}
			++At;
			if (At >= Line.Len() || !FChar::IsWhitespace(Line[At]))
			{
				return false;
			}
			Out.Kind = bNumber ? EChatBlock::Number : EChatBlock::Bullet;
			Out.Tag = bNumber ? Line.Mid(Mark, At - Mark) : FString();
			Out.Indent = Spaces / 2;
			Out.Text = ChatRichText(Line.RightChop(At).TrimStartAndEnd());
			return true;
		}
	}

	FString ChatRichText(const FString& Line)
	{
		return HistoryRichText(ChatMdLinks(Line));
	}

	TArray<FChatBlock> ParseChatMarkdown(const FString& Source)
	{
		TArray<FString> Lines;
		Source.Replace(TEXT("\r"), TEXT("")).ParseIntoArray(Lines, TEXT("\n"), false);

		TArray<FChatBlock> Blocks;
		FString Paragraph;
		const auto EndParagraph = [&Blocks, &Paragraph]
		{
			if (!Paragraph.IsEmpty())
			{
				Blocks.AddDefaulted_GetRef().Text = ChatRichText(Paragraph);
				Paragraph.Reset();
			}
		};

		for (int32 At = 0; At < Lines.Num(); ++At)
		{
			const FString Line = Lines[At].TrimStartAndEnd();
			if (Line.StartsWith(ChatMdFence))
			{
				EndParagraph();
				FChatBlock Code;
				Code.Kind = EChatBlock::Code;
				Code.Tag = Line.Replace(TEXT("`"), TEXT("")).TrimStartAndEnd();
				TArray<FString> Inside;
				for (++At; At < Lines.Num() && !Lines[At].TrimStart().StartsWith(ChatMdFence); ++At)   // its end may not have come yet
				{
					Inside.Add(Lines[At]);
				}
				Code.Text = FString::Join(Inside, TEXT("\n"));
				Blocks.Add(MoveTemp(Code));
				continue;
			}
			if (Line.IsEmpty())
			{
				EndParagraph();
				continue;
			}
			if (Line == TEXT("---") || Line == TEXT("***") || Line == TEXT("___"))
			{
				EndParagraph();
				Blocks.AddDefaulted_GetRef().Kind = EChatBlock::Rule;
				continue;
			}

			int32 Level = 0;
			while (Level < Line.Len() && Line[Level] == TEXT('#'))
			{
				++Level;
			}
			if (Level > 0 && Level <= 6 && Level < Line.Len() && Line[Level] == TEXT(' '))
			{
				EndParagraph();
				FChatBlock& Heading = Blocks.AddDefaulted_GetRef();
				Heading.Kind = EChatBlock::Heading;
				Heading.Indent = Level;
				Heading.Text = ChatRichText(Line.RightChop(Level + 1).TrimStart());
				continue;
			}
			if (ChatMdHasPipe(Line) && Lines.IsValidIndex(At + 1) && ChatMdIsDivider(Lines[At + 1]))
			{
				EndParagraph();
				FChatBlock Table;
				Table.Kind = EChatBlock::Table;
				const auto AddRow = [&Table](const FString& Row)
				{
					TArray<FString>& Cells = Table.Rows.Add_GetRef(ChatMdCells(Row));
					for (FString& Cell : Cells)
					{
						Cell = ChatRichText(Cell.TrimStartAndEnd());
					}
				};
				AddRow(Line);
				for (At += 2; At < Lines.Num() && ChatMdHasPipe(Lines[At]); ++At)
				{
					AddRow(Lines[At].TrimStartAndEnd());
				}
				--At;
				Blocks.Add(MoveTemp(Table));
				continue;
			}
			FChatBlock Item;
			if (ChatMdItem(Lines[At], Item))
			{
				EndParagraph();
				Blocks.Add(MoveTemp(Item));
				continue;
			}
			Paragraph += Paragraph.IsEmpty() ? Line : TEXT("\n") + Line;
		}
		EndParagraph();
		return Blocks;
	}
}
