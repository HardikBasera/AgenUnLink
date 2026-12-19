#include "Cli/CliProviders.h"

namespace AgenUnLink
{
	namespace
	{
		// Every fixed text of this unit lives here once; the functions below take them from the table.
		const TCHAR* const CliProvClaudeId = TEXT("claude");
		const TCHAR* const CliProvAntigravityId = TEXT("antigravity");
		const TCHAR* const CliProvCodexId = TEXT("codex");

		/** Longest session id CliResumeArgs passes on. */
		constexpr int32 CliProvMaxSessionIdLen = 128;

		TArray<FCliProviderInfo> CliProvBuildTable()
		{
			TArray<FCliProviderInfo> Table;
			Table.Reserve(3);

			FCliProviderInfo& Claude = Table.AddDefaulted_GetRef();
			Claude.Id = CliProvClaudeId;
			Claude.DisplayName = TEXT("Claude");
			Claude.SettingsHeading = TEXT("Claude CLI");
			Claude.ExeFileName = TEXT("claude.exe");
			Claude.AutoDetectHint = TEXT("Auto-detected from %USERPROFILE%\\.local\\bin / npm global / PATH. Set only if Claude isn't found.");
			Claude.ResumeHint = TEXT("Reopen it with \u201Cclaude --continue\u201D in the Terminal.");
			Claude.AccentColor = FColor(0xE0, 0x8A, 0x66);
			Claude.NotFoundMessage = TEXT("Could not find claude.exe. Install Claude Code (npm i -g @anthropic-ai/claude-code) or make sure it is on PATH.");

			FCliProviderInfo& Antigravity = Table.AddDefaulted_GetRef();
			Antigravity.Id = CliProvAntigravityId;
			Antigravity.DisplayName = TEXT("Antigravity");
			Antigravity.SettingsHeading = TEXT("Antigravity CLI (agy)");
			Antigravity.ExeFileName = TEXT("agy.exe");
			Antigravity.AutoDetectHint = TEXT("Auto-detected from %LOCALAPPDATA%\\agy. Set only if agy isn't found.");
			Antigravity.ResumeHint = TEXT("Reopen it with \u201Cagy --continue\u201D in the Terminal, or in the Antigravity app.");
			Antigravity.AccentColor = FColor(0x8B, 0x9C, 0xF6);
			Antigravity.NotFoundMessage = TEXT("Could not find the Antigravity CLI (agy.exe). Install it from https://antigravity.google/docs/cli-install, or set its path in AgenUnLink \u25B8 Settings \u25B8 Antigravity CLI.");

			FCliProviderInfo& Codex = Table.AddDefaulted_GetRef();
			Codex.Id = CliProvCodexId;
			Codex.DisplayName = TEXT("Codex");
			Codex.SettingsHeading = TEXT("Codex CLI");
			Codex.ExeFileName = TEXT("codex.exe");
			Codex.AutoDetectHint = TEXT("Auto-detected from OpenAI's installer folder (%LOCALAPPDATA%\\Programs\\OpenAI\\Codex\\bin) / npm global / PATH. Set only if Codex isn't found.");
			Codex.ResumeHint = TEXT("Reopen it with \u201Ccodex resume\u201D in the Terminal.");
			Codex.AccentColor = FColor(0x6E, 0xC1, 0x7C);
			Codex.NotFoundMessage = TEXT("Could not find codex.exe. Install the Codex CLI (npm i -g @openai/codex, or the Windows installer from https://developers.openai.com/codex/cli), or set its path in AgenUnLink \u25B8 Settings \u25B8 Codex CLI.");

			return Table;
		}

		bool CliProvIdIs(const FString& Id, const TCHAR* Expected)
		{
			return Id.Equals(Expected, ESearchCase::CaseSensitive);
		}

		/** Trimmed, and without one pair of surrounding double quotes. Separators are left as typed. */
		FString CliProvCleanOverride(const FString& S)
		{
			FString Out = S.TrimStartAndEnd();
			const int32 Len = Out.Len();
			if (Len >= 2 && Out[0] == TEXT('"') && Out[Len - 1] == TEXT('"'))
			{
				Out = Out.Mid(1, Len - 2).TrimStartAndEnd();
			}
			return Out;
		}

