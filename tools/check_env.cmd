@echo off
setlocal
pushd "%~dp0.." || exit /b 1
powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; . .\tools\resolve_python.ps1; $py=Resolve-PythonExe; if ($py -eq 'python') { Write-Host '[FAIL] Python missing. Install Python 3 or check PATH.'; exit 1 }; & $py -B -W error .\tools\check_env.py; exit $LASTEXITCODE"
set "rc=%ERRORLEVEL%"
popd
if /i not "%~1"=="--no-pause" pause
exit /b %rc%
