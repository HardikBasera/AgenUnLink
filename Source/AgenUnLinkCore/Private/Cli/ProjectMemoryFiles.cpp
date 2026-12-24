#include "Cli/ProjectMemoryFiles.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"

namespace AgenUnLink
{
	namespace
	{
		// The "Too large" message below spells the limit out.
		static_assert(MaxMemoryFileBytes == 4 * 1024 * 1024, "Update the 'over 4 MiB' message in this file when MaxMemoryFileBytes changes.");

		/** The rules block without its first line: everything that follows AgentsRulesMarker, starting with that line's line feed. */
		const TCHAR* const ProjMemRulesAfterMarker =
			TEXT("\n")
			TEXT("## HARD RULES \u2014 you control a LIVE Unreal Editor\n")
			TEXT("\n")
			TEXT("The agen_* MCP tools read AND change the running Unreal Editor directly. Follow these rules:\n")
			TEXT("\n")
			TEXT("1. NEVER ask the user about editor state a tool can answer. Level contents ->\n")
			TEXT("   agen_get_level_hierarchy / agen_find_actors. One actor's details -> agen_get_actor.\n")
			TEXT("   Errors -> agen_read_console + agen_get_compile_errors. Project/levels/play state -> agen_get_project_info.\n")
			TEXT("2. NEVER write an editor script (Python, an Editor Utility Blueprint or a one-off C++ editor\n")
			TEXT("   command) for an operation a tool covers: creating/modifying/deleting actors, components and\n")
			TEXT("   their properties, levels, Blueprints, materials, asset moves, console commands, play mode\n")
			TEXT("   (PIE), selection, tests, screenshots.\n")
			TEXT("   Write C++ (.h/.cpp) files ONLY for gameplay/runtime code the project actually needs.\n")
			TEXT("3. After creating/editing C++ files: agen_refresh_assets -> poll agen_get_compile_errors until\n")
			TEXT("   isCompiling=false and errorCount=0. Fix errors before continuing.\n")
			TEXT("4. agen_playmode play/stop answer BEFORE play-in-editor (PIE) actually starts or stops, and the\n")
			TEXT("   editor can be busy for a few seconds (PIE, level load, compile). Poll agen_playmode\n")
			TEXT("   {action:\"status\"} until it reports the state you asked for. Retry tools \u2014 do not fall\n")
			TEXT("   back to scripts or questions because one call failed.\n")
			TEXT("5. Tool edits to levels are Undo-able and NOT saved. Say what changed; call\n")
			TEXT("   agen_manage_level {action:\"save\"} only when the user agrees. Asset operations are permanent.\n")
			TEXT("6. Target actors by the id the read tools return (the actor's internal name); an attachment path\n")
			TEXT("   of labels \"Parent/Child\" or a unique label is the fallback. Verify visual results with\n")
			TEXT("   agen_capture_screenshot and read the PNG yourself.\n")
			TEXT("\n")
			TEXT("## Tool cheat sheet\n")
			TEXT("\n")
			TEXT("READ  : get_project_info \u00B7 read_console \u00B7 get_compile_errors \u00B7 get_level_hierarchy \u00B7\n")
			TEXT("        find_actors \u00B7 get_actor \u00B7 get_selection \u00B7 find_assets \u00B7\n")
			TEXT("        audit_level \u00B7 audit_assets \u00B7 perf_status \u00B7 perf_report \u00B7\n")
			TEXT("        graph_status \u00B7 graph_query \u00B7 graph_systems\n")
			TEXT("WRITE : create_actor \u00B7 modify_actor \u00B7 delete_actors \u00B7 manage_component \u00B7\n")
			TEXT("        set_component_properties \u00B7 manage_level \u00B7 manage_asset \u00B7 execute_console_command \u00B7\n")
			TEXT("        playmode \u00B7 set_selection \u00B7 run_tests \u00B7 capture_screenshot \u00B7\n")
			TEXT("        refresh_assets \u00B7 apply_fixes \u00B7 perf_start \u00B7 graph_build \u00B7 graph_name_systems \u00B7\n")
			TEXT("        execute_code (Python; only if enabled in Settings)\n");

