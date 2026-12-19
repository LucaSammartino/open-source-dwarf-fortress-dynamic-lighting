@echo off
rem Build and run the standalone tests from an "x64 Native Tools" command prompt.
rem Usage: tests\run.bat          all unit tests, then the Direct3D 9 glow harness
rem        tests\run.bat <name>   one test, e.g. test_light
setlocal
set "ROOT=%~dp0.."
set "INC=/I "%ROOT%\src" /I "%ROOT%\src\light" /I "%ROOT%\src\glow" /I "%ROOT%\src\sky" /I "%ROOT%\src\weather" /I "%ROOT%\src\game""
set "FLAGS=/nologo /std:c++17 /EHsc /W4 /WX /O2"
if not exist "%ROOT%\build-tests" mkdir "%ROOT%\build-tests"
cd /d "%ROOT%\build-tests" || exit /b 1
if /i "%~1"=="test_glow_sdl" goto sdl
if /i "%~1"=="glow_harness" goto glow
if not "%~1"=="" (
    call :one %~1
    if errorlevel 1 exit /b 1
    exit /b 0
)
for %%T in (test_light test_sky test_gameplay test_flames test_precip test_clouds test_water test_worker) do (
    call :one %%T
    if errorlevel 1 exit /b 1
)
if defined SDL2_INCLUDE_DIR (
    call :sdl
    if errorlevel 1 exit /b 1
)
:glow
cl %FLAGS% %INC% "%ROOT%\tests\glow_harness.cpp" "%ROOT%\src\glow\glow_d3d9.cpp" /Fe:glow_harness.exe d3d9.lib user32.lib || exit /b 1
.\glow_harness.exe
if not "%errorlevel%"=="0" exit /b 1
exit /b 0

:one
cl %FLAGS% %INC% "%ROOT%\tests\%1.cpp" /Fe:%1.exe
if errorlevel 1 exit /b 1
.\%1.exe
if not "%errorlevel%"=="0" exit /b 1
exit /b 0
:sdl
if not defined SDL2_INCLUDE_DIR (
    echo Set SDL2_INCLUDE_DIR to the folder containing SDL_render.h
    exit /b 1
)
cl %FLAGS% %INC% /I "%SDL2_INCLUDE_DIR%" "%ROOT%\tests\test_glow_sdl.cpp" "%ROOT%\src\glow\glow_sdl.cpp" /Fe:test_glow_sdl.exe || exit /b 1
.\test_glow_sdl.exe
if not "%errorlevel%"=="0" exit /b 1
exit /b 0
