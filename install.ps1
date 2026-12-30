# Windows installer for a checkout. Downloads missing LFS game data, then installs.
# From Command Prompt: powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1
$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$Installer = Join-Path $Root 'install.cmd'
$Package = Join-Path $Root 'game\game.kkh'

function Has-Package {
    return (Test-Path -LiteralPath $Package -PathType Leaf) -and ((Get-Item -LiteralPath $Package).Length -ge 1024)
}

if (-not (Test-Path -LiteralPath $Installer -PathType Leaf)) {
    throw 'This script must be run from a complete KKH Native checkout.'
}
if (-not (Has-Package)) {
    if (-not (Get-Command git.exe -ErrorAction SilentlyContinue) -or -not (Get-Command git-lfs.exe -ErrorAction SilentlyContinue)) {
        throw 'Install Git for Windows and Git LFS, then run this command again.'
    }
    Write-Host 'Downloading the game data (about 1 GB).'
    git -C $Root lfs pull --include=game/game.kkh
    if ($LASTEXITCODE -ne 0 -or -not (Has-Package)) {
        throw 'The game data did not finish downloading. Check your connection and run this command again.'
    }
}
& $Installer @args
exit $LASTEXITCODE
