<# :
@echo off
setlocal
chcp 65001 >nul
set "HCR_SCRIPT_PATH=%~f0"
set "HCR_SCRIPT_DIR=%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "Invoke-Expression ([System.IO.File]::ReadAllText($env:HCR_SCRIPT_PATH, [System.Text.Encoding]::UTF8))"
set "HCR_EXIT=%ERRORLEVEL%"
echo.
pause
exit /b %HCR_EXIT%
#>

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host "  GTA VI - Hideout Cooldown Reset (Installer)" -ForegroundColor Cyan
Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host ""

$scriptDir = $env:HCR_SCRIPT_DIR.TrimEnd('\')
$sourceFile = Join-Path $scriptDir "scripts\hideout_cooldown_reset.luau"
if (-not (Test-Path -LiteralPath $sourceFile)) {
    Write-Host "[ERROR] File not found: $sourceFile" -ForegroundColor Red
    Write-Host "Please extract the entire ZIP archive before running Install.cmd." -ForegroundColor Yellow
    exit 1
}

function Test-GameFolder([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Path "plugins\vise-luau.asi")) -or
           (Test-Path -LiteralPath (Join-Path $Path "vise-bundle.json"))
}

function Find-GameFolder {
    # 1. Running GTA VI game process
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

    # 2. Common GTA VI / VISE install paths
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

    # 3. Top-level scan on fixed drives (C-G) for any folder containing VISE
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

# Verify VISE 0.9+ (plugins\vise-luau.asi)
$viseAsi = Join-Path $gameDir "plugins\vise-luau.asi"
if (-not (Test-Path -LiteralPath $viseAsi)) {
    Write-Host ""
    Write-Host "[ERROR] VISE 0.9+ (plugins\vise-luau.asi) was not found in: $gameDir" -ForegroundColor Red
    Write-Host "This mod requires VISE 0.9+ with the Luau runtime enabled." -ForegroundColor Yellow
    Write-Host "Please install VISE 0.9+ first (https://github.com/ragetools/vise), then run Install.cmd again." -ForegroundColor Yellow
    exit 1
}

$scriptsDir = Join-Path $gameDir "scripts"
if (-not (Test-Path -LiteralPath $scriptsDir)) {
    New-Item -ItemType Directory -Path $scriptsDir -Force | Out-Null
}

$destFile = Join-Path $scriptsDir "hideout_cooldown_reset.luau"
Copy-Item -LiteralPath $sourceFile -Destination $destFile -Force

Write-Host ""
Write-Host "[SUCCESS] Mod installed to: $destFile" -ForegroundColor Green
Write-Host "No existing game or mod files were modified." -ForegroundColor DarkGray
Write-Host ""
Write-Host "In-game usage:" -ForegroundColor Cyan
Write-Host "  - PageUp   : Inspect cooling-down / disbanded hideouts"
Write-Host "  - PageDown : Reset all disbanded hideouts"
Write-Host "  - Insert   : VISE Menu -> Extensions & Custom Menus -> Hideout Cooldown Reset"
Write-Host "               (Inspect / Reset Nearest Hideout / Reset All)"
Write-Host ""
Write-Host "Tip: After resetting, move roughly 1-3 km away and come back" -ForegroundColor Yellow
Write-Host "     so the gang respawns cleanly." -ForegroundColor Yellow
exit 0
