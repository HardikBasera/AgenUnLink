#include "Setup/Recipes.h"

namespace AgenUnLink
{
	namespace
	{
		// The zip for x64, also on ARM PCs: the terminal helper's native files are x64, like the editor.
		const TCHAR* const RecipesNodeSha256 = TEXT("879421a4c4fc4c77a55c8e12ac1e1dadb3c4d4a52292d89d86a853468ba97f53");

		FString RecipesNodeFolderName()
		{
			return FString::Printf(TEXT("node-v%s-win-x64"), PrivateNodeVersion);
		}

		/** Saves the maker's install script to a file in the run folder, then runs it. */
		FString RecipesOfficialScript(const TCHAR* Url, const TCHAR* FileName)
		{
			return FString(TEXT("$script = Join-Path $here ")) + QuotePowerShell(FileName) + TEXT("\n")
				+ TEXT("Save-Script ") + QuotePowerShell(Url) + TEXT(" $script\n")
				+ TEXT("Invoke-Script $script\n");
		}

		FRecipe RecipesDescribe(EProgram Program)
		{
			switch (Program)
			{
			case EProgram::Node:
				return { TEXT("Node.js"), TEXT("the Node.js project"), TEXT("41 MB"), TEXT("https://nodejs.org/en/download"), FString() };
			case EProgram::Claude:
				return { TEXT("Claude"), TEXT("Anthropic"), TEXT("315 MB"), TEXT("https://code.claude.com/docs/en/setup"), FString() };
			case EProgram::Codex:
				return { TEXT("ChatGPT (Codex)"), TEXT("OpenAI"), TEXT("202 MB"), TEXT("https://github.com/openai/codex"), FString() };
			case EProgram::Antigravity:
				return { TEXT("Gemini (Antigravity)"), TEXT("Google"), TEXT("300 MB"), TEXT("https://antigravity.google/cli"), FString() };
			default:
				return { TEXT("GitHub"), TEXT("GitHub"), TEXT("15 MB"), TEXT("https://cli.github.com"), FString() };
			}
		}

		const TCHAR* const RecipesFrameTop = TEXT(R"ps($ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$here = $PSScriptRoot
$log = Join-Path $here 'log.txt'
# A log line that can't be written, say while a virus scanner holds the file, must not fail the install.
function Write-Log([string]$text) {
    try { Add-Content -LiteralPath $log -Value $text -Encoding UTF8 }
    catch { Start-Sleep -Milliseconds 100; try { Add-Content -LiteralPath $log -Value $text -Encoding UTF8 } catch { } }
}
try { [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12 } catch { }
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { }

function Save-File([string]$url, [string]$file) {
    Write-Log ('Downloading ' + $url)
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $file
}

# Downloads an install script to a file. A web page in its place, such as a sign-in or error page, is not a script.
function Save-Script([string]$url, [string]$file) {
    Save-File $url $file
    $text = [IO.File]::ReadAllText($file)
    if ($text.TrimStart().StartsWith('<')) { throw ('The address gave a web page, not an install script: ' + $url) }
}

# Runs a program, logs what it prints, and fails when it ends with an error code. Its input is empty and closed:
# otherwise it reads this run's console, which nobody sees, and a question would wait for good.
function Invoke-Native([string]$exe, [string[]]$arguments) {
    $ErrorActionPreference = 'Continue'
    $null | & $exe @arguments 2>&1 | ForEach-Object { Write-Log ([string]$_) }
    if ($LASTEXITCODE -ne 0) { throw ('{0} ended with code {1}.' -f [IO.Path]::GetFileName($exe), $LASTEXITCODE) }
}

# Runs a downloaded script in its own PowerShell, so its exit or errors can't end this one early.
function Invoke-Script([string]$file) {
    $quoted = [Management.Automation.Language.CodeGeneration]::EscapeSingleQuotedStringContent($file)
    $command = "`$ProgressPreference = 'SilentlyContinue'; & '" + $quoted + "'; exit `$LASTEXITCODE"
    Invoke-Native (Join-Path $PSHOME 'powershell.exe') @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-Command', $command)
}

$code = 1
try {
    & {
)ps");

		const TCHAR* const RecipesFrameBottom = TEXT(R"ps(
    } *>&1 | ForEach-Object { Write-Log ([string]$_) }
    $code = 0
} catch {
    Write-Log ('Failed: ' + $_.Exception.Message)
}
Set-Content -LiteralPath (Join-Path $here 'exit.txt') -Value $code -Encoding ASCII
exit $code
)ps");

		const TCHAR* const RecipesNodeBody = TEXT(R"ps(
    Remove-Item -LiteralPath $zip -Force
    throw 'The Node.js download was damaged: its checksum is wrong. It was deleted. Please try again.'
}
$parent = Split-Path -Parent $target
New-Item -ItemType Directory -Force -Path $parent | Out-Null
$unpack = Join-Path $parent ('unpack-' + [Guid]::NewGuid().ToString('N'))
try {
    Write-Log 'Unpacking Node.js'
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $unpack)
    $unpacked = Join-Path $unpack $inner
    if (-not (Test-Path -LiteralPath (Join-Path $unpacked 'node.exe'))) { throw 'The Node.js download did not hold node.exe.' }
    # A folder without node.exe is a broken leftover; a working one returned above.
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    Move-Item -LiteralPath $unpacked -Destination $target
} finally {
    if (Test-Path -LiteralPath $unpack) { Remove-Item -LiteralPath $unpack -Recurse -Force }
    Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
}
Write-Log 'Node.js is ready.'
)ps");

