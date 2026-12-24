#include "Setup/SetupList.h"

namespace AgenUnLink
{
	FString PickAi(const FString& Current, TFunctionRef<bool(EProgram)> Has)
	{
		FString First;
		for (const EProgram Program : AiPrograms())
		{
			if (!Has(Program))
			{
				continue;
			}
			const FString Id = ProviderIdOf(Program);
			if (Id.Equals(Current, ESearchCase::CaseSensitive))
			{
				return Id;
			}
			if (First.IsEmpty())
			{
				First = Id;
			}
		}
		return First.IsEmpty() ? Current : First;
	}

	FString InstallTooltip(EProgram Program, const FRecipe& Recipe)
	{
		FString Text = FString::Printf(TEXT("Installs %s from %s. About %s to download. Windows won't ask for permission."), *Recipe.Name, *Recipe.Publisher, *Recipe.Size);
		switch (Program)
		{
		case EProgram::Claude: return Text + TEXT(" AgenUnLink also adds Claude's folder to your PATH, so terminals can find it.");
		case EProgram::Node: return Text + TEXT(" AgenUnLink keeps its own copy, shared by all your Unreal projects.");
		case EProgram::GitHub: return Text + TEXT(" Uses the Windows Package Manager (winget).");
		default: return Text;
		}
	}

	FString FailureReason(const FString& Log)
	{
		TArray<FString> Lines;
		Log.ParseIntoArrayLines(Lines);
		const FString Mark = TEXT("Failed: ");
		FString Last;
		for (int32 Index = Lines.Num() - 1; Index >= 0; --Index)
		{
			const FString Line = Lines[Index].TrimStartAndEnd();
			if (Lines[Index].StartsWith(Mark, ESearchCase::CaseSensitive))
			{
				return Line.RightChop(Mark.Len()).TrimStart();
			}
			if (Last.IsEmpty())
			{
				Last = Line;
			}
		}
		return Last;
	}

	FString LogTail(const FString& Log, int32 MaxLines)
	{
		TArray<FString> Lines;
		Log.ParseIntoArrayLines(Lines, false);
		while (Lines.Num() > 0 && Lines.Last().IsEmpty())
		{
			Lines.Pop();
		}
		if (Lines.Num() > MaxLines)
		{
			Lines.RemoveAt(0, Lines.Num() - MaxLines);
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	FSetupRow DescribeSetupRow(const FSetupRowInputs& Inputs)
	{
		FSetupRow Row;
		const bool bFound = Inputs.Found.Get(false);
		if (Inputs.State == EInstallState::Running)
		{
			Row.bDetails = true;
			if (Inputs.bStopping)
			{
				Row.Status = TEXT("Stopping...");
				Row.Reason = Inputs.StopProblem;
				return Row;
			}
			const int32 Seconds = FMath::Max(0, int32(Inputs.Running.GetTotalSeconds()));
			Row.Status = FString::Printf(TEXT("%s... %d:%02d"), Inputs.bUpdate ? TEXT("Updating") : TEXT("Installing"), Seconds / 60, Seconds % 60);
			Row.bStop = true;
			return Row;
		}
		// The old version is still there after a failed update.
		if (Inputs.bUpdate && bFound && (Inputs.State == EInstallState::Failed || !Inputs.StartProblem.IsEmpty()))
		{
			Row.Status = TEXT("Didn't update");
			Row.Tone = ESetupTone::Bad;
			Row.InstallLabel = TEXT("Try again");
			Row.bUpdate = true;
			Row.bDetails = Inputs.StartProblem.IsEmpty();
			Row.Reason = Inputs.StartProblem.IsEmpty() ? FailureReason(Inputs.Log) : Inputs.StartProblem;
			return Row;
		}
		if (!Inputs.StartProblem.IsEmpty() && !bFound)
		{
			Row.Status = TEXT("Didn't install");
			Row.Tone = ESetupTone::Bad;
			Row.InstallLabel = TEXT("Try again");
			Row.bDownloadPage = true;
			Row.Reason = Inputs.StartProblem;
			return Row;
		}
		// A run that ended well but whose program is not there failed as well.
		if ((Inputs.State == EInstallState::Failed && !bFound) || (Inputs.State == EInstallState::Done && Inputs.Found.IsSet() && !bFound))
		{
			Row.Status = TEXT("Didn't install");
			Row.Tone = ESetupTone::Bad;
			Row.InstallLabel = TEXT("Try again");
			Row.bDetails = true;
			Row.bDownloadPage = true;
			Row.Reason = FailureReason(Inputs.Log);
			return Row;
		}
		if (!Inputs.Found.IsSet())
		{
			Row.Status = TEXT("Looking...");
		}
		else if (bFound)
		{
			Row.Status = TEXT("Installed");
			Row.Tone = ESetupTone::Good;
			if (!Inputs.Newer.IsEmpty())
			{
				Row.Hint = FString::Printf(TEXT("Update available: version %s."), *Inputs.Newer);
				Row.bUpdate = Inputs.UpdateCommand.IsEmpty();
				Row.InstallLabel = Row.bUpdate ? FString(TEXT("Update")) : FString();
				if (!Row.bUpdate)
				{
					Row.Hint += TEXT(" To get it, run this in a terminal: ") + Inputs.UpdateCommand;
				}
			}
		}
		else
		{
			Row.InstallLabel = TEXT("Install");
		}
		return Row;
	}

	bool FSetupSnapshot::Has(EProgram Program) const
	{
		const FSetupRowInputs* Row = Programs.Find(Program);
		return Row != nullptr && Row->Found.Get(false);
	}

	bool FSetupSnapshot::IsReady() const
	{
		return bHelpers && Has(EProgram::Node) && AiPrograms().ContainsByPredicate([this](EProgram Ai) { return Has(Ai); });
	}
}
