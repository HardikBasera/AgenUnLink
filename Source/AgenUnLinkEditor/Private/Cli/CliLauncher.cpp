#include "Cli/CliLauncher.h"
#include "Cli/Prerequisites.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Process/ChildProcess.h"
#include "Setup/Recipes.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>

namespace AgenUnLink
{
	namespace
	{
		FString CliLauncherEnv(const TCHAR* Name)
		{
			return FPlatformMisc::GetEnvironmentVariable(Name);
		}

		/** A string value of the registry with its %VARIABLES% replaced; empty when it is not there. */
		FString CliLauncherRegistryString(HKEY Root, const TCHAR* Key, const TCHAR* Name)
		{
			DWORD Bytes = 0;
			if (::RegGetValueW(Root, Key, Name, RRF_RT_REG_SZ, nullptr, nullptr, &Bytes) != ERROR_SUCCESS || Bytes == 0)
			{
				return FString();
			}
			TArray<TCHAR> Buffer;
			Buffer.SetNumZeroed(int32(Bytes / sizeof(TCHAR)) + 1);
			if (::RegGetValueW(Root, Key, Name, RRF_RT_REG_SZ, nullptr, Buffer.GetData(), &Bytes) != ERROR_SUCCESS)
			{
				return FString();
			}
			return FString(Buffer.GetData());
		}

		/** Files below Dir whose path matches Segments[Index...], '*' standing for any characters of one segment. */
		FString CliLauncherFindWildcard(const FString& Dir, const TArray<FString>& Segments, int32 Index)
		{
			const FString Path = Dir / Segments[Index];
			const bool bLast = Index == Segments.Num() - 1;
			int32 Unused = 0;
			if (!Segments[Index].FindChar(TEXT('*'), Unused))
			{
				if (bLast)
				{
					return FPaths::FileExists(Path) ? Path : FString();
				}
				return CliLauncherFindWildcard(Path, Segments, Index + 1);
			}
			TArray<FString> Names;
			IFileManager::Get().FindFiles(Names, *Path, bLast, !bLast);
			Names.Sort();
			for (const FString& Name : Names)
			{
				const FString Found = bLast ? Dir / Name : CliLauncherFindWildcard(Dir / Name, Segments, Index + 1);
				if (!Found.IsEmpty())
				{
					return Found;
				}
			}
			return FString();
		}

		FString CliLauncherSessionsRoot()
		{
			return UserDataRoot() / TEXT("UnrealSessions");
		}

		/** Written next to Path and renamed into place, so that no reader sees half of it. */
		bool CliLauncherSave(const FString& Text, const FString& Path)
		{
			IFileManager& Files = IFileManager::Get();
			Files.MakeDirectory(*FPaths::GetPath(Path), true);
			const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
			if (FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && Files.Move(*Path, *Temp))
			{
				return true;
			}
			Files.Delete(*Temp, false, false, true);
			return false;
		}
	}

	TArray<FString> FreshPathDirs()
	{
		const FString Sources[] = {
			CliLauncherEnv(TEXT("PATH")),
			CliLauncherRegistryString(HKEY_CURRENT_USER, TEXT("Environment"), TEXT("Path")),
			CliLauncherRegistryString(HKEY_LOCAL_MACHINE, TEXT("SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"), TEXT("Path")),
		};
		TArray<FString> Dirs;
		TSet<FString> Seen;
		for (const FString& Source : Sources)
		{
			TArray<FString> Entries;
			Source.ParseIntoArray(Entries, TEXT(";"), true);
			for (FString& Entry : Entries)
			{
				Entry.TrimStartAndEndInline();
				FString Key = Entry.ToLower();
				while (Key.RemoveFromEnd(TEXT("\\")))
				{
				}
				bool bAlreadySeen = false;
				if (!Key.IsEmpty())
				{
					Seen.Add(Key, &bAlreadySeen);
					if (!bAlreadySeen)
					{
						Dirs.Add(Entry);
					}
				}
			}
		}
		return Dirs;
	}

	FCliEnv ReadCliEnv(const FString& PathOverride)
	{
		FCliEnv Env;
		Env.UserProfile = CliLauncherEnv(TEXT("USERPROFILE"));
		Env.AppData = CliLauncherEnv(TEXT("APPDATA"));
		Env.LocalAppData = CliLauncherEnv(TEXT("LOCALAPPDATA"));
		Env.ProgramFiles = CliLauncherEnv(TEXT("ProgramFiles"));
		Env.PathDirs = FreshPathDirs();
		Env.Override = PathOverride;
		return Env;
	}

