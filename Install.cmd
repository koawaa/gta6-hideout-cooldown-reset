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
Write-Host "  GTA VI - Hideout Cooldown Reset v1.0.0 (Installateur)" -ForegroundColor Cyan
Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host ""

$scriptDir = $env:HCR_SCRIPT_DIR.TrimEnd('\')
$sourceFile = Join-Path $scriptDir "scripts\hideout_cooldown_reset.luau"
if (-not (Test-Path -LiteralPath $sourceFile)) {
    Write-Host "[ERREUR] Fichier introuvable : $sourceFile" -ForegroundColor Red
    Write-Host "Extrayez bien toute l'archive ZIP avant de lancer Install.cmd." -ForegroundColor Yellow
    exit 1
}

function Test-VodkaFolder([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Path "vise-bundle.json")) -or
           (Test-Path -LiteralPath (Join-Path $Path "plugins\vise-luau.asi")) -or
           (Test-Path -LiteralPath (Join-Path $Path "ViceHook.dll"))
}

function Find-VodkaFolder {
    # 1. Processus en cours (game_scarlett_master / vodka)
    foreach ($procName in @('game_scarlett_master', 'vodka', 'Vodka')) {
        try {
            $procs = Get-Process -Name $procName -ErrorAction SilentlyContinue
            foreach ($p in $procs) {
                if ($p.Path) {
                    $dir = Split-Path -Parent $p.Path
                    if (Test-VodkaFolder $dir) { return $dir }
                    $parent = Split-Path -Parent $dir
                    if (Test-VodkaFolder $parent) { return $parent }
                }
            }
        } catch {}
    }

    # 2. Chemins courants
    $candidates = @(
        "D:\VODKA",
        "C:\VODKA",
        "E:\VODKA",
        "F:\VODKA",
        "G:\VODKA",
        "D:\Games\VODKA",
        "C:\Games\VODKA",
        (Join-Path $env:ProgramFiles "VODKA"),
        (Join-Path $env:LOCALAPPDATA "VODKA"),
        (Join-Path $env:USERPROFILE "Desktop\VODKA")
    )
    foreach ($c in $candidates) {
        if (Test-VodkaFolder $c) { return $c }
    }

    # 3. Raccourcis Bureau / Menu Demarrer pointant vers Vodka
    $shortcutDirs = @(
        [Environment]::GetFolderPath('Desktop'),
        [Environment]::GetFolderPath('CommonDesktopDirectory'),
        [Environment]::GetFolderPath('StartMenu'),
        [Environment]::GetFolderPath('CommonStartMenu')
    )
    try {
        $wsh = New-Object -ComObject WScript.Shell
        foreach ($sd in $shortcutDirs) {
            if (-not $sd -or -not (Test-Path -LiteralPath $sd)) { continue }
            $lnks = Get-ChildItem -LiteralPath $sd -Filter "*vodka*.lnk" -Recurse -ErrorAction SilentlyContinue
            foreach ($lnk in $lnks) {
                try {
                    $target = $wsh.CreateShortcut($lnk.FullName).TargetPath
                    if ($target) {
                        $tdir = Split-Path -Parent $target
                        if (Test-VodkaFolder $tdir) { return $tdir }
                    }
                } catch {}
            }
        }
    } catch {}

    return $null
}

$vodkaDir = Find-VodkaFolder
if ($vodkaDir) {
    Write-Host "[OK] Dossier Vodka detecte automatiquement : $vodkaDir" -ForegroundColor Green
} else {
    Write-Host "[INFO] Dossier Vodka non detecte automatiquement." -ForegroundColor Yellow
    while ($true) {
        $inputPath = Read-Host "Collez le chemin complet de votre dossier Vodka (ex: D:\VODKA) ou tapez Q pour quitter"
        if ($inputPath -match '^[qQ]$') { exit 0 }
        $inputPath = $inputPath.Trim().Trim('"')
        if (Test-Path -LiteralPath $inputPath -PathType Container) {
            $vodkaDir = $inputPath
            break
        }
        Write-Host "[ERREUR] Ce dossier n'existe pas : $inputPath" -ForegroundColor Red
    }
}

# Verification de VISE (plugins\vise-luau.asi)
$viseAsi = Join-Path $vodkaDir "plugins\vise-luau.asi"
if (-not (Test-Path -LiteralPath $viseAsi)) {
    Write-Host ""
    Write-Host "[ERREUR] VISE 0.9+ (plugins\vise-luau.asi) est introuvable dans : $vodkaDir" -ForegroundColor Red
    Write-Host "Ce mod necessite VISE (Script Engine Luau pour GTA VI / Vodka)." -ForegroundColor Yellow
    Write-Host "Installez d'abord VISE 0.9+ (ex: https://github.com/ragetools/vise), puis relancez Install.cmd." -ForegroundColor Yellow
    exit 1
}

$scriptsDir = Join-Path $vodkaDir "scripts"
if (-not (Test-Path -LiteralPath $scriptsDir)) {
    New-Item -ItemType Directory -Path $scriptsDir -Force | Out-Null
}

$destFile = Join-Path $scriptsDir "hideout_cooldown_reset.luau"
Copy-Item -LiteralPath $sourceFile -Destination $destFile -Force

Write-Host ""
Write-Host "[SUCCES] Mod installe dans : $destFile" -ForegroundColor Green
Write-Host "Aucun fichier systeme / DLL / plugin existant n'a ete modifie." -ForegroundColor DarkGray
Write-Host ""
Write-Host "Utilisation en jeu :" -ForegroundColor Cyan
Write-Host "  - PageUp   : Inspecter les planques en cooldown / dissoutes"
Write-Host "  - PageDown : Reinitialiser toutes les planques dissoutes"
Write-Host "  - Insert   : Menu VISE -> Extensions & Custom Menus -> Hideout Cooldown Reset"
Write-Host "               (Inspect / Reset Nearest Hideout / Reset All)"
Write-Host ""
Write-Host "Astuce : Apres un reset, eloignez-vous de 1 a 3 km puis revenez" -ForegroundColor Yellow
Write-Host "         pour que le gang reapparaisse proprement." -ForegroundColor Yellow
exit 0
