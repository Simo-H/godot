@echo off
setlocal
pushd "%~dp0"
if exist "%~dp0.dotnet\dotnet.exe" set "DOTNET_ROOT=%~dp0.dotnet"
if defined DOTNET_ROOT set "PATH=%DOTNET_ROOT%;%PATH%"
set "DOTNET_CLI_HOME=%~dp0.dotnet-home"
set "DOTNET_CLI_TELEMETRY_OPTOUT=1"
set "NUGET_PACKAGES=%~dp0.cs-packages"
..\bin\godot.windows.editor.x86_64.mono.exe --editor --path managed-demo --rendering-driver vulkan
popd
endlocal