	FString ResolveExecutable(TConstArrayView<FCliExeCandidate> Candidates)
	{
		for (const FCliExeCandidate& Candidate : Candidates)
		{
			if (!Candidate.IsWildcard())
			{
				if (FPaths::FileExists(Candidate.Path))
				{
					return Candidate.Path;
				}
				continue;
			}
			TArray<FString> Segments;
			Candidate.Pattern.ParseIntoArray(Segments, TEXT("\\"), true);
			const FString Found = Segments.Num() > 0 ? CliLauncherFindWildcard(Candidate.Directory, Segments, 0) : FString();
			if (!Found.IsEmpty())
			{
				return Found;
			}
		}
		return FString();
	}

	FString UserDataRoot()
	{
		FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("AgenUnLink")));
		FPaths::MakePlatformFilename(Root);
		return Root;
	}

	TArray<FString> NodeCandidates(const FString& Root)
	{
		TArray<FString> Dirs = { Root + TEXT("\\node\\") + PrivateNodeVersion };
		Dirs.Append(FreshPathDirs());
		const FString ProgramFiles = CliLauncherEnv(TEXT("ProgramFiles"));
		if (!ProgramFiles.IsEmpty())
		{
			Dirs.Add(ProgramFiles + TEXT("\\nodejs"));
		}
		TArray<FString> Found;
		for (const FString& Dir : Dirs)
		{
			FString Path = Dir.TrimQuotes() / TEXT("node.exe");
			FPaths::MakePlatformFilename(Path);
			if (FPaths::FileExists(Path))
			{
				Found.AddUnique(Path);
			}
		}
		return Found;
	}

	FString NodeVersionOf(const FString& Exe)
	{
		static FCriticalSection Lock;
		static TMap<FString, FString> VersionByFile;
		const FFileStatData Stat = IFileManager::Get().GetStatData(*Exe);
		const FString Key = FString::Printf(TEXT("%s|%lld|%lld"), *Exe, Stat.FileSize, Stat.ModificationTime.GetTicks());
		{
			FScopeLock Guard(&Lock);
			if (const FString* Known = VersionByFile.Find(Key))
			{
				return *Known;
			}
		}
		FChildProcessSpec Spec;
		Spec.Exe = Exe;
		Spec.Args = { TEXT("--version") };
		FString Error;
		const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Spec, Error);
		if (!Process.IsValid() || !Process->WaitForExit(10000).IsSet())
		{
			return FString();   // not kept: a slow first start must not decide for the whole session
		}
		const FString Version = Process->Output();
		FScopeLock Guard(&Lock);
		return VersionByFile.Add(Key, Version);
	}

	FNodeProgram PickNode(TConstArrayView<FString> Candidates, TFunctionRef<FString(const FString&)> VersionOf)
	{
		FNodeProgram First;
		for (const FString& Exe : Candidates)
		{
			const FNodeProgram Node = { Exe, VersionOf(Exe) };
			if (ParseNodeMajorVersion(Node.VersionOutput) >= MinNodeMajorVersion)
			{
				return Node;
			}
			if (First.Exe.IsEmpty())
			{
				First = Node;
			}
		}
		return First;
	}

	FNodeProgram FindNode()
	{
		return PickNode(NodeCandidates(UserDataRoot()), &NodeVersionOf);
	}

	FString ResolveNodeExe()
	{
		return FindNode().Exe;
	}

	FString ResolveGitHubExe()
	{
		TArray<FString> Dirs = FreshPathDirs();
		// Where its installer and winget put it, for when the PATH does not have it yet.
		Dirs.Add(CliLauncherEnv(TEXT("ProgramFiles")) + TEXT("\\GitHub CLI"));
		Dirs.Add(CliLauncherEnv(TEXT("LOCALAPPDATA")) + TEXT("\\Programs\\GitHub CLI"));
		Dirs.Add(CliLauncherEnv(TEXT("LOCALAPPDATA")) + TEXT("\\Microsoft\\WinGet\\Links"));
		for (const FString& Dir : Dirs)
		{
			FString Path = Dir.TrimQuotes() / TEXT("gh.exe");
			FPaths::MakePlatformFilename(Path);
			if (FPaths::FileExists(Path))
			{
				return Path;
			}
		}
		return FString();
	}

	FString ResolveCliExe(const FString& ProviderId, const FString& PathOverride, FString& OutError)
	{
		OutError.Reset();
		const FCliProviderInfo& Provider = CliProviderOrDefault(ProviderId);
		const FCliEnv Env = ReadCliEnv(PathOverride);
		const FString Found = ResolveExecutable(CliExeCandidates(Provider.Id, Env));
		if (!Found.IsEmpty())
		{
			return Found.Replace(TEXT("/"), TEXT("\\"));
		}
		OutError = Provider.NotFoundMessage;
		if (Provider.Id.Equals(TEXT("codex"), ESearchCase::CaseSensitive))
		{
			for (const FString& Shim : CodexShimCandidates(Env))
			{
				if (FPaths::FileExists(Shim))
				{
					OutError = CodexShimFoundMessage(Shim);
					break;
				}
			}
		}
		return FString();
	}

	bool CliHelpMentions(const FString& Exe, const FString& Needle)
	{
		static FCriticalSection Lock;
		static TMap<FString, FString> HelpByExe;
		FScopeLock Guard(&Lock);
		const FString* Help = HelpByExe.Find(Exe);
		if (Help == nullptr)
		{
			FChildProcessSpec Spec;
			Spec.Exe = Exe;
			Spec.Args = { TEXT("--help") };
			FString Error;
			const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Spec, Error);
			if (!Process.IsValid() || !Process->WaitForExit(10000).IsSet())
			{
				return false;   // not kept: a slow first start must not decide for the whole session
			}
			Help = &HelpByExe.Add(Exe, Process->Output());
		}
		return Help->Contains(Needle, ESearchCase::CaseSensitive);
	}

	FString SessionFilesDir()
	{
		const FString Dir = CliLauncherSessionsRoot() / LexToString(FPlatformProcess::GetCurrentProcessId());
		IFileManager::Get().MakeDirectory(*Dir, true);
		return Dir;
	}

	void DeleteSessionFiles()
	{
		const FString Root = CliLauncherSessionsRoot();
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(Root / TEXT("*")), false, true);
		for (const FString& Name : Names)
		{
			uint32 Pid = 0;
			if (!LexTryParseString(Pid, *Name))
			{
				continue;
			}
			if (Pid == FPlatformProcess::GetCurrentProcessId() || !FPlatformProcess::IsApplicationRunning(Pid))
			{
				IFileManager::Get().DeleteDirectory(*(Root / Name), false, true);
			}
		}
	}

	FString AntigravityConfigPath()
	{
		const FString Profile = CliLauncherEnv(TEXT("USERPROFILE"));
		return Profile.IsEmpty() ? FString() : Profile / TEXT(".gemini/config/mcp_config.json");
	}

	TArray<FString> WireCli(const FString& ProviderId, FMcpLaunchInfo Info, const FString& FilesDir,
		const FString& AntigravityConfig, bool bSupportsAppendSystemPrompt, FString& OutProblem, const FString& SystemPrompt)
	{
		OutProblem.Reset();
		if (Info.McpServerJs.IsEmpty())
		{
			OutProblem = TEXT("the MCP server was not found");
			return {};
		}
		Info.CliId = ProviderId;

		if (ProviderId.Equals(TEXT("claude"), ESearchCase::CaseSensitive))
		{
			const FString ConfigFile = FilesDir / ClaudeMcpConfigFileName(Info.ProjectRoot);
			if (!CliLauncherSave(BuildClaudeMcpConfigJson(Info), ConfigFile))
			{
				OutProblem = FString::Printf(TEXT("could not write %s"), *ConfigFile);
				return {};
			}
			return BuildClaudeArgs(ConfigFile, bSupportsAppendSystemPrompt, SystemPrompt);
		}

		if (ProviderId.Equals(TEXT("codex"), ESearchCase::CaseSensitive))
		{
			Info.TokenFile = FilesDir / TEXT("bridge-token");
			if (!CliLauncherSave(Info.Token, Info.TokenFile))
			{
				OutProblem = FString::Printf(TEXT("could not write %s"), *Info.TokenFile);
				return {};
			}
			return BuildCodexArgs(Info, SystemPrompt);
		}

		if (ProviderId.Equals(TEXT("antigravity"), ESearchCase::CaseSensitive))
		{
			FString Existing;
			if (AntigravityConfig.IsEmpty() || (FPaths::FileExists(AntigravityConfig) && !FFileHelper::LoadFileToString(Existing, *AntigravityConfig)))
			{
				OutProblem = FString::Printf(TEXT("could not read Antigravity's settings file %s"), *AntigravityConfig);
				return {};
			}
			bool bDiscarded = false;
			const FString Merged = MergeAntigravityMcpConfig(Existing, Info, &bDiscarded);
			if (bDiscarded)
			{
				// The user's own file: what cannot be read is not overwritten.
				OutProblem = FString::Printf(TEXT("Antigravity's settings file %s could not be read, so it was left unchanged; fix or delete it"), *AntigravityConfig);
			}
			else if (!CliLauncherSave(Merged, AntigravityConfig))
			{
				OutProblem = FString::Printf(TEXT("could not write %s"), *AntigravityConfig);
			}
			return {};
		}

		OutProblem = FString::Printf(TEXT("unknown CLI '%s'"), *ProviderId);
		return {};
	}
}

#include "Windows/HideWindowsPlatformTypes.h"
