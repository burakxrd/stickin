@echo off
rem Uninstalls StickIn. Asks for administrator rights, then runs uninstall.ps1.
rem fltmc works only as administrator, and unlike "net session" it does not
rem need the Server service. "elevated" marks the second run, so a failed
rem elevation cannot start the script over and over.
"%SystemRoot%\System32\fltmc.exe" >nul 2>&1
if errorlevel 1 (
    if "%~1"=="elevated" (
        echo Administrator rights are needed. Yonetici haklari gerekli.
        pause
        exit /b 1
    )
    set "STICKIN_SCRIPT=%~f0"
    "%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -Command "Start-Process -FilePath $env:STICKIN_SCRIPT -ArgumentList 'elevated' -Verb RunAs"
    exit /b
)
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1"
echo.
pause
