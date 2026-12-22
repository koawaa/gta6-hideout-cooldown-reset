<# :
@echo off
setlocal
chcp 65001 >nul
set "HCR_SCRIPT_PATH=%~f0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "Invoke-Expression ([System.IO.File]::ReadAllText($env:HCR_SCRIPT_PATH, [System.Text.Encoding]::UTF8))"
set "HCR_EXIT=%ERRORLEVEL%"
echo.
pause
exit /b %HCR_EXIT%
#>

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host "  GTA VI - Hideout Cooldown Reset (Uninstaller)" -ForegroundColor Cyan
Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host ""

function Test-GameFolder([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Path "plugins\vise-luau.asi")) -or
           (Test-Path -LiteralPath (Join-Path $Path "vise-bundle.json"))
}

function Find-GameFolder {
    foreach ($procName in @('game_scarlett_master', 'GTAVI', 'GTA6')) {
        try {
            $procs = Get-Process -Name $procName -ErrorAction SilentlyContinue
            foreach ($p in $procs) {
                if ($p.Path) {
                    $dir = Split-Path -Parent $p.Path
                    if (Test-GameFolder $dir) { return $dir }
                    $parent = Split-Path -Parent $dir
                    if (Test-GameFolder $parent) { return $parent }
                }
            }
        } catch {}
    }

    $candidates = @(
        (Join-Path $env:ProgramFiles "Rockstar Games\Grand Theft Auto VI"),
        (Join-Path ${env:ProgramFiles(x86)} "Steam\steamapps\common\Grand Theft Auto VI"),
        (Join-Path $env:ProgramFiles "Epic Games\GTAVI"),
        "C:\Games\Grand Theft Auto VI",
        "D:\Games\Grand Theft Auto VI",
        "C:\Games\GTA VI",
        "D:\Games\GTA VI"
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-GameFolder $c)) { return $c }
    }

    foreach ($drive in @('C:\', 'D:\', 'E:\', 'F:\', 'G:\')) {
        if (-not (Test-Path -LiteralPath $drive)) { continue }
        try {
            $dirs = Get-ChildItem -LiteralPath $drive -Directory -ErrorAction SilentlyContinue
            foreach ($d in $dirs) {
                if (Test-GameFolder $d.FullName) { return $d.FullName }
            }
            $gamesDir = Join-Path $drive "Games"
            if (Test-Path -LiteralPath $gamesDir -PathType Container) {
                $gdirs = Get-ChildItem -LiteralPath $gamesDir -Directory -ErrorAction SilentlyContinue
                foreach ($gd in $gdirs) {
                    if (Test-GameFolder $gd.FullName) { return $gd.FullName }
                }
            }
        } catch {}
    }

    return $null
}

$gameDir = Find-GameFolder
if ($gameDir) {
    Write-Host "[OK] GTA VI / VISE game directory detected: $gameDir" -ForegroundColor Green
} else {
    Write-Host "[INFO] GTA VI / VISE game directory was not detected automatically." -ForegroundColor Yellow
    while ($true) {
        $inputPath = Read-Host "Enter the full path to your GTA VI game directory (where VISE is installed), or type Q to quit"
        if ($inputPath -match '^[qQ]$') { exit 0 }
        $inputPath = $inputPath.Trim().Trim('"')
        if (Test-Path -LiteralPath $inputPath -PathType Container) {
            $gameDir = $inputPath
            break
        }
        Write-Host "[ERROR] Folder does not exist: $inputPath" -ForegroundColor Red
    }
}

$modFile = Join-Path $gameDir "scripts\hideout_cooldown_reset.luau"
$dataFile = Join-Path $gameDir "scripts\.data\hideout_cooldown_reset.json"
$removedAny = $false

if (Test-Path -LiteralPath $modFile) {
    Remove-Item -LiteralPath $modFile -Force
    Write-Host "[OK] Removed: $modFile" -ForegroundColor Green
    $removedAny = $true
} else {
    Write-Host "[INFO] Script already absent: $modFile" -ForegroundColor Yellow
}

if (Test-Path -LiteralPath $dataFile) {
    Remove-Item -LiteralPath $dataFile -Force
    Write-Host "[OK] Removed: $dataFile" -ForegroundColor Green
    $removedAny = $true
}

if ($removedAny) {
    Write-Host ""
    Write-Host "[SUCCESS] Hideout Cooldown Reset has been uninstalled cleanly." -ForegroundColor Green
} else {
    Write-Host ""
    Write-Host "[INFO] No mod files were found in $gameDir." -ForegroundColor Yellow
}
exit 0
