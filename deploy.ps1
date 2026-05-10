# Build the webapp on Windows, compile the main C++ app in WSL, then deploy both to Bela over SSH.
# Usage: powershell -ExecutionPolicy Bypass -File .\deploy.ps1 [-BelaHost bela.local]

#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$BelaHost = 'bela.local'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RootDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$WebappDir = Join-Path $RootDir 'webapp\packages\webapp'
$BuildDir = Join-Path $RootDir 'build'
$AppName = 'bass_synth'
$AppPath = Join-Path $BuildDir $AppName
$RustServerName = 'bass_synth_ui'
$RustServerTarget = 'armv7-unknown-linux-gnueabihf'
$RustServerManifest = Join-Path $RootDir 'bass_synth_ui\\Cargo.toml'
$RustServerPath = Join-Path $RootDir "bass_synth_ui\\target\\$RustServerTarget\\release\\$RustServerName"
$StackStartScriptPath = Join-Path $RootDir 'tools\start_bass_synth_stack.sh'
$StackServicePath = Join-Path $RootDir 'tools\bass_synth_stack.service'
$WebappDistDir = Join-Path $WebappDir 'dist'
$RemoteRoot = '/root/bass_synth'
$RemoteWebappPath = "$RemoteRoot/webapp"
$RemoteStartScriptPath = "$RemoteRoot/start_bass_synth_stack.sh"
$RemoteServicePath = "/etc/systemd/system/bass_synth_stack.service"
$BelaUser = 'root'

function Assert-Command {
    param([string]$Name)

    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "error: required command '$Name' was not found in PATH"
    }
}

function Invoke-Native {
    param(
        [string]$FilePath,
        [string[]]$Arguments = @()
    )

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        $argumentText = if ($Arguments.Count -gt 0) { $Arguments -join ' ' } else { '' }
        throw "error: command failed: $FilePath $argumentText"
    }
}

function Get-NativeOutput {
    param(
        [string]$FilePath,
        [string[]]$Arguments = @()
    )

    $output = & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        $argumentText = if ($Arguments.Count -gt 0) { $Arguments -join ' ' } else { '' }
        throw "error: command failed: $FilePath $argumentText"
    }

    return ($output | Out-String).Trim()
}

function Convert-ToBashSingleQuoted {
    param([string]$Value)

    return $Value.Replace("'", ("'" + '"' + "'" + '"' + "'"))
}

function Test-WslBelaMount {
    & wsl.exe bash -lc '[ -d /mnt/bela/root/Bela ] && [ -d /mnt/bela/usr ]'
    return $LASTEXITCODE -eq 0
}

function Get-BelaDriveCandidates {
    Get-PSDrive -PSProvider FileSystem |
        Where-Object {
            (Test-Path (Join-Path $_.Root 'root\Bela') -PathType Container) -and
            (Test-Path (Join-Path $_.Root 'usr') -PathType Container)
        } |
        Sort-Object Name
}

function Ensure-BelaMount {
    Write-Host 'Checking Bela sysroot mount in WSL...'
    if (Test-WslBelaMount) {
        return
    }

    $candidates = @(Get-BelaDriveCandidates)
    if ($candidates.Count -eq 0) {
        throw 'error: Bela is not mounted at /mnt/bela and no Windows drive containing root\Bela was found.'
    }

    $checkedDrives = @()
    foreach ($candidate in $candidates) {
        $driveSpec = '{0}:' -f $candidate.Name
        $checkedDrives += $driveSpec
        Write-Host "Attempting to mount $driveSpec at /mnt/bela..."

        $mountCommand = @"
mkdir -p /mnt/bela
if mountpoint -q /mnt/bela; then
  umount /mnt/bela
fi
mount -t drvfs '$driveSpec' /mnt/bela
"@.Trim()

        try {
            Invoke-Native 'wsl.exe' @('-u', 'root', 'bash', '-lc', $mountCommand)
        } catch {
            Write-Warning $_.Exception.Message
            continue
        }

        if (Test-WslBelaMount) {
            return
        }
    }

    throw "error: Bela is not mounted at /mnt/bela and automatic mount failed. Checked Windows drives: $($checkedDrives -join ', ')"
}

function Get-WslPath {
    param([string]$WindowsPath)

    $resolvedPath = (Resolve-Path $WindowsPath).Path
    $escapedPath = Convert-ToBashSingleQuoted $resolvedPath
    return Get-NativeOutput 'wsl.exe' @('bash', '-lc', "wslpath -a '$escapedPath'")
}

function Build-App {
    param([string]$RootDirWsl)

    Ensure-BelaMount

    $escapedRootDirWsl = Convert-ToBashSingleQuoted $RootDirWsl
    $cachePath = Join-Path $BuildDir 'CMakeCache.txt'

    if (-not (Test-Path $cachePath -PathType Leaf)) {
        Write-Host "Configuring $AppName..."
        Invoke-Native 'wsl.exe' @(
            'bash',
            '-lc',
            "cd '$escapedRootDirWsl' && cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=cmake/bela-toolchain.cmake"
        )
    }

    Write-Host "Building $AppName..."
    Invoke-Native 'wsl.exe' @('bash', '-lc', "cd '$escapedRootDirWsl' && cmake --build build -j 4")

    if (-not (Test-Path $AppPath -PathType Leaf)) {
        throw "error: expected built binary at $AppPath"
    }
}

