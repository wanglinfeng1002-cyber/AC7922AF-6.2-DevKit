@echo off
setlocal
(
    powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Windows\install_sync.ps1"
    if errorlevel 1 (
        echo Installation failed. See the error above.
        pause
        exit /b 1
    )
    exit /b 0
)
