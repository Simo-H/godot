$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $editor = '..\bin\godot.windows.editor.x86_64.console.exe'
    $runtime = '.\demo\lab.console.exe'
    function Invoke-ClusterCheck([string]$Engine, [string]$Name, [string]$Expected, [string[]]$Arguments) {
        $log = Join-Path $PSScriptRoot "$Name.log"
        & $Engine --log-file $log --quit-after 420 --rendering-driver vulkan @Arguments
        if ($LASTEXITCODE -ne 0 -or !(Select-String -Quiet -LiteralPath $log -Pattern "^$Expected$") -or (Select-String -Quiet -LiteralPath $log -Pattern '^(SCRIPT )?ERROR:')) {
            throw "$Name failed. See $log"
        }
    }
    Invoke-ClusterCheck $runtime 'rt-test' 'RT PASS' @('--','--rt','--test')
    Invoke-ClusterCheck $editor 'rt-editor' 'RT PASS' @('--path','demo','--','--rt','--test')
    foreach ($name in @('upload','stream','scene','card','bounce','radiance','glossy','animation','rig','filter','graph','world','caster','mirror','coverage','crowd','playback','glass','insert','primary','allocator','detail','plans','seam','dispatch','maps','volume','automatic','slots','steady')) {
        Invoke-ClusterCheck $editor "${name}_test" "$($name.ToUpperInvariant()) PASS" @('--path','demo',"res://${name}_test.tscn",'--','--test')
    }
    $stageBefore = $env:GODOT_VULKAN_STAGE_SMALL_BUFFERS
    try {
        $env:GODOT_VULKAN_STAGE_SMALL_BUFFERS = '1'
        Invoke-ClusterCheck $editor 'staged_upload' 'UPLOAD PASS' @('--path','demo','res://upload_test.tscn')
    } finally {
        $env:GODOT_VULKAN_STAGE_SMALL_BUFFERS = $stageBefore
    }
    Invoke-ClusterCheck $editor 'live_glass' 'GLASS PASS' @('--path','demo','res://glass_test.tscn','--','--test','--live')
    Invoke-ClusterCheck $editor 'live_volume' 'VOLUME PASS' @('--path','demo','res://volume_test.tscn','--','--test','--live')
    Invoke-ClusterCheck $editor 'tight_budget' 'DETAIL PASS' @('--path','demo','res://detail_test.tscn','--','--test','--tight-budget')
    Invoke-ClusterCheck $editor 'ray_stream' 'RAY STREAM PASS' @('--path','demo','res://ray_stream_test.tscn','--','--test')
    Invoke-ClusterCheck $editor 'pressure' 'MAPS PASS' @('--path','demo','res://maps_test.tscn','--','--test','--pressure')
    Invoke-ClusterCheck $editor 'mixed_maps' 'MAPS PASS' @('--path','demo','res://maps_test.tscn','--','--test','--mixed-maps')
    Invoke-ClusterCheck $editor 'streamed_cards' 'CARD PASS' @('--path','demo','res://card_test.tscn','--','--test','--streamed-cards')
    Invoke-ClusterCheck $editor 'dynamic_cards' 'CARD PASS' @('--path','demo','res://card_test.tscn','--','--test','--dynamic-cards')
    Invoke-ClusterCheck $editor 'large_view' 'LARGE VIEW PASS' @('--path','demo','res://large_view_test.tscn')
    Invoke-ClusterCheck $editor 'odd_view' 'LARGE VIEW PASS' @('--path','demo','res://large_view_test.tscn','--','--odd')
    Invoke-ClusterCheck $editor 'probe_view' 'CARD PASS' @('--path','demo','res://card_test.tscn','--','--probe-view')
    Invoke-ClusterCheck $editor 'vector_mix' 'GRAPH PASS' @('--path','demo','res://graph_test.tscn','--','--vector')
    Invoke-ClusterCheck $editor 'ray_plan' 'RAY PLAN PASS' @('--path','demo','--script','res://ray_plan_test.gd')
    Invoke-ClusterCheck $editor 'shadow_plan' 'SHADOW PLAN PASS' @('--path','demo','--script','res://shadow_plan_test.gd')
    Invoke-ClusterCheck $editor 'ray_scale' 'RAY SCALE PASS' @('--path','demo','res://ray_scale_test.tscn')
    Invoke-ClusterCheck $editor 'ray_growth' 'RAY STREAM PASS' @('--path','demo','res://ray_stream_test.tscn','--','--grow')
    Invoke-ClusterCheck $editor 'ray_deep' 'RAY STREAM PASS' @('--path','demo','res://ray_stream_test.tscn','--','--wide','--deep')
    Invoke-ClusterCheck $editor 'ray_limited' 'RAY STREAM PASS' @('--path','demo','res://ray_stream_test.tscn','--','--limited')
    Invoke-ClusterCheck $editor 'world_large' 'WORLD PASS' @('--path','demo','res://world_test.tscn','--','--large-pool')
    Invoke-ClusterCheck $editor 'normal_history' 'NORMAL HISTORY PASS' @('--path','demo','res://normal_history_test.tscn')
    Invoke-ClusterCheck $editor 'partition' 'CARD PASS' @('--path','demo','res://card_test.tscn','--','--test','--divided')
    Invoke-ClusterCheck $editor 'small_pool' 'WORLD PASS' @('--path','demo','res://world_test.tscn','--','--test','--small-pool')
    Invoke-ClusterCheck $editor 'scene_original' 'SCENE PASS' @('--path','demo','res://scene_test.tscn','--','--test','--original')
    Invoke-ClusterCheck $editor 'scene_shared' 'SCENE PASS' @('--path','demo','res://scene_test.tscn','--','--test','--shared')
    Invoke-ClusterCheck $editor 'scene_fallback' 'SCENE PASS' @('--path','demo','res://scene_test.tscn','--','--test','--fallback')
    Invoke-ClusterCheck $editor 'mixed-deformation' 'ANIMATION PASS' @('--path','demo','res://animation_test.tscn','--','--test','--mixed-deformation')
    Invoke-ClusterCheck $editor 'streamed-ring' 'ANIMATION PASS' @('--path','demo','res://animation_test.tscn','--','--test','--streamed')
    Invoke-ClusterCheck $editor 'combined' 'RIG PASS' @('--path','demo','res://rig_test.tscn','--','--test','--combined')
    Invoke-ClusterCheck $editor 'stream_test_extra' 'STREAM PASS' @('--path','demo','res://stream_test.tscn','--','--test','--disk')
    $archive = Join-Path $PSScriptRoot ("regression-" + [guid]::NewGuid() + ".crg")
    try {
        Invoke-ClusterCheck $editor 'cook' 'COOK PASS' @('--path','demo','res://residency_test.tscn','--','--cook',$archive)
        Invoke-ClusterCheck $editor 'residency' 'RESIDENCY PASS' @('--path','demo','res://residency_test.tscn','--','--test',$archive)
    } finally {
        if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive }
    }
    $originalDotnet = $env:DOTNET_ROOT
    $originalPath = $env:PATH
    try {
        if (Test-Path .dotnet/dotnet.exe) {
            $env:DOTNET_ROOT = Join-Path $PSScriptRoot '.dotnet'
            $env:PATH = "$env:DOTNET_ROOT;$env:PATH"
        }
        Invoke-ClusterCheck '..\bin\godot.windows.editor.x86_64.mono.console.exe' 'csharp' 'CSHARP PASS' @('--path','managed-demo','--','--test')
    } finally {
        $env:DOTNET_ROOT = $originalDotnet
        $env:PATH = $originalPath
    }
    if (Test-Path -LiteralPath '.\warehouse.glb') {
        Invoke-ClusterCheck $editor 'rt-asset' 'ASSET PASS' @('--path','demo','res://asset_lab.tscn','--',(Join-Path $PSScriptRoot 'warehouse.glb'),'--test')
        Invoke-ClusterCheck $editor 'asset_lab_extra' 'ASSET PASS' @('--path','demo','res://asset_lab.tscn','--',(Join-Path $PSScriptRoot 'warehouse.glb'),'--test','--disk','--cache')
        Invoke-ClusterCheck $editor 'warehouse_reload' 'ASSET PASS' @('--path','demo','res://asset_lab.tscn','--',(Join-Path $PSScriptRoot 'warehouse.glb'),'--test','--disk','--cache','--require-cache')
    }
    Invoke-ClusterCheck $runtime 'demo' 'PASS' @('--','--test')
    Invoke-ClusterCheck $runtime 'rt-benchmark' 'RT PASS' @('--','--rt','--benchmark')
} finally {
    Pop-Location
}
