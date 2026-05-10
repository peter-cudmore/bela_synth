# Deprecated wrapper for the Python deploy script.
# Usage: powershell -ExecutionPolicy Bypass -File .\deploy.ps1 [-BelaHost bela.local]

#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$BelaHost = 'bela.local'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RootDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$DeployScript = Join-Path $RootDir 'deploy.py'

if (-not (Test-Path $DeployScript -PathType Leaf)) {
    throw "error: expected Python deploy script at $DeployScript"
}

& uv run $DeployScript --bela-host $BelaHost
if ($LASTEXITCODE -ne 0) {
    throw "error: deploy.py failed with exit code $LASTEXITCODE"
}