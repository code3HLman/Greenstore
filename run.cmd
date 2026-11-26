@echo off
setlocal
cd /d "%~dp0"
set "APP=%~dp0Greenstore.exe"
if defined GREENSTORE_EXE set "APP=%GREENSTORE_EXE%"
if exist "%APP%" goto launch
for %%P in (x64 Win32) do for %%C in (Release Debug) do if exist "build\%%P\%%C\Greenstore.exe" (
  set "APP=%~dp0build\%%P\%%C\Greenstore.exe"
  goto launch
)
echo Build Greenstore.sln in Visual Studio 2022 first. See README.md.
pause
exit /b 1
:launch
"%APP%" %*
if errorlevel 1 pause
