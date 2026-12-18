@echo off
pushd "%~dp0demo"
lab.exe --rendering-driver vulkan -- --rt
popd
