@echo off
setlocal
set "ROOT=%~dp0"
set "PYTHON_EXE=%ROOT%sdk\tools\python\python.exe"
if not exist "%PYTHON_EXE%" set "PYTHON_EXE=python"
"%PYTHON_EXE%" "%ROOT%build.py" %*
exit /b %ERRORLEVEL%
