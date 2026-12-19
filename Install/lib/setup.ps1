<#
.SYNOPSIS
  Installs the two Node.js helpers of AgenUnLink inside the plugin folder: node-pty for the terminal, and the MCP server.
  Needs Node.js 20 or newer. Run it again at any time.
#>
param([switch]$Quiet)
$ErrorActionPreference = 'Stop'
$node = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'Node'

function Stop-Setup([string]$Message) { Write-Host "SETUP FAILED: $Message" -ForegroundColor Red; exit 1 }
function Invoke-Npm([string]$Folder, [string[]]$Arguments) {
    Write-Host "== $(Split-Path $Folder -Leaf): npm $($Arguments -join ' ')"
    Push-Location $Folder
    try { & npm.cmd @Arguments; if ($LASTEXITCODE -ne 0) { Stop-Setup "npm $($Arguments -join ' ') failed in $Folder" } }
    finally { Pop-Location }
}

if (-not (Get-Command node.exe -ErrorAction SilentlyContinue)) { Stop-Setup 'Node.js was not found. Install Node.js 20 or newer from https://nodejs.org, then run this again.' }
$version = (& node.exe --version)
if ($version -notmatch '^v(\d+)\.' -or [int]$Matches[1] -lt 20) { Stop-Setup "Node.js $version is too old. Install Node.js 20 or newer from https://nodejs.org." }
if (-not (Get-Command npm.cmd -ErrorAction SilentlyContinue)) { Stop-Setup 'npm was not found. It comes with Node.js: install Node.js again with npm selected.' }

Invoke-Npm (Join-Path $node 'pty-host') @('ci', '--no-audit', '--no-fund')
Invoke-Npm (Join-Path $node 'mcp-server') @('ci', '--no-audit', '--no-fund')
Invoke-Npm (Join-Path $node 'mcp-server') @('run', 'build')
if (-not (Test-Path (Join-Path $node 'mcp-server\build\index.js'))) { Stop-Setup 'the MCP server was not built' }
Write-Host 'AgenUnLink is set up. Start the session again in Window > AgenUnLink.' -ForegroundColor Green
exit 0
