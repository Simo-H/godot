param(
    [ValidateSet('editor','runtime','mono')][string]$Target = 'runtime',
    [string]$Python = 'python',
    [int]$Jobs = 12
)
$ErrorActionPreference = 'Stop'
$oldPath = $env:PYTHONPATH
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $env:PYTHONPATH = (Join-Path $PSScriptRoot 'build-tools') + ';' + $oldPath
    $options = @('platform=windows','debug_symbols=no','optimize=none','d3d12=no',"-j$Jobs")
    if ($Target -eq 'mono') {
        $options += @('target=editor','module_mono_enabled=yes')
    } elseif ($Target -eq 'editor') {
        $options += 'target=editor'
    } else {
        $options += @('target=template_debug','modules_enabled_by_default=no',
            'module_gdscript_enabled=yes','module_meshoptimizer_enabled=yes',
            'module_glslang_enabled=yes','module_text_server_fb_enabled=yes','module_freetype_enabled=yes')
    }
    & $Python -m SCons @options
    if ($LASTEXITCODE -ne 0) { throw "SCons failed with exit code $LASTEXITCODE" }
    if ($Target -eq 'runtime') {
        Copy-Item -LiteralPath bin/godot.windows.template_debug.x86_64.exe -Destination cluster_lab/demo/lab.exe
        Copy-Item -LiteralPath bin/godot.windows.template_debug.x86_64.console.exe -Destination cluster_lab/demo/lab.console.exe
        if (!(Test-Path -LiteralPath cluster_lab/demo/.godot/global_script_class_cache.cfg)) {
            New-Item -ItemType Directory -Force -Path cluster_lab/demo/.godot | Out-Null
            Set-Content -LiteralPath cluster_lab/demo/.godot/global_script_class_cache.cfg -Value 'list=Array[Dictionary]([])' -Encoding ascii
        }
    }
} finally {
    Pop-Location
    $env:PYTHONPATH = $oldPath
}
