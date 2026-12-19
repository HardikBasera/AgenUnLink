#include "Cli/Prerequisites.h"

namespace AgenUnLink
{
	namespace
	{
		// The fixed texts below spell the minimum version out.
		static_assert(MinNodeMajorVersion == 20, "Update the Node.js texts in this file when MinNodeMajorVersion changes.");

		const TCHAR* const PrereqNodeMissingMessage = TEXT("Node.js was not found. AgenUnLink needs Node.js 20 or newer to run the terminal host and the MCP server.");
		const TCHAR* const PrereqNodeUnreadableMessage = TEXT("The Node.js version could not be read. AgenUnLink needs Node.js 20 or newer.");
		const TCHAR* const PrereqNodeFixHint = TEXT("Install Node.js 20 or newer from https://nodejs.org, then restart the editor.");

		const TCHAR* const PrereqPtyEntryMissingMessage = TEXT("pty-host not found: Node\\pty-host\\index.js is missing from the AgenUnLink plugin folder.");
		const TCHAR* const PrereqPtyEntryMissingFixHint = TEXT("Restore the Node\\pty-host folder from the AgenUnLink plugin package, then run Install\\setup.cmd in the AgenUnLink plugin folder.");
		const TCHAR* const PrereqNodePtyMissingMessage = TEXT("pty-host is not installed: the node-pty package is missing.");
		const TCHAR* const PrereqNodePtyMissingFixHint = TEXT("Run Install\\setup.cmd in the AgenUnLink plugin folder (installs node-pty), then start the session again.");

		const TCHAR* const PrereqMcpNotBuiltMessage = TEXT("Unreal tools NOT loaded: the MCP server build (Node\\mcp-server\\build\\index.js) was not found. Without it the CLI has no agen_* tools and cannot see or edit the editor.");
		const TCHAR* const PrereqMcpNotBuiltFixHint = TEXT("Run Install\\setup.cmd in the AgenUnLink plugin folder (or npm install and npm run build in Node\\mcp-server), or set the MCP server path in AgenUnLink \u25B8 Settings, then start the session again.");

		const TCHAR* const PrereqCliUnnamedMessage = TEXT("Could not find the selected CLI.");
		const TCHAR* const PrereqCliUnnamedFixHint = TEXT("Install the selected CLI, or set its path in AgenUnLink \u25B8 Settings, then start the session again.");

		/** Longest digit run accepted as a major version; a longer run is not a version. */
		constexpr int32 PrereqMaxMajorDigits = 4;

		/** The only characters skipped before, and accepted right after, the major version. */
		bool PrereqIsVersionWhitespace(TCHAR C)
		{
			return C == TEXT(' ') || C == TEXT('\t') || C == TEXT('\r') || C == TEXT('\n');
		}

		void PrereqAddIssue(TArray<FPrereqIssue>& Issues, const TCHAR* Id, FString Message, FString FixHint)
		{
			FPrereqIssue& Issue = Issues.AddDefaulted_GetRef();
			Issue.Id = Id;
			Issue.Message = MoveTemp(Message);
			Issue.FixHint = MoveTemp(FixHint);
		}
	}

	int32 ParseNodeMajorVersion(const FString& VersionOutput)
	{
		const int32 Len = VersionOutput.Len();
		int32 Pos = 0;

		while (Pos < Len && PrereqIsVersionWhitespace(VersionOutput[Pos]))
		{
			++Pos;
		}
		if (Pos < Len && (VersionOutput[Pos] == TEXT('v') || VersionOutput[Pos] == TEXT('V')))
		{
			++Pos;
		}

		// ASCII digits only: FChar::IsDigit also accepts other scripts' digits for wide characters.
		int32 Major = 0;
		int32 NumDigits = 0;
		while (Pos < Len && VersionOutput[Pos] >= TEXT('0') && VersionOutput[Pos] <= TEXT('9'))
		{
			if (++NumDigits > PrereqMaxMajorDigits)
			{
				return 0;
			}
			Major = Major * 10 + static_cast<int32>(VersionOutput[Pos] - TEXT('0'));
			++Pos;
		}
		if (NumDigits == 0)
		{
			return 0;
		}

		if (Pos < Len && VersionOutput[Pos] != TEXT('.') && !PrereqIsVersionWhitespace(VersionOutput[Pos]))
		{
			return 0;
		}
		return Major;
	}

	TArray<FPrereqIssue> CheckPrerequisites(const FPrereqInputs& Inputs)
	{
		TArray<FPrereqIssue> Issues;

		if (!Inputs.bNodeFound)
		{
			PrereqAddIssue(Issues, PrereqId::NodeMissing, PrereqNodeMissingMessage, PrereqNodeFixHint);
		}
		else
		{
			const int32 Major = ParseNodeMajorVersion(Inputs.NodeVersionOutput);
			if (Major < MinNodeMajorVersion)
			{
				// Major 0 means unreadable (or a 0.x release); the raw output never goes into the message.
				PrereqAddIssue(Issues, PrereqId::NodeTooOld,
					Major >= 1
						? FString::Printf(TEXT("Node.js %d is too old. AgenUnLink needs Node.js 20 or newer."), Major)
						: FString(PrereqNodeUnreadableMessage),
					PrereqNodeFixHint);
			}
		}

		if (!Inputs.bPtyHostEntryExists)
		{
			PrereqAddIssue(Issues, PrereqId::PtyHostNotInstalled, PrereqPtyEntryMissingMessage, PrereqPtyEntryMissingFixHint);
		}
		else if (!Inputs.bNodePtyInstalled)
		{
			PrereqAddIssue(Issues, PrereqId::PtyHostNotInstalled, PrereqNodePtyMissingMessage, PrereqNodePtyMissingFixHint);
		}

		if (!Inputs.bMcpServerBuilt)
		{
			PrereqAddIssue(Issues, PrereqId::McpNotBuilt, PrereqMcpNotBuiltMessage, PrereqMcpNotBuiltFixHint);
		}

		if (!Inputs.bCliFound)
		{
			// Name goes in as a %s argument, so '%' and braces inside it stay literal.
			const FString Name = Inputs.CliDisplayName.TrimStartAndEnd();
			const bool bHasProviderText = !Inputs.CliNotFoundMessage.TrimStartAndEnd().IsEmpty();

			FString Message;
			if (bHasProviderText)
			{
				Message = Inputs.CliNotFoundMessage;
			}
			else if (!Name.IsEmpty())
			{
				Message = FString::Printf(TEXT("Could not find the %s CLI."), *Name);
			}
			else
			{
				Message = PrereqCliUnnamedMessage;
			}

			PrereqAddIssue(Issues, PrereqId::CliNotFound, MoveTemp(Message),
				Name.IsEmpty()
					? FString(PrereqCliUnnamedFixHint)
					: FString::Printf(TEXT("Install the %s CLI, or set its path in AgenUnLink \u25B8 Settings, then start the session again."), *Name));
		}

		return Issues;
	}
}
