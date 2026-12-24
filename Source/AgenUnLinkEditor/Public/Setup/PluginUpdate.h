#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "Process/ChildProcess.h"
#include <atomic>

namespace AgenUnLink
{
	/**
	 * Updates AgenUnLink itself. Its files are in use while the editor runs, so a newer version is downloaded now and put in
	 * place by a script that waits until the editor has ended. Game thread.
	 */
	class AGENUNLINKEDITOR_API FPluginUpdate
	{
	public:
		enum class EState : uint8 { Idle, Loading, Ready, Failed };

		struct FPlaces
		{
			FString PluginDir;     // the running plugin, with install.ps1
			FString Project;       // the .uproject file
			FString WorkDir;       // for the downloaded copy
			FString ProblemFile;   // where the script says why the last update failed
			FString Editor;        // the program to open the project with again
		};

		explicit FPluginUpdate(const FPlaces& InPlaces);
		~FPluginUpdate();
		UE_NONCOPYABLE(FPluginUpdate);

		static FPluginUpdate& Get();

		/** Only for a copy that came from the ZIP, in the folder where the installer puts it. A clone is its owner's to update. */
		bool CanUpdate() const;
		/** Starts the download. */
		void Begin();
		EState State();
		/** Why it failed, now or when the editor closed the last time. */
		const FString& Problem() const { return Reason; }

		/** Closes the editor, which asks about unsaved work, and opens the project again after the update. */
		void RestartEditor();
		/** Ends a download. When one is ready, starts the script that installs it after the process Pid. */
		void Shutdown(uint32 Pid);

	private:
		FChildProcessSpec Script(const FString& File, const TArray<FString>& Args) const;

		const FPlaces Places;
		FString Folder;       // the downloaded copy
		FString Reason;
		EState Now = EState::Idle;
		double RestartAsked = -1.0;
		std::atomic<bool> bQuit = false;
		TFuture<FString> Job;   // empty = it worked
	};
}
