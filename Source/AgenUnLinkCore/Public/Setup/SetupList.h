#pragma once

#include "CoreMinimal.h"
#include "Setup/Recipes.h"

// What the setup list says. Pure: the caller has looked everything up.
namespace AgenUnLink
{
	enum class EInstallState : uint8 { Idle, Running, Done, Failed };

	/** The AI to start with: Current when it is installed, else the first installed one, else Current. */
	AGENUNLINKCORE_API FString PickAi(const FString& Current, TFunctionRef<bool(EProgram)> Has);

	/** What an Install button's tooltip says: what, from whom, how big, and whether Windows asks. */
	AGENUNLINKCORE_API FString InstallTooltip(EProgram Program, const FRecipe& Recipe);

	/** Why a run failed, in its own words: its last "Failed:" line, else its last line. */
	AGENUNLINKCORE_API FString FailureReason(const FString& Log);

	/** The last MaxLines lines of a log, without empty lines at its end. */
	AGENUNLINKCORE_API FString LogTail(const FString& Log, int32 MaxLines);

	struct FSetupRowInputs
	{
		EInstallState State = EInstallState::Idle;
		TOptional<bool> Found;      // unset = not looked up yet
		bool bStopping = false;     // the run was told to end and is still going
		FString StopProblem;
		FString StartProblem;       // why the run could not even be started
		FTimespan Running;          // since the run began
		bool bUpdate = false;       // the last run was an update
		FString Newer;              // the newest version, when a newer one is out
		FString UpdateCommand;      // what to type to get it, when AgenUnLink cannot do it
		FString Log;
	};

	enum class ESetupTone : uint8 { Plain, Good, Bad };

	/** The right side of one program's row. */
	struct FSetupRow
	{
		FString Status;
		ESetupTone Tone = ESetupTone::Plain;
		FString InstallLabel;        // empty = no such button
		bool bUpdate = false;        // that button updates
		FString Hint;                // below the row
		bool bStop = false;
		bool bDetails = false;
		bool bDownloadPage = false;
		FString Reason;              // below the row, what went wrong
	};

	AGENUNLINKCORE_API FSetupRow DescribeSetupRow(const FSetupRowInputs& Inputs);

	/** Everything the setup list shows, as it was at one moment. */
	struct AGENUNLINKCORE_API FSetupSnapshot
	{
		int32 Round = 0;                             // 0 = nothing has been looked up yet
		bool bHelpers = false;                       // the plugin's own helper files are complete
		TMap<EProgram, FSetupRowInputs> Programs;

		bool Has(EProgram Program) const;
		/** The helpers, Node.js and one AI are there. GitHub is optional. */
		bool IsReady() const;
	};
}