		/** The seed from its title up to the engine version. */
		const TCHAR* const ProjMemSeedHead =
			TEXT("# Project memory (AgenUnLink, shared)\n")
			TEXT("\n")
			TEXT("> Local & gitignored. Read by the Claude, Antigravity and Codex CLIs launched from the\n")
			TEXT("> Unreal Editor \"AgenUnLink\" terminal. Record durable knowledge here so the other CLIs do not\n")
			TEXT("> have to re-scan the project from scratch.\n")
			TEXT("\n")
			TEXT("## This project\n")
			TEXT("\n")
			TEXT("- Unreal Engine ");

		const TCHAR* const ProjMemSeedBeforeProjectName = TEXT("\n- Project: ");
		const TCHAR* const ProjMemSeedBeforeRendererNotes = TEXT("\n- Renderer: ");
		const TCHAR* const ProjMemSeedBeforeRules = TEXT("\n\n");

		/** The seed after the rules block. */
		const TCHAR* const ProjMemSeedTail =
			TEXT("\n")
			TEXT("## Memory\n")
			TEXT("\n")
			TEXT("- BEFORE scanning the project, call `agen_memory_search` to reuse what the other CLIs already learned.\n")
			TEXT("- When you learn something durable (an architecture decision, a gotcha, where a system lives),\n")
			TEXT("  record it with `agen_memory_append` so the other CLIs inherit it.\n")
			TEXT("\n")
			TEXT("## Notes\n")
			TEXT("\n")
			TEXT("(Durable project notes accumulate here and in the shared memory store.)\n");

		const TCHAR* const ProjMemIncludeHeader = TEXT("# Project memory\n\nShared, always-in-context project memory lives in AGENTS.md (read by the Claude, Antigravity and Codex CLIs):\n\n");
		const TCHAR* const ProjMemAgentsFileName = TEXT("AGENTS.md");
		const TCHAR* const ProjMemIncludeLine = TEXT("@AGENTS.md\n");

		const TCHAR* const ProjMemGitignoreHeader = TEXT("# ----- AgenUnLink (local, do not commit) -----");
		const TCHAR* const ProjMemGitignoreEntries[] = {
			TEXT(".agenunlink/"),
			TEXT(".gemini/"),
			TEXT(".codex/"),
			TEXT("AGENTS.md"),
			TEXT("CLAUDE.md"),
			TEXT("GEMINI.md"),
		};
		constexpr int32 ProjMemGitignoreEntryCount = UE_ARRAY_COUNT(ProjMemGitignoreEntries);

		/** A fact as one trimmed line; "unknown" when nothing is left. */
		FString ProjMemCleanFact(const FString& Fact)
		{
			FString Clean = Fact
				.Replace(TEXT("\r"), TEXT(" "), ESearchCase::CaseSensitive)
				.Replace(TEXT("\n"), TEXT(" "), ESearchCase::CaseSensitive)
				.TrimStartAndEnd();
			return Clean.IsEmpty() ? FString(TEXT("unknown")) : Clean;
		}