		/** CliProvCleanOverride, then backslash separators and no trailing separator. Empty = the directory is unusable. */
		FString CliProvCleanDir(const FString& S)
		{
			FString Out = CliProvCleanOverride(S);
			int32 Len = Out.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				if (Out[Index] == TEXT('/'))
				{
					Out[Index] = TEXT('\\');
				}
			}
			while (Len > 0 && Out[Len - 1] == TEXT('\\'))
			{
				--Len;
			}
			Out.LeftInline(Len);
			return Out;
		}

		void CliProvAddLiteral(TArray<FCliExeCandidate>& Out, FString Path)
		{
			FCliExeCandidate& Candidate = Out.AddDefaulted_GetRef();
			Candidate.Path = MoveTemp(Path);
		}

		void CliProvAddWildcard(TArray<FCliExeCandidate>& Out, FString Directory, FString Pattern)
		{
			FCliExeCandidate& Candidate = Out.AddDefaulted_GetRef();
			Candidate.Directory = MoveTemp(Directory);
			Candidate.Pattern = MoveTemp(Pattern);
		}

		/** <dir>\FileName for every usable PATH entry, in order. Duplicates are kept. */
		TArray<FString> CliProvPathFiles(const FCliEnv& Env, const FString& FileName)
		{
			TArray<FString> Files;
			for (const FString& Entry : Env.PathDirs)
			{
				const FString Dir = CliProvCleanDir(Entry);
				if (!Dir.IsEmpty())
				{
					Files.Add(Dir + TEXT("\\") + FileName);
				}
			}
			return Files;
		}

		bool CliProvIsAsciiAlnum(TCHAR C)
		{
			return (C >= TEXT('A') && C <= TEXT('Z'))
				|| (C >= TEXT('a') && C <= TEXT('z'))
				|| (C >= TEXT('0') && C <= TEXT('9'));
		}

