@echo off
pushd "%~dp0"
..\bin\godot.windows.editor.x86_64.exe --path demo --rendering-driver vulkan res://asset_lab.tscn -- "%~dp0warehouse.glb" --disk --cache
popd
