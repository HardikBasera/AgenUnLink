<#
  Installs AgenUnLink into an Unreal project. It runs in three ways:
    irm https://raw.githubusercontent.com/HardikBasera/AgenUnLink/main/install.ps1 | iex
    "Install AgenUnLink.cmd" in the unpacked ZIP
    the update button of the plugin
  Takes the plugin from the folder beside this file. When there is none, it downloads the newest release from GitHub.
  Exit codes: 0 = done, 1 = failed, 2 = cancelled.
#>
param(
    [string]$Project = '',      # a .uproject file: no questions
    [string]$Into = '',         # only download and unpack, into this new folder
    [int]$WaitFor = 0,          # install after this process, the editor, has ended
    [string]$Editor = '',       # and start this editor again with the project
    [string]$Engine = '',       # the Unreal version, such as 5.8. Otherwise the one that the project names
    [string]$EditorSettings = '',   # otherwise those of every Unreal version on this PC
    [string]$Release = 'https://api.github.com/repos/HardikBasera/AgenUnLink/releases/latest',
    [switch]$ListOnly
)

# A block of its own: with "| iex" the functions and settings would stay behind in the user's PowerShell, and "exit" would close it.
$agenUnLinkCode = & {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'   # Windows PowerShell downloads many times slower with its progress bar

    # The projects the Unreal project browser knows, the last opened one first.
    function Get-Projects {
        $files = if ($EditorSettings) { $EditorSettings } else { @(Get-Item -Path (Join-Path $env:LOCALAPPDATA 'UnrealEngine\5.*\Saved\Config\WindowsEditor\EditorSettings.ini') -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) }
        $found = New-Object System.Collections.Specialized.OrderedDictionary ([StringComparer]::OrdinalIgnoreCase)
        $lines = @(foreach ($ini in $files) { if (Test-Path -LiteralPath $ini) { [IO.File]::ReadAllLines($ini) } })
        $recent = foreach ($line in $lines) {
            if ($line -match '^\+?RecentlyOpenedProjectFiles=\(ProjectName="([^"]+)"(?:,LastOpenTime=([0-9.\-]+))?') {
                [pscustomobject]@{ File = $Matches[1]; Time = [string]$Matches[2] }
            }
        }
        foreach ($entry in @($recent | Where-Object { $_ } | Sort-Object Time -Descending)) {
            $file = $entry.File.Replace('/', '\')
            if ((Test-Path -LiteralPath $file -PathType Leaf) -and -not $found.Contains($file)) { $found.Add($file, $true) }
        }
        foreach ($line in $lines) {
            if ($line -notmatch '^\+?CreatedProjectPaths=(.+)$') { continue }
            $root = $Matches[1].Trim('"').Replace('/', '\')
            if (-not (Test-Path -LiteralPath $root -PathType Container)) { continue }
            foreach ($folder in @(Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue)) {
                foreach ($file in @(Get-ChildItem -LiteralPath $folder.FullName -Filter '*.uproject' -File -ErrorAction SilentlyContinue)) {
                    if (-not $found.Contains($file.FullName)) { $found.Add($file.FullName, $true) }
                }
            }
        }
        return @($found.Keys)
    }

    # The Unreal version of a project, such as 5.8. Empty when it can't be told.
    function Get-Engine([string]$file) {
        if ($Engine) { return $Engine }
        $id = if ([IO.File]::ReadAllText($file) -match '"EngineAssociation"\s*:\s*"([^"]+)"') { $Matches[1] } else { '' }
        if ($id -match '^\d+\.\d+') { return $Matches[0] }
        # An Unreal that somebody built from source has an id instead, and Windows knows its folder.
        $root = if ($id) { (Get-ItemProperty -Path 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue).$id }
        $about = if ($root) { Join-Path $root 'Engine\Build\Build.version' }
        if (-not $about -or -not (Test-Path -LiteralPath $about)) { return '' }
        $about = [IO.File]::ReadAllText($about) | ConvertFrom-Json
        return "$($about.MajorVersion).$($about.MinorVersion)"
    }

    # The Unreal version that a copy of the plugin was built for.
    function Get-PluginEngine([string]$folder) {
        $about = Join-Path $folder 'AgenUnLink.uplugin'
        if ((Test-Path -LiteralPath $about) -and [IO.File]::ReadAllText($about) -match '"EngineVersion"\s*:\s*"(\d+\.\d+)') { return $Matches[1] }
        return ''
    }

    # Unreal switches off a plugin of another version in the project's file. The new one would stay off.
    function Enable-Plugin([string]$file) {
        $text = [IO.File]::ReadAllText($file)
        $new = $text -replace '("Name"\s*:\s*"AgenUnLink"\s*,\s*"Enabled"\s*:\s*)false', '${1}true'
        if ($new -cne $text) { [IO.File]::WriteAllText($file, $new) }
    }

    function Test-ProjectOpen([string]$file) {
        $name = [IO.Path]::GetFileName($file)
        foreach ($editor in @(Get-CimInstance Win32_Process -Filter "Name LIKE 'UnrealEditor%'" -ErrorAction SilentlyContinue)) {
            $line = ([string]$editor.CommandLine).Replace('/', '\')
            if ($line.IndexOf($file, [StringComparison]::OrdinalIgnoreCase) -ge 0) { return $true }
            # Started with a path of another form, such as a relative one.
            if ($line -match ('(^|[\\" ])' + [regex]::Escape($name) + '($|[" ])') -and $line -notmatch '[A-Za-z]:\\[^"]*\.uproject') { return $true }
        }
        return $false
    }

    function Install-Plugin([string]$file, [string]$source) {
        $plugins = Join-Path (Split-Path -Parent $file) 'Plugins'
        $target = Join-Path $plugins 'AgenUnLink'
        if (Test-ProjectOpen $file) { throw 'This project is open in Unreal. Close it, then try again.' }
        $old = $null
        if (Test-Path -LiteralPath $target) {
            if ((Get-Item -LiteralPath $target -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "$target is a link to another folder. It was left alone." }
            # Out of Plugins: Unreal would find two plugins of the same name there.
            $old = Join-Path (Split-Path -Parent $file) ('Saved\AgenUnLink-old-' + [Guid]::NewGuid().ToString('N'))
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $old) | Out-Null
            # A rename, which happens whole or not at all. Move-Item may copy file by file instead.
            # After an editor has ended, its files can be held for another moment.
            for ($try = 1; ; $try++) {
                try { [IO.Directory]::Move($target, $old); break } catch {
                    if (-not $WaitFor -or $try -ge 20) { throw 'The plugin that is there now is in use. Close Unreal, then try again.' }
                    Start-Sleep -Milliseconds 500
                }
            }
        }
        try {
            New-Item -ItemType Directory -Force -Path $plugins | Out-Null
            Copy-Item -LiteralPath $source -Destination $target -Recurse -Force
            # Files from a downloaded ZIP are marked as coming from the internet.
            Get-ChildItem -LiteralPath $target -Recurse -File | Unblock-File
        } catch {
            if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
            if ($old) { [IO.Directory]::Move($old, $target) }
            throw
        }
        if ($old) { Remove-Item -LiteralPath $old -Recurse -Force -ErrorAction SilentlyContinue }
        return $target
    }

    # .NET instead of Expand-Archive and Get-FileHash: those are missing when PowerShell 7 started this Windows PowerShell.
    function Get-Release([string]$folder, [string]$engine) {
        if (-not $engine) { throw "It isn't clear which Unreal version this project uses. Open it in Unreal and use the line for the command box." }
        [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
        $headers = @{ 'User-Agent' = 'AgenUnLink' }
        try { $about = Invoke-RestMethod -UseBasicParsing -Uri $Release -Headers $headers } catch { throw "GitHub could not be asked for the newest version. $($_.Exception.Message)" }
        $asset = @($about.assets | Where-Object { $_.name -like "AgenUnLink-*-UE$engine.zip" })[0]
        if (-not $asset) { throw "The newest release has no file for Unreal Engine $engine yet." }
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
        $zip = Join-Path $folder 'download.zip'
        Write-Host "  Downloading AgenUnLink $($about.tag_name) from GitHub..."
        # Not Invoke-WebRequest: its -OutFile fails in folders with brackets in their names.
        $client = New-Object Net.WebClient
        $client.Headers.Add('User-Agent', 'AgenUnLink')
        try { $client.DownloadFile([string]$asset.browser_download_url, $zip) } catch { throw "The download did not work. $($_.Exception.GetBaseException().Message)" } finally { $client.Dispose() }
        $sha = [Security.Cryptography.SHA256]::Create()
        $stream = [IO.File]::OpenRead($zip)
        try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '') } finally { $stream.Dispose() }
        if ($asset.digest -ne "sha256:$hash") { throw 'The download is damaged: its checksum is not the one GitHub gives. Please try again.' }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zip, $folder)
        Remove-Item -LiteralPath $zip
        if (-not (Test-Path -LiteralPath (Join-Path $folder 'AgenUnLink\AgenUnLink.uplugin'))) { throw 'The downloaded file does not hold the plugin.' }
    }

    if ($ListOnly) { Get-Projects | ForEach-Object { Write-Host $_ }; return 0 }
    $ask = -not $Project -and -not $Into
    $temp = $null
    $problem = $null
    $code = 0
    try {
        if ($Into) {
            Get-Release $Into $Engine
            return 0
        }
        if ($ask) {
            Write-Host ''
            Write-Host '  AgenUnLink for Unreal Engine'
            Write-Host ''
            $projects = @(Get-Projects | Select-Object -First 20)
            if ($projects.Count -gt 0) { Write-Host '  Into which project?'; Write-Host '' }
            for ($i = 0; $i -lt $projects.Count; $i++) { Write-Host ('  {0,2}  {1}' -f ($i + 1), $projects[$i]) }
            Write-Host '   B  Browse for another project'
            Write-Host ''
            while (-not $Project) {
                $answer = (Read-Host '  Number, B, or Enter to cancel').Trim()
                if ($answer -eq '') { return 2 }
                $number = 0
                if ($answer -eq 'b') {
                    Add-Type -AssemblyName System.Windows.Forms
                    $dialog = New-Object System.Windows.Forms.OpenFileDialog
                    $dialog.Title = 'Choose your Unreal project'
                    $dialog.Filter = 'Unreal projects (*.uproject)|*.uproject'
                    if ($dialog.ShowDialog() -eq 'OK') { $Project = $dialog.FileName }
                } elseif ([int]::TryParse($answer, [ref]$number) -and $number -ge 1 -and $number -le $projects.Count) {
                    $Project = $projects[$number - 1]
                }
            }
        }
        if (-not $Project.EndsWith('.uproject', [StringComparison]::OrdinalIgnoreCase) -or -not (Test-Path -LiteralPath $Project -PathType Leaf)) { throw "This is not an Unreal project file: $Project" }
        $Project = (Get-Item -LiteralPath $Project).FullName
        if ($WaitFor) {
            # Nobody sees this run. The editor reads the reason when it starts again.
            $problem = Join-Path (Split-Path -Parent $Project) 'Saved\AgenUnLink\update-problem.txt'
            Wait-Process -Id $WaitFor -ErrorAction SilentlyContinue
        }
        # Before the download, so that nobody waits for nothing.
        if (Test-ProjectOpen $Project) { throw 'This project is open in Unreal. Close it, then try again.' }
        $source = if ($PSScriptRoot) { Join-Path $PSScriptRoot 'AgenUnLink' } else { '' }
        $wanted = Get-Engine $Project
        $beside = if ($source) { Get-PluginEngine $source }
        if (-not $source -or -not (Test-Path -LiteralPath (Join-Path $source 'AgenUnLink.uplugin')) -or ($wanted -and $beside -and $beside -ne $wanted)) {
            $temp = Join-Path ([IO.Path]::GetTempPath()) ('AgenUnLink-' + [Guid]::NewGuid().ToString('N'))
            Get-Release $temp $wanted
            $source = Join-Path $temp 'AgenUnLink'
        }
        $target = Install-Plugin $Project $source
        Enable-Plugin $Project
        Write-Host ''
        Write-Host "  Installed: $target"
        Write-Host '  In Unreal, the AgenUnLink tab opens by itself the first time. Later: the AgenUnLink button in the toolbar.'
        if ($WaitFor) { Remove-Item -LiteralPath $PSScriptRoot -Recurse -Force -ErrorAction SilentlyContinue }
    } catch {
        $code = 1
        Write-Host ''
        Write-Host ('  Not installed: ' + $_.Exception.Message)
        if ($problem) {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $problem) | Out-Null
            [IO.File]::WriteAllText($problem, $_.Exception.Message)
        }
        # The window of a double-click would close before anybody has read it.
        if ($ask -and $PSCommandPath) { Read-Host '  Press Enter to close' | Out-Null }
    } finally {
        if ($temp -and (Test-Path -LiteralPath $temp)) { Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue }
    }
    if ($Editor) {
        Start-Process -FilePath $Editor -ArgumentList ('"' + $Project + '"')
    } elseif ($ask -and $code -eq 0 -and (Read-Host '  Open the project now? (Y/N)') -match '^\s*y') {
        Invoke-Item -LiteralPath $Project
    }
    return $code
}
if ($PSCommandPath) { exit $agenUnLinkCode }
