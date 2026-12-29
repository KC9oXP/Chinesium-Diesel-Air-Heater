# Builds and tests Heater Control, then makes the Windows installer and portable zip
# in the releases folder. Works in Windows PowerShell 5.1 and PowerShell 7.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\packaging\windows\build-packages.ps1
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = Join-Path $root 'build\windows'
$stage = Join-Path $root 'build\stage'
$releases = Join-Path $root 'releases'

function Invoke-Tool([string]$Path, [string[]]$Arguments) {
    & $Path @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Path failed with exit code $LASTEXITCODE." }
}

function Find-Tool([string]$Name, [string[]]$Candidates, [string]$Help) {
    $command = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }
    foreach ($candidate in $Candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) { return $candidate }
    }
    throw "$Name was not found. $Help"
}

$vsHelp = 'Install Visual Studio 2022 or later, or its Build Tools, with "Desktop development with C++".'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) { throw "Visual Studio was not found. $vsHelp" }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "The Visual Studio C++ tools were not found. $vsHelp" }

# Visual Studio's own CMake comes first, because it always knows that Visual Studio.
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $cmake)) { $cmake = Find-Tool 'cmake.exe' @() $vsHelp }
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
$iscc = Find-Tool 'ISCC.exe' @(
    (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'),
    (Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe'),
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe')
) 'Install it with: winget install --id JRSoftware.InnoSetup --exact --source winget'

$match = Select-String -LiteralPath (Join-Path $root 'CMakeLists.txt') -Pattern '^project\(HeaterControl VERSION (\d+\.\d+\.\d+)'
if (-not $match) { throw 'No version was found in CMakeLists.txt.' }
$version = $match.Matches[0].Groups[1].Value
Write-Host "Building Heater Control $version"

foreach ($folder in $build, $stage) {
    if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
}
New-Item -ItemType Directory -Force -Path $stage, $releases | Out-Null

Invoke-Tool $cmake @('-S', $root, '-B', $build, '-A', 'x64')
Invoke-Tool $cmake @('--build', $build, '--config', 'Release', '--parallel')
Invoke-Tool $ctest @('--test-dir', $build, '-C', 'Release', '--output-on-failure', '--no-tests=error')

Copy-Item -LiteralPath (Join-Path $build 'Release\HeaterControl.exe') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'THIRD-PARTY-NOTICES.txt') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stage 'LICENSE.txt')

$zip = Join-Path $releases "HeaterControl-$version-windows-portable.zip"
$setup = Join-Path $releases "HeaterControl-$version-windows-setup.exe"
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -Force
Invoke-Tool $iscc @('/Qp', "/DAppVersion=$version", "/DSourceDir=$stage", "/DOutputDir=$releases",
    (Join-Path $PSScriptRoot 'HeaterControl.iss'))

$sums = foreach ($file in $setup, $zip) {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower(), (Split-Path $file -Leaf)
}
[IO.File]::WriteAllText((Join-Path $releases 'SHA256SUMS.txt'), ($sums -join "`n") + "`n")

Write-Host "`nPackages are in $releases"
Get-Item -LiteralPath $setup, $zip | Format-Table Name, Length -AutoSize
