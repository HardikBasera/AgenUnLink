#include "GitHub/GitClient.h"
#include "Cli/CliLauncher.h"
#include "GitHub/GitCommands.h"
#include "GitHub/GitTemplates.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Process/ChildProcess.h"

namespace AgenUnLink
{
	namespace
	{
		FString GitClientText(const TArray<uint8>& Bytes)
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
			return FString::ConstructFromPtrSize(Text.Get(), Text.Length());
		}

		FGitRunResult GitClientDone(const FString& Text)
		{
			FGitRunResult Out;
			Out.bOk = true;
			Out.StdOut = Text;
			return Out;
		}

		FGitRunResult GitClientFailed(const FString& Text)
		{
			FGitRunResult Out;
			Out.ExitCode = -1;
			Out.StdErr = Text;
			return Out;
		}

		/** Adds to the end of a text file and leaves the rest as it is, whatever its encoding. */
		bool GitClientAppend(const FString& File, const FString& Text)
		{
			return FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
		}
	}

	FGitClient::FGitClient(const FString& InRoot)
		: Root(InRoot)
	{
		const FString Path = FString::Join(FreshPathDirs(), TEXT(";"));
		for (const FString& Candidate : GitExeCandidates(MakeArrayView(&Path, 1)))
		{
			// The last one is the bare name, for a clear error.
			GitExe = Candidate;
			if (FPaths::FileExists(Candidate))
			{
				break;
			}
		}
		GhExe = ResolveGitHubExe();
		if (GhExe.IsEmpty())
		{
			GhExe = TEXT("gh.exe");
		}
	}

	FGitRunResult FGitClient::Run(const FString& Exe, const TArray<FString>& Args, TArray<uint8>* OutRaw) const
	{
		if (Args.IsEmpty())
		{
			return GitClientFailed(TEXT("not run: a name or an address in it is not valid"));
		}
		if (bCancel)
		{
			return GitClientFailed(TEXT("cancelled"));
		}
		if (!FPaths::FileExists(Exe))
		{
			return FGitRunResult::StartFailed(TEXT("The program was not found."), Exe);
		}
		void* Pipes[2][2] = {};   // output, errors; each: read, write
		TArray<uint8> Bytes[2];
		FGitRunResult Out;
		if (FPlatformProcess::CreatePipe(Pipes[0][0], Pipes[0][1]) && FPlatformProcess::CreatePipe(Pipes[1][0], Pipes[1][1]))
		{
			FProcHandle Process = FPlatformProcess::CreateProc(*Exe, *BuildWindowsCommandLine(Args), false, true, true, nullptr, 0, *Root, Pipes[0][1], nullptr, Pipes[1][1]);
			if (Process.IsValid())
			{
				const auto Read = [&Pipes, &Bytes]
				{
					bool bAny = false;
					for (int32 Index = 0; Index < 2; ++Index)
					{
						TArray<uint8> Piece;
						while (FPlatformProcess::ReadPipeToArray(Pipes[Index][0], Piece) && !Piece.IsEmpty())
						{
							Bytes[Index].Append(Piece);
							Piece.Reset();
							bAny = true;
						}
					}
					return bAny;
				};
				while (FPlatformProcess::IsProcRunning(Process))
				{
					if (bCancel)
					{
						FPlatformProcess::TerminateProc(Process, true);
						break;
					}
					if (!Read())
					{
						FPlatformProcess::Sleep(0.005f);
					}
				}
				Read();
				Out.ExitCode = -1;
				FPlatformProcess::GetProcReturnCode(Process, &Out.ExitCode);
				Out.bOk = Out.ExitCode == 0 && !bCancel;
				Out.StdOut = GitClientText(Bytes[0]);
				Out.StdErr = bCancel ? FString(TEXT("cancelled")) : GitClientText(Bytes[1]);
				FPlatformProcess::CloseProc(Process);
			}
			else
			{
				Out = FGitRunResult::StartFailed(TEXT("Windows could not start it."), Exe);
			}
		}
		else
		{
			Out = FGitRunResult::StartFailed(TEXT("Windows gave no pipe."), Exe);
		}
		FPlatformProcess::ClosePipe(Pipes[0][0], Pipes[0][1]);
		FPlatformProcess::ClosePipe(Pipes[1][0], Pipes[1][1]);
		if (OutRaw != nullptr)
		{
			*OutRaw = MoveTemp(Bytes[0]);
		}
		return Out;
	}

	bool FGitClient::IsRepo() const
	{
		// In a second work tree and in a submodule it is a file.
		return FPaths::DirectoryExists(Root / TEXT(".git")) || FPaths::FileExists(Root / TEXT(".git"));
	}

	FGitRepoState FGitClient::RepoState() const
	{
		// Without one, git would answer for a repository around the project.
		return IsRepo() ? MakeGitRepoState(true, Git(GitArgs::CurrentBranch()), Git(GitArgs::RemoteGetUrl()), Git(GitArgs::RecentLog())) : FGitRepoState();
	}

	FGhAccountState FGitClient::AccountState() const
	{
		const FGitRunResult Version = Gh(GhArgs::Version());
		return Version.bOk ? MakeGhAccountState(Version, Gh(GhArgs::ApiUserLogin()), Gh(GhArgs::AuthStatus())) : FGhAccountState();
	}

	bool FGitClient::AddIgnoreRules(FString& OutError) const
	{
		const FString File = Root / TEXT(".gitignore");
		FString Existing;
		const bool bExists = FPaths::FileExists(File);
		if (bExists && !FFileHelper::LoadFileToString(Existing, *File))
		{
			OutError = TEXT("could not read .gitignore");
			return false;
		}
		const FGitignorePlan Plan = PlanGitignore(bExists, Existing);
		if (!Plan.Text.IsEmpty() && !GitClientAppend(File, Plan.Text))
		{
			OutError = TEXT("could not write .gitignore");
			return false;
		}
		return true;
	}

	FGitRunResult FGitClient::Init(const FString& Branch, bool bLfs)
	{
		const FString Name = Branch.IsEmpty() ? FString(GitDefaultBranch) : Branch;
		if (!IsValidBranchName(Name))
		{
			return GitClientFailed(FString::Printf(TEXT("'%s' is not a valid branch name"), *Name));
		}
		FGitRunResult Result = Git(GitArgs::Init(Name));
		if (!Result.bOk)
		{
			// Git before 2.28 does not know the branch option.
			Result = Git(GitArgs::InitLegacy());
			if (!Result.bOk)
			{
				return Result;
			}
			Git(GitArgs::SymbolicRefHead(Name));
		}
		// Before the first commit, or it would take gigabytes of generated files and assets in the wrong way.
		FString Error;
		if (!AddIgnoreRules(Error))
		{
			return GitClientFailed(Error);
		}
		if (bLfs)
		{
			Result = SetUpLfs();
			if (!Result.bOk)
			{
				return Result;
			}
		}
		Result = Commit(GitInitialCommitMessage);
		return Result.bOk ? GitClientDone(TEXT("Initialized git repository with an Unreal .gitignore.")) : Result;
	}

	FGitRunResult FGitClient::Commit(const FString& Message)
	{
		if (!IsRepo())
		{
			return GitClientFailed(TEXT("Not a git repository yet (use the GitHub tab to set it up)."));
		}
		FGitRunResult Result = Git(GitArgs::AddAll());
		if (!Result.bOk)
		{
			return Result;
		}
		Result = Git(GitArgs::Commit(Message));
		return !Result.bOk && LooksLikeNothingToCommit(Result) ? GitClientDone(TEXT("No changes to commit.")) : Result;
	}

	FGitRunResult FGitClient::SetRemote(const FString& Owner, const FString& Repo)
	{
		const FString Url = GitHubRemoteUrl(Owner, Repo);
		return Git(Git(GitArgs::RemoteGetUrl()).bOk ? GitArgs::RemoteSetUrl(Url) : GitArgs::RemoteAdd(Url));
	}

	EGitLinkOutcome FGitClient::Link(const FString& NameWithOwner, const FString& Branch, FString& OutMessage)
	{
		FString Owner, Repo;
		SplitNameWithOwner(NameWithOwner, Owner, Repo);
		const FString Name = Branch.IsEmpty() ? FString(GitDefaultBranch) : Branch;
		for (const FGitRunResult& Step : { SetRemote(Owner, Repo), Git(GitArgs::FetchOrigin()) })
		{
			if (!Step.bOk)
			{
				OutMessage = LinkOutcomeMessage(EGitLinkOutcome::Failed) + TEXT(" ") + Step.Message();
				return EGitLinkOutcome::Failed;
			}
		}
		const bool bLocal = Git(GitArgs::VerifyHead()).bOk;
		const bool bRemote = Git(GitArgs::VerifyRemoteBranch(Name)).bOk;
		const bool bBoth = bLocal && bRemote;
		const EGitLinkOutcome Outcome = ClassifyHistoryFromAncestry(bLocal, bRemote, bBoth && Git(GitArgs::RemoteIsAncestorOfHead(Name)).bOk, bBoth && Git(GitArgs::HeadIsAncestorOfRemote(Name)).bOk);
		OutMessage = LinkOutcomeMessage(Outcome);
		return Outcome;
	}

	FGitRunResult FGitClient::Push(const FString& Owner, const FString& Repo, const FString& Branch)
	{
		const FGitRunResult Remote = SetRemote(Owner, Repo);
		return Remote.bOk ? Git(GitArgs::Push(Branch.IsEmpty() ? FString(GitDefaultBranch) : Branch)) : Remote;
	}

	bool FGitClient::HasLfs() const
	{
		FString Version;
		return ParseLfsVersion(Git(GitArgs::LfsVersion()), Version);
	}

	bool FGitClient::UsesLfs() const
	{
		FString Text;
		return FFileHelper::LoadFileToString(Text, *(Root / TEXT(".gitattributes")), FFileHelper::EHashOptions::None, FILEREAD_Silent) && FLfsAttributes(Text).Covers(TEXT("Content/A.uasset"));
	}

	FGitRunResult FGitClient::SetUpLfs()
	{
		const FGitRunResult Result = Git(GitArgs::LfsInstallLocal());
		if (!Result.bOk)
		{
			return Result;
		}
		const FString File = Root / TEXT(".gitattributes");
		FString Existing;
		if (FPaths::FileExists(File) && !FFileHelper::LoadFileToString(Existing, *File))
		{
			return GitClientFailed(TEXT("could not read .gitattributes"));
		}
		const FString Added = MergeGitattributes(Existing).RightChop(Existing.Len());
		return Added.IsEmpty() || GitClientAppend(File, Added) ? GitClientDone(TEXT("Git LFS is set up. Commit to keep it; it takes the assets you add or change from now on.")) : GitClientFailed(TEXT("could not write .gitattributes"));
	}

	TArray<FLfsFileEntry> FGitClient::LargeFiles() const
	{
		TArray<uint8> Raw;
		Git(GitArgs::ListFiles(), &Raw);
		TArray<FLfsFileEntry> Files;
		for (const FString& Path : ParseNulSeparatedPaths(Raw))
		{
			Files.Add({ Path, IFileManager::Get().FileSize(*(Root / Path)) });
		}
		FString Attributes;
		FFileHelper::LoadFileToString(Attributes, *(Root / TEXT(".gitattributes")), FFileHelper::EHashOptions::None, FILEREAD_Silent);
		return FindLargeFilesNotInLfs(Files, Attributes);
	}

	FGitRunResult FGitClient::SignIn(TFunctionRef<void(const FString& Code, const FString& Url)> OnCode)
	{
		FChildProcessSpec Spec;
		Spec.Exe = GhExe;
		Spec.Args = GhArgs::AuthLoginWeb();
		Spec.WorkingDir = Root;
		FString Error;
		const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Spec, Error);
		if (!Process.IsValid())
		{
			return FGitRunResult::StartFailed(Error, GhExe);
		}
		FGhDeviceFlowParser Parser;
		bool bTold = false;
		TOptional<int32> Exit;
		// Waits for the browser, which can take minutes. The page comes in a line after the code.
		while (!Exit.IsSet() && !bCancel)
		{
			FString Line;
			while (Process->WaitForLine([](const FString&) { return true; }, 100, Line))
			{
				Parser.PushLine(Line);
			}
			if (Parser.HasCode() && !bTold)
			{
				bTold = true;
				OnCode(Parser.Code(), Parser.Url());
			}
			Exit = Process->WaitForExit(50);
		}
		if (bCancel)
		{
			Process->Kill();
			return GitClientFailed(TEXT("cancelled"));
		}
		return Exit.GetValue() == 0 ? GitClientDone(FString()) : GitClientFailed(Process->Output().TrimStartAndEnd());
	}
}
