@echo off
pushd "%~dp0"
..\bin\godot.windows.editor.x86_64.exe --path demo --rendering-driver vulkan res://animation_test.tscn -- --streamed
popd