		/**
		 * Sets OutPresent[i] when some line of Text equals ProjMemGitignoreEntries[i] (case-sensitive) once the line's
		 * trailing whitespace is removed. Lines are separated by line feeds only; leading whitespace is part of the line.
		 */
		void ProjMemFindGitignoreEntries(const FString& Text, bool OutPresent[ProjMemGitignoreEntryCount])
		{
			const TCHAR* const Chars = *Text;
			const int32 Len = Text.Len();

			int32 LineStart = 0;
			while (LineStart < Len)
			{
				int32 LineEnd = LineStart;
				while (LineEnd < Len && Chars[LineEnd] != TEXT('\n'))
				{
					++LineEnd;
				}

				int32 TrimmedEnd = LineEnd;
				while (TrimmedEnd > LineStart && FChar::IsWhitespace(Chars[TrimmedEnd - 1]))
				{
					--TrimmedEnd;
				}

				const FStringView Line(Chars + LineStart, TrimmedEnd - LineStart);
				for (int32 i = 0; i < ProjMemGitignoreEntryCount; ++i)
				{
					if (Line.Equals(FStringView(ProjMemGitignoreEntries[i]), ESearchCase::CaseSensitive))
					{
						OutPresent[i] = true;
					}
				}

				LineStart = LineEnd + 1;
			}
		}

		/** True when Bytes starts with a UTF-16 byte-order mark of either byte order (a UTF-32 little-endian mark starts the same way). */
		bool ProjMemStartsWithUtf16Bom(const TArray<uint8>& Bytes)
		{
			return Bytes.Num() >= 2
				&& ((Bytes[0] == 0xFF && Bytes[1] == 0xFE) || (Bytes[0] == 0xFE && Bytes[1] == 0xFF));
		}

		/**
		 * Brings one file in ProjectRoot to Transform(its current text): creates it when it is missing, appends the
		 * added text when it exists, and leaves it unopened when nothing would change. Transform must return its
		 * argument followed by a (possibly empty) suffix. Adds one message to OutMessages when the file is skipped
		 * or cannot be read or written.
		 */
		void ProjMemEnsureFile(const FString& ProjectRoot, const TCHAR* Name, TFunctionRef<FString(const FString&)> Transform, TArray<FString>& OutMessages)
		{
			IFileManager& FileManager = IFileManager::Get();
			const FString Path = FPaths::Combine(ProjectRoot, Name);
			const bool bExists = FileManager.FileExists(*Path);

			FString Existing;
			if (bExists)
			{
				if (FileManager.FileSize(*Path) > MaxMemoryFileBytes)
				{
					OutMessages.Add(TEXT("Too large (over 4 MiB), left unchanged: ") + Path);
					return;
				}

				TArray<uint8> Bytes;
				if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
				{
					OutMessages.Add(TEXT("Could not read ") + Path);
					return;
				}

				if (ProjMemStartsWithUtf16Bom(Bytes))
				{
					OutMessages.Add(TEXT("UTF-16 encoded, left unchanged: ") + Path);
					return;
				}

				// A zero-length file has no buffer to decode.
				if (Bytes.Num() > 0)
				{
					FFileHelper::BufferToString(Existing, Bytes.GetData(), Bytes.Num());
				}
			}

			const FString New = Transform(Existing);
			if (New.Equals(Existing, ESearchCase::CaseSensitive))
			{
				return;
			}

			// An existing file only gets the added text appended, so the bytes already in it stay as they are.
			const bool bSaved = bExists
				? FFileHelper::SaveStringToFile(New.RightChop(Existing.Len()), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &FileManager, FILEWRITE_Append)
				: FFileHelper::SaveStringToFile(New, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			if (!bSaved)
			{
				OutMessages.Add(TEXT("Could not write ") + Path);
			}
		}
	}

	FString BuildAgentsRulesBlock()
	{
		return FString(AgentsRulesMarker) + ProjMemRulesAfterMarker;
	}

	FString BuildAgentsSeed(const FProjectFacts& Facts)
	{
		// Plain concatenation: the fact texts are inserted as they are and never scanned for anything.
		FString Seed = ProjMemSeedHead;
		Seed += ProjMemCleanFact(Facts.EngineVersion);
		Seed += ProjMemSeedBeforeProjectName;
		Seed += ProjMemCleanFact(Facts.ProjectName);
		Seed += ProjMemSeedBeforeRendererNotes;
		Seed += ProjMemCleanFact(Facts.RendererNotes);
		Seed += ProjMemSeedBeforeRules;
		Seed += BuildAgentsRulesBlock();
		Seed += ProjMemSeedTail;
		return Seed;
	}

