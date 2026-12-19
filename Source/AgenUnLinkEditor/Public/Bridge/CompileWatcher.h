#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"

struct FAgenCompileMessage
{
	FString Type;      // Error or Warning
	FString Message;
	FString File;      // a source file, or the package path of a Blueprint
	int32 Line = 0;
};

/** Knows whether C++ is being compiled by Live Coding, and what the last compile and the Blueprint compiler complained about. Game thread. */
class AGENUNLINKEDITOR_API FAgenCompileWatcher
{
public:
	static FAgenCompileWatcher& Get();

	void Start();
	void Stop();

	/** Forgets the messages of the compile before. */
	void CompileStarted();
	/** Takes an error or warning out of a line the compiler, the linker or the header tool printed. Other lines are ignored. */
	void AddOutputLine(const FString& Line);
	/** The messages of the last C++ compile, without repeats. */
	const TArray<FAgenCompileMessage>& Messages() const { return Found; }

	/** Messages(), and an error for each loaded Blueprint that does not compile. */
	TArray<FAgenCompileMessage> AllMessages() const;

	static bool IsCompiling();

private:
	void Poll();

	TArray<FAgenCompileMessage> Found;
	FTSTicker::FDelegateHandle TickHandle;
	bool bWasCompiling = false;
	FDateTime StartedAt;
};
