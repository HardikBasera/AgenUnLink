#include "AgenUnLinkRuntimeGuard.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"

bool AgenUnLink::ShouldRunEditorServices()
{
	if (IsRunningCommandlet() || GIsBuildMachine)
	{
		return false;
	}
	return !FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("AgenUnLinkForceServices"));
}
