@echo off
setlocal EnableExtensions
title GTA VI - Cooldown Manager v3.0 Setup
set "SRC=%~dp0plugins\cooldown_manager_v3.asi"
set "TARGET="

echo ==============================================================
echo   GTA VI - Cooldown Manager v3.0  (Installer / Uninstaller)
echo ==============================================================
echo.
echo Select your GTA VI launcher / VISE folder in the window that opens.
echo (VODKA, Vodka Continued, LarpMoreBetter, or any VISE launcher:
echo  the folder that contains ViceHook.dll and/or plugins.
echo.

call :PickFolder
if not defined TARGET call :AskPath
if not defined TARGET goto :NoFolder

:ValidateFolder
if not exist "%TARGET%\" goto :BadFolder
set "HASVISE=0"
if exist "%TARGET%\ViceHook.dll" set "HASVISE=1"
if exist "%TARGET%\plugins\" set "HASVISE=1"
if "%HASVISE%"=="1" goto :Menu
echo.
echo [WARNING] Neither ViceHook.dll nor a plugins\ folder was found in:
echo           %TARGET%
echo           This does not look like a GTA VI launcher / VISE folder.
set "ANS="
set /p "ANS=Continue with this folder anyway? [Y/N]: "
if /i "%ANS%"=="Y" goto :Menu
set "TARGET="
call :AskPath
if not defined TARGET goto :NoFolder
goto :ValidateFolder

:BadFolder
echo.
echo [ERROR] Folder does not exist: %TARGET%
set "TARGET="
call :AskPath
if not defined TARGET goto :NoFolder
goto :ValidateFolder

:Menu
echo.
echo --------------------------------------------------------------
echo   Target folder: %TARGET%
echo --------------------------------------------------------------
echo   [1] Install / Update Cooldown Manager v3.0
echo   [2] Uninstall Cooldown Manager v3.0
echo   [3] Exit
echo.
set "CHOICE="
set /p "CHOICE=Choose an option [1-3]: "
if "%CHOICE%"=="1" goto :Install
if "%CHOICE%"=="2" goto :Uninstall
if "%CHOICE%"=="3" goto :End
echo [ERROR] Invalid choice.
goto :Menu

:Install
echo.
if not exist "%SRC%" goto :NoSource
if not exist "%TARGET%\plugins\" mkdir "%TARGET%\plugins"
if exist "%TARGET%\plugins\" goto :DoCopy
echo [ERROR] Could not create folder: %TARGET%\plugins
goto :Menu

:DoCopy
copy /y "%SRC%" "%TARGET%\plugins\cooldown_manager_v3.asi" >nul
if errorlevel 1 goto :CopyFailed
echo [ADDED]   %TARGET%\plugins\cooldown_manager_v3.asi

call :RemoveOld "%TARGET%\scripts\hideout_cooldown_reset.luau"
call :RemoveOld "%TARGET%\scripts\.data\hideout_cooldown_reset.json"
call :RemoveOld "%TARGET%\plugins\no_gym_cooldown.asi"

if not exist "%TARGET%\plugins\no_gym_cooldown.ini" goto :InstallDone
set "ANS="
set /p "ANS=Old standalone plugins\no_gym_cooldown.ini found. Remove it too? [Y/N]: "
if /i not "%ANS%"=="Y" goto :KeepGymIni
call :RemoveOld "%TARGET%\plugins\no_gym_cooldown.ini"
goto :InstallDone
:KeepGymIni
echo [KEPT]    %TARGET%\plugins\no_gym_cooldown.ini

:InstallDone
echo.
echo [SUCCESS] Cooldown Manager v3.0 installed.
echo   Open the overlay in game with PageUp.
echo   Rebind the overlay key: Insert -^> Extensions ^& Custom Menus -^> Cooldown Manager v3.0 -^> Rebind Overlay Key
goto :Menu

:CopyFailed
echo [ERROR] Could not copy the plugin to %TARGET%\plugins\cooldown_manager_v3.asi
echo         Make sure the game is closed and that you have write access to this folder.
goto :Menu

:NoSource
echo [ERROR] File not found: %SRC%
echo         Extract the whole ZIP archive before running CooldownManager-Setup.cmd.
goto :Menu

:Uninstall
echo.
if not exist "%TARGET%\plugins\cooldown_manager_v3.asi" goto :NoAsi
del /f /q "%TARGET%\plugins\cooldown_manager_v3.asi" >nul 2>&1
if exist "%TARGET%\plugins\cooldown_manager_v3.asi" goto :DelFailed
echo [REMOVED] %TARGET%\plugins\cooldown_manager_v3.asi
goto :AskIni
:NoAsi
echo [INFO]    Not installed: %TARGET%\plugins\cooldown_manager_v3.asi
goto :AskIni
:DelFailed
echo [ERROR]   Could not remove %TARGET%\plugins\cooldown_manager_v3.asi
echo           Make sure the game is closed, then try again.
goto :Menu

:AskIni
if not exist "%TARGET%\plugins\cooldown_manager_v3.ini" goto :UninstallDone
set "ANS="
set /p "ANS=Also remove your settings file plugins\cooldown_manager_v3.ini? [Y/N]: "
if /i not "%ANS%"=="Y" goto :KeepIni
del /f /q "%TARGET%\plugins\cooldown_manager_v3.ini" >nul 2>&1
if exist "%TARGET%\plugins\cooldown_manager_v3.ini" goto :IniFailed
echo [REMOVED] %TARGET%\plugins\cooldown_manager_v3.ini
goto :UninstallDone
:KeepIni
echo [KEPT]    %TARGET%\plugins\cooldown_manager_v3.ini
goto :UninstallDone
:IniFailed
echo [ERROR]   Could not remove %TARGET%\plugins\cooldown_manager_v3.ini

:UninstallDone
echo.
echo [SUCCESS] Cooldown Manager v3.0 uninstalled.
goto :Menu

:NoFolder
echo.
echo [INFO] No folder selected. Nothing was changed.
goto :End

:End
echo.
pause
endlocal
exit /b 0

:PickFolder
set "PICK=%TEMP%\cmv3_setup_folder_%RANDOM%.txt"
if exist "%PICK%" del /f /q "%PICK%" >nul 2>&1
powershell -NoProfile -STA -ExecutionPolicy Bypass -Command "Add-Type -AssemblyName System.Windows.Forms; $d = New-Object System.Windows.Forms.FolderBrowserDialog; $d.Description = 'Select your GTA VI launcher / VISE folder (VODKA, Vodka Continued, LarpMoreBetter, or any VISE launcher) - the folder containing ViceHook.dll or plugins'; $d.ShowNewFolderButton = $false; if ($d.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { [System.IO.File]::WriteAllText($env:PICK, $d.SelectedPath, [System.Text.Encoding]::Default) }" >nul 2>&1
if not exist "%PICK%" goto :eof
for /f "usebackq delims=" %%I in ("%PICK%") do set "TARGET=%%I"
del /f /q "%PICK%" >nul 2>&1
if defined TARGET call :NormalizeTarget
goto :eof

:AskPath
echo.
set "TARGET="
set /p "TARGET=Paste the full path to your GTA VI launcher / VISE folder (or press Enter to quit): "
if not defined TARGET goto :eof
call :NormalizeTarget
goto :eof

:NormalizeTarget
set "TARGET=%TARGET:"=%"
if not defined TARGET goto :eof
if "%TARGET:~-1%"=="\" if not "%TARGET:~-2%"==":\" set "TARGET=%TARGET:~0,-1%"
goto :eof

:RemoveOld
if not exist "%~1" goto :eof
del /f /q "%~1" >nul 2>&1
if exist "%~1" goto :RemoveOldFail
echo [REMOVED] %~1
goto :eof
:RemoveOldFail
echo [ERROR]   Could not remove %~1
goto :eof
