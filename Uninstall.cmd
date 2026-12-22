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
Write-Host "  GTA VI - Hideout Cooldown Reset v1.0.0 (Desinstallateur)" -ForegroundColor Cyan
Write-Host "==============================================================" -ForegroundColor Cyan
Write-Host ""

function Test-VodkaFolder([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Path "vise-bundle.json")) -or
           (Test-Path -LiteralPath (Join-Path $Path "plugins\vise-luau.asi")) -or
           (Test-Path -LiteralPath (Join-Path $Path "ViceHook.dll"))
}

function Find-VodkaFolder {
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
    return $null
}

$vodkaDir = Find-VodkaFolder
if ($vodkaDir) {
    Write-Host "[OK] Dossier Vodka detecte : $vodkaDir" -ForegroundColor Green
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

$modFile = Join-Path $vodkaDir "scripts\hideout_cooldown_reset.luau"
$dataFile = Join-Path $vodkaDir "scripts\.data\hideout_cooldown_reset.json"
$removedAny = $false

if (Test-Path -LiteralPath $modFile) {
    Remove-Item -LiteralPath $modFile -Force
    Write-Host "[OK] Supprime : $modFile" -ForegroundColor Green
    $removedAny = $true
} else {
    Write-Host "[INFO] Script deja absent : $modFile" -ForegroundColor Yellow
}

if (Test-Path -LiteralPath $dataFile) {
    Remove-Item -LiteralPath $dataFile -Force
    Write-Host "[OK] Supprime : $dataFile" -ForegroundColor Green
    $removedAny = $true
}

if ($removedAny) {
    Write-Host ""
    Write-Host "[SUCCES] Hideout Cooldown Reset a ete desinstalle proprement." -ForegroundColor Green
} else {
    Write-Host ""
    Write-Host "[INFO] Aucun fichier du mod n'etait present dans $vodkaDir." -ForegroundColor Yellow
}
exit 0
