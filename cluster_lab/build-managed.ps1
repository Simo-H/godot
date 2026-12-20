param([string]$Python='python', [int]$Jobs=12)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
$old = @{}
foreach ($key in 'DOTNET_ROOT','PATH','DOTNET_CLI_HOME','NUGET_PACKAGES','DOTNET_CLI_TELEMETRY_OPTOUT') {
    $old[$key] = [Environment]::GetEnvironmentVariable($key)
}
try {
    if (Test-Path .dotnet/dotnet.exe) {
        $env:DOTNET_ROOT = Join-Path $PSScriptRoot '.dotnet'
        $env:PATH = "$env:DOTNET_ROOT;$env:PATH"
    }
    $env:DOTNET_CLI_HOME = Join-Path $PSScriptRoot '.dotnet-home'
    $env:DOTNET_CLI_TELEMETRY_OPTOUT='1'
    $env:NUGET_PACKAGES = Join-Path $PSScriptRoot '.nuget-local'
    & .\build-godot.ps1 -Target mono -Python $Python -Jobs $Jobs
    Set-Location ..
    & .\bin\godot.windows.editor.x86_64.mono.console.exe --headless --generate-mono-glue modules/mono/glue
    if ($LASTEXITCODE) { throw 'Managed binding generation failed.' }
    & $Python modules/mono/build_scripts/build_assemblies.py --godot-output-dir bin --godot-platform windows
    if ($LASTEXITCODE) { throw 'Managed build failed.' }
    Set-Location cluster_lab/managed-demo
    $env:NUGET_PACKAGES = Join-Path $PSScriptRoot '.cs-packages'
    # Local packages have the same 4.8.0 version even after a binding change.
    # Scope the replacement cache to this project and this custom assembly.
    $hash=(Get-FileHash ../../bin/GodotSharp/Tools/nupkgs/GodotSharp.4.8.0.nupkg).Hash
    $env:NUGET_PACKAGES = Join-Path $env:NUGET_PACKAGES $hash.Substring(0,12)
    & dotnet build --force --nologo
    if ($LASTEXITCODE) { throw 'C# demo build failed.' }
} finally {
    foreach ($key in $old.Keys) { [Environment]::SetEnvironmentVariable($key,$old[$key]) }
    Pop-Location
}
