@echo off
cd /d "%~dp0"
if exist "dist\AutoPause.exe" (
  start "" "dist\AutoPause.exe" %*
) else (
  dotnet run --project AutoPause.csproj -c Release -- %*
)
