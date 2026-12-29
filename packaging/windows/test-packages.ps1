# Checks the packages in the releases folder: unzips or installs each one, starts the
# program in demo mode and uninstalls it. Meant for the build server, because it
# installs over, and then removes, any copy of Heater Control on this PC.
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$match = Select-String -LiteralPath (Join-Path $root 'CMakeLists.txt') -Pattern '^project\(HeaterControl VERSION (\d+\.\d+\.\d+)'
$version = $match.Matches[0].Groups[1].Value
$package = Join-Path $root "releases\HeaterControl-$version-windows"
$work = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid())

function Test-Program([string]$Folder) {
    foreach ($name in 'HeaterControl.exe', 'README.md', 'LICENSE.txt', 'THIRD-PARTY-NOTICES.txt') {
        if (-not (Test-Path -LiteralPath (Join-Path $Folder $name))) { throw "$name is missing from $Folder." }
    }
    $exe = Join-Path $Folder 'HeaterControl.exe'
    $found = (Get-Item -LiteralPath $exe).VersionInfo.ProductVersion
    if ($found -ne $version) { throw "Expected version $version, found $found." }

    $process = Start-Process -FilePath $exe -ArgumentList '--demo' -PassThru
    try {
        Start-Sleep -Seconds 8
        $process.Refresh()
        if ($process.HasExited) { throw "The program closed by itself with exit code $($process.ExitCode)." }
        if ($process.MainWindowTitle -ne 'Heater Control') { throw "Unexpected window: '$($process.MainWindowTitle)'." }
        if (-not $process.Responding) { throw 'The window is not responding.' }
    } finally {
        if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
    }
    Write-Host "OK: $exe ($found) starts and shows its window"
}

function Invoke-Silently([string]$Path, [string[]]$Arguments) {
    $process = Start-Process -FilePath $Path -ArgumentList $Arguments -PassThru -Wait
    if ($process.ExitCode -ne 0) { throw "$Path failed with exit code $($process.ExitCode)." }
}

Expand-Archive -LiteralPath "$package-portable.zip" -DestinationPath (Join-Path $work 'portable')
Test-Program (Join-Path $work 'portable')

$installed = Join-Path $work 'installed'
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'Heater Control.lnk'
Invoke-Silently "$package-setup.exe" @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CURRENTUSER', "/DIR=`"$installed`"")
if (-not (Test-Path -LiteralPath $shortcut)) { throw 'The Start menu shortcut is missing.' }
Test-Program $installed

Invoke-Silently (Join-Path $installed 'unins000.exe') @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART')
if (Test-Path -LiteralPath (Join-Path $installed 'HeaterControl.exe')) { throw 'Uninstalling left the program behind.' }
if (Test-Path -LiteralPath $shortcut) { throw 'Uninstalling left the shortcut behind.' }
Write-Host 'OK: uninstalled'
