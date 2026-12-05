@echo off
rem Builds "build\Regimented Kliff.asi" (x64 DLL) with the Microsoft C++ build tools (MSVC).
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ build tools not found. & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
rc /nologo /fo build\version.res src\version.rc || exit /b 1
cl /nologo /O2 /MT /W3 /EHsc /utf-8 /std:c++17 /LD /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Ithird_party\minhook\include /Ithird_party\minhook\src /Ithird_party\minhook\src\hde /Ithird_party\imgui /Isrc /Fobuild\ third_party\minhook\src\buffer.c third_party\minhook\src\hook.c third_party\minhook\src\trampoline.c third_party\minhook\src\hde\hde64.c third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp third_party\imgui\imgui_tables.cpp third_party\imgui\imgui_widgets.cpp src\main.cpp src\rk_overlay.cpp src\rk_ui.cpp src\rk_iconload.cpp src\ui_common.cpp src\raster.cpp build\version.res /Fe:"build\Regimented Kliff.asi" /link user32.lib gdi32.lib
exit /b %ERRORLEVEL%