function Build-RustServer {
    param([string]$RootDirWsl)

    Ensure-BelaMount

    $escapedCrateDirWsl = Convert-ToBashSingleQuoted (Get-WslPath (Split-Path -Parent $RustServerManifest))
    $escapedTarget = Convert-ToBashSingleQuoted $RustServerTarget
    $rustBuildCommand = @"
set -euo pipefail
cd '$escapedCrateDirWsl'
command -v cargo >/dev/null || { echo 'error: cargo was not found in WSL PATH'; exit 1; }
command -v rustup >/dev/null || { echo 'error: rustup was not found in WSL PATH'; exit 1; }
installed_targets="`$(rustup target list --installed)"
case "`$installed_targets" in
  *"$escapedTarget"*) ;;
  *) echo 'error: rust target armv7-unknown-linux-gnueabihf is not installed in WSL'; exit 1 ;;
esac
[ -x /usr/local/linaro/arm-bela-linux-gnueabihf/bin/arm-linux-gnueabihf-gcc ] || {
  echo 'error: Bela ARM linker /usr/local/linaro/arm-bela-linux-gnueabihf/bin/arm-linux-gnueabihf-gcc was not found in WSL'
  exit 1
}
cargo build --release --target '$escapedTarget'
"@.Trim()

    Write-Host "Building $RustServerName..."
    Invoke-Native 'wsl.exe' @('bash', '-lc', $rustBuildCommand)

    if (-not (Test-Path $RustServerPath -PathType Leaf)) {
        throw "error: expected built Rust binary at $RustServerPath"
    }
}


function Build-Webapp {
    Write-Host 'Building webapp...'
    Push-Location $WebappDir
    try {
        Invoke-Native 'npx' @('pnpm', 'run', 'build')
    } finally {
        Pop-Location
    }

    if (-not (Test-Path $WebappDistDir -PathType Container)) {
        throw "error: expected webapp build output at $WebappDistDir"
    }
}

function Deploy-App {
    $appPathForScp = $AppPath.Replace('\\', '/')

    Write-Host "Deploying $AppName to ${BelaUser}@${BelaHost}:${RemoteRoot}/..."
    Invoke-Native 'ssh' @("$BelaUser@$BelaHost", "mkdir -p $RemoteRoot")
    Invoke-Native 'scp' @($appPathForScp, "${BelaUser}@${BelaHost}:${RemoteRoot}/${AppName}")
    Invoke-Native 'ssh' @("$BelaUser@$BelaHost", "chmod +x ${RemoteRoot}/${AppName}")
}

function Deploy-Webapp {
    $distSource = '{0}/.' -f $WebappDistDir.Replace('\\', '/')

    Write-Host "Deploying webapp to ${BelaUser}@${BelaHost}:${RemoteWebappPath}/..."
    Invoke-Native 'ssh' @("$BelaUser@$BelaHost", "rm -rf $RemoteWebappPath && mkdir -p $RemoteWebappPath")
    Invoke-Native 'scp' @('-r', $distSource, "${BelaUser}@${BelaHost}:${RemoteWebappPath}/")
}

function Deploy-RustServer {
    $rustServerPathForScp = $RustServerPath.Replace('\', '/')

    Write-Host "Deploying $RustServerName to ${BelaUser}@${BelaHost}:${RemoteRoot}/..."
    Invoke-Native 'ssh' @("$BelaUser@$BelaHost", "mkdir -p $RemoteRoot")
    Invoke-Native 'scp' @($rustServerPathForScp, "${BelaUser}@${BelaHost}:${RemoteRoot}/${RustServerName}")
    Invoke-Native 'ssh' @("$BelaUser@$BelaHost", "chmod +x ${RemoteRoot}/${RustServerName}")
}

function Deploy-StackRuntime {
    $startScriptPathForScp = $StackStartScriptPath.Replace('\', '/')
    $servicePathForScp = $StackServicePath.Replace('\', '/')

    Write-Host "Deploying startup script and systemd unit..."
    Invoke-Native 'scp' @($startScriptPathForScp, "${BelaUser}@${BelaHost}:${RemoteStartScriptPath}")
    Invoke-Native 'scp' @($servicePathForScp, "${BelaUser}@${BelaHost}:${RemoteServicePath}")
    Invoke-Native 'ssh' @(
        "$BelaUser@$BelaHost",
        "chmod +x $RemoteStartScriptPath && systemctl daemon-reload && systemctl enable bass_synth_stack.service"
    )
}


Assert-Command 'wsl.exe'
Assert-Command 'npx'
Assert-Command 'ssh'
Assert-Command 'scp'

$RootDirWsl = Get-WslPath $RootDir

Build-App -RootDirWsl $RootDirWsl
Build-RustServer -RootDirWsl $RootDirWsl
Build-Webapp
Deploy-App
Deploy-RustServer
Deploy-StackRuntime
Deploy-Webapp

Write-Host "Done. Deployed $AppName, $RustServerName, the startup stack, and the webapp to $BelaHost."
Write-Host "Webapp available at http://$BelaHost/"