		const TCHAR* const RecipesPathBody = TEXT(R"ps(
$wanted = $folder.Trim().TrimEnd('\').ToLowerInvariant()
$changed = $false
try {
    $current = [string]$key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    $kind = [Microsoft.Win32.RegistryValueKind]::ExpandString
    if ($key.GetValueNames() -contains 'Path') { $kind = $key.GetValueKind('Path') }
    $present = $false
    foreach ($entry in $current.Split(';')) {
        foreach ($form in @($entry, [Environment]::ExpandEnvironmentVariables($entry))) {
            if ($form.Trim().TrimEnd('\').ToLowerInvariant() -eq $wanted) { $present = $true }
        }
    }
    if ($present) {
        Write-Log 'The folder is already on your PATH.'
    } else {
        if ($current.Length -eq 0) { $new = $folder } elseif ($current.EndsWith(';')) { $new = $current + $folder } else { $new = $current + ';' + $folder }
        $key.SetValue('Path', $new, $kind)
        $changed = $true
        Write-Log 'Added the folder to your PATH.'
    }
} finally {
    $key.Close()
}
if ($changed) {
    try {
        Add-Type -Namespace AgenUnLinkSetup -Name Win32 -MemberDefinition '[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint msg, UIntPtr wParam, string lParam, uint flags, uint timeout, out UIntPtr result);'
        $result = [UIntPtr]::Zero
        [void][AgenUnLinkSetup.Win32]::SendMessageTimeout([IntPtr]0xffff, 0x1A, [UIntPtr]::Zero, 'Environment', 2, 5000, [ref]$result)
    } catch {
        Write-Log 'Could not tell Windows about the new PATH. If a new terminal can''t find the program, sign out of Windows and back in.'
    }
}
)ps");
	}

	TConstArrayView<EProgram> AllPrograms()
	{
		static const EProgram Programs[] = { EProgram::Node, EProgram::Claude, EProgram::Codex, EProgram::Antigravity, EProgram::GitHub };
		return Programs;
	}

	TConstArrayView<EProgram> AiPrograms()
	{
		static const EProgram Programs[] = { EProgram::Claude, EProgram::Codex, EProgram::Antigravity };
		return Programs;
	}

	const TCHAR* ProgramKey(EProgram Program)
	{
		switch (Program)
		{
		case EProgram::Node: return TEXT("Node");
		case EProgram::Claude: return TEXT("Claude");
		case EProgram::Codex: return TEXT("Codex");
		case EProgram::Antigravity: return TEXT("Antigravity");
		default: return TEXT("GitHub");
		}
	}

	FString ProviderIdOf(EProgram Program)
	{
		switch (Program)
		{
		case EProgram::Claude: return TEXT("claude");
		case EProgram::Codex: return TEXT("codex");
		case EProgram::Antigravity: return TEXT("antigravity");
		default: return FString();
		}
	}

	FString QuotePowerShell(const FString& Text)
	{
		FString Out = TEXT("'");
		for (const TCHAR C : Text)
		{
			Out.AppendChar(C);
			// PowerShell takes the curly single quotes as quote marks too.
			if (C == TEXT('\'') || (C >= 0x2018 && C <= 0x201B))
			{
				Out.AppendChar(C);
			}
		}
		Out.AppendChar(TEXT('\''));
		return Out;
	}

	FString NodeInstallScript(const FString& Url, const FString& Sha256, const FString& Root)
	{
		return FString(TEXT("$zip = Join-Path $here 'node.zip'\n"))
			+ TEXT("$target = ") + QuotePowerShell(Root + TEXT("\\node\\") + PrivateNodeVersion) + TEXT("\n")
			+ TEXT("$inner = ") + QuotePowerShell(RecipesNodeFolderName()) + TEXT("\n")
			+ TEXT("if (Test-Path -LiteralPath (Join-Path $target 'node.exe')) {\n")
			+ TEXT("    Write-Log 'This Node.js version is already installed.'\n")
			+ TEXT("    return\n")
			+ TEXT("}\n")
			+ TEXT("Save-File ") + QuotePowerShell(Url) + TEXT(" $zip\n")
			+ TEXT("if ((Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash -ne ") + QuotePowerShell(Sha256) + TEXT(") {")
			+ RecipesNodeBody;
	}

	FString AddToUserPathScript(const FString& Folder, const FString& EnvironmentKey)
	{
		return FString(TEXT("$folder = ")) + QuotePowerShell(Folder) + TEXT("\n")
			+ TEXT("$key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey(") + QuotePowerShell(EnvironmentKey) + TEXT(")")
			+ RecipesPathBody;
	}

	FString WrapRecipe(const FString& Script)
	{
		return FString(RecipesFrameTop) + Script + RecipesFrameBottom;
	}

	FRecipe InstallRecipe(EProgram Program, const FRecipeEnv& Env)
	{
		FRecipe Recipe = RecipesDescribe(Program);
		switch (Program)
		{
		case EProgram::Node:
			Recipe.Script = NodeInstallScript(FString::Printf(TEXT("https://nodejs.org/dist/v%s/%s.zip"), PrivateNodeVersion, *RecipesNodeFolderName()),
				RecipesNodeSha256, Env.Root);
			break;
		case EProgram::Claude:
			// Claude's installer doesn't put its folder on the PATH, so terminals couldn't find it.
			Recipe.Script = RecipesOfficialScript(TEXT("https://claude.ai/install.ps1"), TEXT("install-claude.ps1"))
				+ AddToUserPathScript(Env.UserProfile + TEXT("\\.local\\bin"), Env.EnvironmentKey);
			break;
		case EProgram::Codex:
			Recipe.Script = FString(TEXT("$env:CODEX_NON_INTERACTIVE = '1'\n")) + RecipesOfficialScript(TEXT("https://chatgpt.com/codex/install.ps1"), TEXT("install-codex.ps1"));
			break;
		case EProgram::Antigravity:
			Recipe.Script = RecipesOfficialScript(TEXT("https://antigravity.google/cli/install.ps1"), TEXT("install-antigravity.ps1"));
			break;
		case EProgram::GitHub:
			Recipe.Script = FString(TEXT("$winget = Get-Command winget.exe -ErrorAction SilentlyContinue | Select-Object -First 1\n"))
				+ TEXT("if (-not $winget) { throw ") + QuotePowerShell(FString(TEXT("Windows Package Manager (winget) isn't on this PC, so GitHub can't be installed from here. Download it from ")) + Recipe.Page) + TEXT(" }\n")
				+ TEXT("Invoke-Native $winget.Source @('install', '--id', 'GitHub.cli', '-e', '--scope', 'user', '--silent', ")
				+ TEXT("'--accept-package-agreements', '--accept-source-agreements', '--disable-interactivity')\n");
			break;
		}
		return Recipe;
	}

	namespace
	{
		const TCHAR* const RecipesNpmCodexUpdate = TEXT("npm install -g @openai/codex@latest");

		bool RecipesIsWinget(const FString& Exe)
		{
			return Exe.Contains(TEXT("\\Microsoft\\WinGet\\"));
		}

		bool RecipesIsNpm(const FString& Exe)
		{
			return Exe.Contains(TEXT("\\node_modules\\"));
		}

		/** An update fails while the program's file is in use. Only then, judged by what the run printed, the failure says what to close. */
		FString RecipesClosedFirst(const FString& Name, const FString& Script)
		{
			return TEXT("try {\n") + Script + TEXT("} catch {\n    $err = $_\n    $said = $err.Exception.Message\n")
				+ TEXT("    try { $said = [IO.File]::ReadAllText($log) + ' ' + $said } catch { }\n")
				+ TEXT("    if ($said -match 'being used by another process|EBUSY|resource busy or locked|ETXTBSY|text file busy') {\n")
				+ TEXT("        throw ($err.Exception.Message + ' ' + ") + QuotePowerShell(TEXT("If ") + Name + TEXT(" is open in another window or terminal, close it and try again.")) + TEXT(")\n")
				+ TEXT("    }\n    throw $err\n}\n");
		}
	}

	FRecipe UpdateRecipe(EProgram Program, const FString& ExePath, const FRecipeEnv& Env)
	{
		const FString Exe = ExePath.Replace(TEXT("/"), TEXT("\\"));
		if (Exe.IsEmpty() || Program == EProgram::Node)
		{
			return InstallRecipe(Program, Env);
		}
		FRecipe Recipe = RecipesDescribe(Program);
		if (Program == EProgram::GitHub || RecipesIsWinget(Exe))
		{
			return Recipe;
		}
		if (Program != EProgram::Codex)
		{
			Recipe.Script = RecipesClosedFirst(Recipe.Name, TEXT("Invoke-Native ") + QuotePowerShell(Exe) + TEXT(" @('update')\n"));
			return Recipe;
		}
		if (!RecipesIsNpm(Exe))
		{
			return InstallRecipe(Program, Env);
		}
		Recipe.Script = RecipesClosedFirst(Recipe.Name, FString(TEXT("$npm = Get-Command npm.cmd -ErrorAction SilentlyContinue | Select-Object -First 1\n"))
			+ TEXT("if (-not $npm) { throw ") + QuotePowerShell(TEXT("npm can't be found, so ") + Recipe.Name + TEXT(" can't be updated from here. Run this in a terminal: ") + RecipesNpmCodexUpdate) + TEXT(" }\n")
			+ TEXT("Invoke-Native $npm.Source @('install', '-g', '@openai/codex@latest')\n"));
		return Recipe;
	}

	FString ManualUpdateCommand(EProgram Program, const FString& ExePath)
	{
		const FString Exe = ExePath.Replace(TEXT("/"), TEXT("\\"));
		const bool bWinget = RecipesIsWinget(Exe);
		switch (Program)
		{
		case EProgram::Claude:
			return bWinget ? TEXT("winget upgrade --id Anthropic.ClaudeCode -e") : TEXT("claude update");
		case EProgram::Codex:
			return bWinget ? TEXT("winget upgrade --id OpenAI.Codex -e") : RecipesIsNpm(Exe) ? RecipesNpmCodexUpdate : TEXT("irm https://chatgpt.com/codex/install.ps1 | iex");
		case EProgram::Antigravity:
			return bWinget ? TEXT("winget upgrade --id Google.AntigravityCLI -e") : TEXT("agy update");
		case EProgram::GitHub:
			return TEXT("winget upgrade --id GitHub.cli -e");
		default:
			return FString();
		}
	}
}
