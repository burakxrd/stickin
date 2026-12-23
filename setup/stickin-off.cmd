@echo off
rem Turns StickIn off when the sign-in screen does not open. The installer puts
rem this file into the Windows folder. In the Command Prompt of the Windows
rem recovery environment, type:
rem
rem     C:\Windows\stickin-off
rem
rem It works on the Windows it is stored in, so the drive letter does not
rem matter. It removes only the registration of the sign-in option: keys and
rem stored passwords stay, and running the setup again turns StickIn back on.
rem It also works in a running Windows (Safe Mode), as administrator.
rem
rem /quiet: no question and no restart. Exit codes: 0 off, 1 failed.
setlocal
set "REG=%SystemRoot%\System32\reg.exe"
set "KEY=Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}"
set "HIVE=%~dp0System32\config\SOFTWARE"
set "ROOT=HKLM\STICKIN_OFFLINE"
set "OFFLINE=1"
if /i "%~dp0"=="%SystemRoot%\" (
    set "ROOT=HKLM\SOFTWARE"
    set "OFFLINE="
)
set "RESULT=1"

echo.
echo StickIn: %~dp0
if not defined OFFLINE goto change
if not exist "%HIVE%" (
    echo Not a Windows folder. Burasi bir Windows klasoru degil.
    goto done
)
rem Left loaded if an earlier run was cut off.
"%REG%" unload "%ROOT%" >nul 2>&1
"%REG%" load "%ROOT%" "%HIVE%" >nul
if errorlevel 1 goto failed

:change
"%REG%" query "%ROOT%\%KEY%" >nul 2>&1
if errorlevel 1 goto absent
"%REG%" delete "%ROOT%\%KEY%" /f >nul
if errorlevel 1 goto unload
set "RESULT=0"
goto unload

:absent
rem Off already, or this is not the SOFTWARE hive we think it is.
"%REG%" query "%ROOT%\Microsoft\Windows\CurrentVersion" >nul 2>&1
if errorlevel 1 goto unload
set "RESULT=0"

:unload
if defined OFFLINE (
    "%REG%" unload "%ROOT%" >nul
    if errorlevel 1 set "RESULT=1"
)
if "%RESULT%"=="1" goto failed
echo.
echo StickIn is off. Sign in with your password or PIN.
echo To turn it on again, run the StickIn setup.
echo.
echo StickIn kapatildi. Parolanizla ya da PIN'inizle girin.
echo Yeniden acmak icin StickIn kurulumunu calistirin.
goto done

:failed
echo.
echo StickIn could not be turned off. See "Recovery" in the README.
echo StickIn kapatilamadi. README'deki "Kurtarma" bolumune bakin.

:done
if /i "%~1"=="/quiet" exit /b %RESULT%
echo.
if "%RESULT%"=="1" exit /b 1
if not defined OFFLINE exit /b 0
echo Press a key to restart. Yeniden baslatmak icin bir tusa basin.
pause >nul
"%SystemRoot%\System32\wpeutil.exe" reboot
exit /b 0