		/** 1 to 128 of A-Z a-z 0-9 . _ - and the first a letter or digit: can never be read as an option or a path. */
		bool CliProvIsSafeSessionId(const FString& SessionId)
		{
			const int32 Len = SessionId.Len();
			if (Len < 1 || Len > CliProvMaxSessionIdLen || !CliProvIsAsciiAlnum(SessionId[0]))
			{
				return false;
			}
			for (int32 Index = 1; Index < Len; ++Index)
			{
				const TCHAR C = SessionId[Index];
				if (!CliProvIsAsciiAlnum(C) && C != TEXT('.') && C != TEXT('_') && C != TEXT('-'))
				{
					return false;
				}
			}
			return true;
		}
	}

	TConstArrayView<FCliProviderInfo> CliProviders()
	{
		static const TArray<FCliProviderInfo> Table = CliProvBuildTable();
		return Table;
	}

	const FCliProviderInfo* FindCliProvider(const FString& Id)
	{
		for (const FCliProviderInfo& Provider : CliProviders())
		{
			if (Provider.Id.Equals(Id, ESearchCase::CaseSensitive))
			{
				return &Provider;
			}
		}
		return nullptr;
	}

	const FCliProviderInfo& CliProviderOrDefault(const FString& Id)
	{
		const FCliProviderInfo* Provider = FindCliProvider(Id);
		return Provider != nullptr ? *Provider : CliProviders()[0];
	}

	TArray<FCliExeCandidate> CliExeCandidates(const FString& ProviderId, const FCliEnv& Env)
	{
		TArray<FCliExeCandidate> Candidates;
		const FCliProviderInfo* Provider = FindCliProvider(ProviderId);
		if (Provider == nullptr)
		{
			return Candidates;
		}
		const FString& Exe = Provider->ExeFileName;

		// The override is taken as typed: no check that it names this provider's executable.
		FString Override = CliProvCleanOverride(Env.Override);
		if (!Override.IsEmpty())
		{
			CliProvAddLiteral(Candidates, MoveTemp(Override));
		}

		// A candidate built from a missing base directory would be relative to the working directory: leave it out.
		const FString UserProfile = CliProvCleanDir(Env.UserProfile);
		const FString AppData = CliProvCleanDir(Env.AppData);
		const FString LocalAppData = CliProvCleanDir(Env.LocalAppData);
		const FString ProgramFiles = CliProvCleanDir(Env.ProgramFiles);
		const FString NpmModules = AppData.IsEmpty() ? FString() : AppData + TEXT("\\npm\\node_modules");

		if (CliProvIdIs(Provider->Id, CliProvClaudeId))
		{
			// The official installer's folder comes first: with both installed, it is the copy that updates itself.
			if (!UserProfile.IsEmpty())
			{
				CliProvAddLiteral(Candidates, UserProfile + TEXT("\\.local\\bin\\") + Exe);
			}
			if (!NpmModules.IsEmpty())
			{
				CliProvAddLiteral(Candidates, NpmModules + TEXT("\\@anthropic-ai\\claude-code\\bin\\") + Exe);
			}
		}
		else if (CliProvIdIs(Provider->Id, CliProvAntigravityId))
		{
			if (!LocalAppData.IsEmpty())
			{
				CliProvAddLiteral(Candidates, LocalAppData + TEXT("\\agy\\bin\\") + Exe);
			}
		}
		else if (CliProvIdIs(Provider->Id, CliProvCodexId))
		{
			if (!LocalAppData.IsEmpty())
			{
				CliProvAddLiteral(Candidates, LocalAppData + TEXT("\\Programs\\OpenAI\\Codex\\bin\\") + Exe);
			}
			if (!NpmModules.IsEmpty())
			{
				// The npm package keeps the real binary in a per-platform package, nested or hoisted.
				const FString Pattern = FString(TEXT("codex-win32-*\\vendor\\*\\bin\\")) + Exe;
				CliProvAddLiteral(Candidates, NpmModules + TEXT("\\@openai\\codex\\bin\\") + Exe);
				CliProvAddWildcard(Candidates, NpmModules + TEXT("\\@openai\\codex\\node_modules\\@openai"), Pattern);
				CliProvAddWildcard(Candidates, NpmModules + TEXT("\\@openai"), Pattern);
			}
			if (!LocalAppData.IsEmpty())
			{
				CliProvAddLiteral(Candidates, LocalAppData + TEXT("\\Programs\\codex\\") + Exe);
				CliProvAddLiteral(Candidates, LocalAppData + TEXT("\\codex\\bin\\") + Exe);
			}
			if (!ProgramFiles.IsEmpty())
			{
				CliProvAddLiteral(Candidates, ProgramFiles + TEXT("\\Codex\\") + Exe);
			}
		}

		for (FString& File : CliProvPathFiles(Env, Exe))
		{
			CliProvAddLiteral(Candidates, MoveTemp(File));
		}
		return Candidates;
	}

	TArray<FString> CodexShimCandidates(const FCliEnv& Env)
	{
		return CliProvPathFiles(Env, TEXT("codex.cmd"));
	}

	FString CodexShimFoundMessage(const FString& ShimPath)
	{
		return FString::Printf(
			TEXT("Found the npm shim at %s but not codex.exe itself. The real binary lives under @openai/codex-win32-x64/vendor/<triple>/bin \u2014 point AgenUnLink \u25B8 Settings \u25B8 Codex CLI at it."),
			*ShimPath);
	}

	TArray<FString> CliResumeArgs(const FString& ProviderId, const FString& SessionId)
	{
		TArray<FString> Args;
		if (CliProvIdIs(ProviderId, CliProvAntigravityId))
		{
			// agy reopens the most recent conversation; it takes no id.
			Args.Add(TEXT("--continue"));
			return Args;
		}

		const TCHAR* ResumeWord = nullptr;
		if (CliProvIdIs(ProviderId, CliProvClaudeId))
		{
			ResumeWord = TEXT("--resume");
		}
		else if (CliProvIdIs(ProviderId, CliProvCodexId))
		{
			ResumeWord = TEXT("resume");
		}

		// The id comes from a session file: it must never be able to become an option of the CLI.
		if (ResumeWord != nullptr && CliProvIsSafeSessionId(SessionId))
		{
			Args.Add(ResumeWord);
			Args.Add(SessionId);
		}
		return Args;
	}
}