	FString UpgradeAgentsFile(const FString& Existing)
	{
		if (Existing.Contains(AgentsRulesMarker, ESearchCase::CaseSensitive))
		{
			return Existing;
		}
		return Existing + TEXT("\n") + BuildAgentsRulesBlock();
	}

	FString ProjectMemoryIncludeHeader()
	{
		return ProjMemIncludeHeader;
	}

	FString EnsureIncludeLine(const FString& Existing, const FString& HeaderForNewFile)
	{
		if (Existing.IsEmpty())
		{
			return HeaderForNewFile + ProjMemIncludeLine;
		}
		if (Existing.Contains(ProjMemAgentsFileName, ESearchCase::CaseSensitive))
		{
			return Existing;
		}
		return Existing + TEXT("\n") + ProjMemIncludeLine;
	}

	FString MergeGitignoreBlock(const FString& Existing)
	{
		// The file's line-ending style is that of its first line break.
		int32 FirstLineFeed = INDEX_NONE;
		const bool bCrlf = Existing.FindChar(TEXT('\n'), FirstLineFeed) && FirstLineFeed > 0 && Existing[FirstLineFeed - 1] == TEXT('\r');
		const TCHAR* const Eol = bCrlf ? TEXT("\r\n") : TEXT("\n");

		const bool bHeaderPresent = Existing.Contains(ProjMemGitignoreHeader, ESearchCase::CaseSensitive);
		bool bEntryPresent[ProjMemGitignoreEntryCount] = {};
		ProjMemFindGitignoreEntries(Existing, bEntryPresent);

		FString Add;
		if (!bHeaderPresent)
		{
			Add += Eol;
			Add += ProjMemGitignoreHeader;
			Add += Eol;
		}
		for (int32 i = 0; i < ProjMemGitignoreEntryCount; ++i)
		{
			if (!bEntryPresent[i])
			{
				Add += ProjMemGitignoreEntries[i];
				Add += Eol;
			}
		}

		// Without a new header line nothing ends an unterminated last line, so the first added entry would join it.
		if (!Add.IsEmpty() && bHeaderPresent && !Existing.IsEmpty() && !Existing.EndsWith(TEXT("\n"), ESearchCase::CaseSensitive))
		{
			Add = Eol + Add;
		}

		return Existing + Add;
	}

	bool EnsureProjectMemoryFiles(const FString& ProjectRoot, const FProjectFacts& Facts, FString& OutError)
	{
		OutError.Reset();

		// Checked before any write: the engine's file writer would create a missing directory tree.
		if (ProjectRoot.IsEmpty() || !IFileManager::Get().DirectoryExists(*ProjectRoot))
		{
			OutError = TEXT("Project root not found: ") + ProjectRoot;
			return false;
		}

		const auto AgentsTransform = [&Facts](const FString& Existing)
		{
			return Existing.IsEmpty() ? BuildAgentsSeed(Facts) : UpgradeAgentsFile(Existing);
		};
		const auto IncludeTransform = [](const FString& Existing)
		{
			return EnsureIncludeLine(Existing, ProjectMemoryIncludeHeader());
		};

		TArray<FString> Messages;
		ProjMemEnsureFile(ProjectRoot, ProjMemAgentsFileName, AgentsTransform, Messages);
		ProjMemEnsureFile(ProjectRoot, TEXT("CLAUDE.md"), IncludeTransform, Messages);
		ProjMemEnsureFile(ProjectRoot, TEXT("GEMINI.md"), IncludeTransform, Messages);
		ProjMemEnsureFile(ProjectRoot, TEXT(".gitignore"), &MergeGitignoreBlock, Messages);

		OutError = FString::Join(Messages, TEXT("; "));
		return OutError.IsEmpty();
	}
}
