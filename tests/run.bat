@echo off
rem Build and run the standalone tests from an "x64 Native Tools" command prompt.
rem Usage: tests\run.bat          all unit tests, then the Direct3D 9 glow harness
rem        tests\run.bat <name>   one test, e.g. test_light
setlocal
set "ROOT=%~dp0.."
set "INC=/I "%ROOT%\src" /I "%ROOT%\src\light" /I "%ROOT%\src\glow" /I "%ROOT%\src\sky" /I "%ROOT%\src\weather" /I "%ROOT%\src\game""
set "FLAGS=/nologo /std:c++17 /EHsc /W4 /WX /O2"
if not exist "%ROOT%\build-tests" mkdir "%ROOT%\build-tests"
cd /d "%ROOT%\build-tests"
if not "%~1"=="" (
    call :one %~1 || exit /b 1
    exit /b 0
)
for %%T in (test_light test_sky test_gameplay test_precip test_clouds test_water) do (
    call :one %%T || exit /b 1
)
cl %FLAGS% %INC% "%ROOT%\tests\glow_harness.cpp" "%ROOT%\src\glow\glow_d3d9.cpp" /Fe:glow_harness.exe d3d9.lib user32.lib || exit /b 1
.\glow_harness.exe
exit /b %errorlevel%

:one
cl %FLAGS% %INC% "%ROOT%\tests\%1.cpp" /Fe:%1.exe || exit /b 1
.\%1.exe
exit /b %errorlevel%