@echo off
REM ==========================================================================
REM  START.bat - one-click launcher for Huffman Lab
REM
REM  Double-click it for a menu, or:
REM    START.bat website | demo ["text"] | test | bench | build
REM    drag any file onto START.bat  -> compresses it (a .huf file is restored)
REM
REM  It uses the Windows programs in build\ and automatically falls back to the
REM  Linux programs in build-linux\ (through WSL) if Windows blocks the .exe
REM  files (Smart App Control).
REM ==========================================================================
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"
chcp 65001 >nul
title Huffman Lab

call :detect

REM ---------- direct commands (used by VS Code tasks and drag & drop) -------
if /i "%~1"=="website" goto website
if /i "%~1"=="demo"    goto demo_args
if /i "%~1"=="test"    goto tests
if /i "%~1"=="bench"   goto bench
if /i "%~1"=="build"   goto build
if not "%~1"=="" if exist "%~1" (
    set "FILE=%~f1"
    goto do_file
)

:menu
cls
echo.
echo   ==============================================================
echo                 HUFFMAN LAB  -  Capstone project
echo        File compression with Huffman coding (C++17 engine)
echo   ==============================================================
echo.
if "%MODE%"=="win"  echo   Engine: Windows programs (build\)
if "%MODE%"=="wsl"  echo   Engine: Linux programs via WSL (Windows blocked the .exe files)
if "%MODE%"=="none" echo   Engine: NOT BUILT YET - choose 7 first
echo.
echo     1   Open the website                       (best for the demo)
echo     2   Step-by-step demo in this window       (shows the algorithm)
echo     3   Compress a file
echo     4   Decompress a .huf file
echo     5   Run the unit tests
echo     6   Run the experiments                    (about 10 minutes)
echo     7   Build the programs from source
echo     0   Exit
echo.
set "CHOICE="
set /p "CHOICE=  Type a number and press Enter: "
if "%CHOICE%"=="1" goto website
if "%CHOICE%"=="2" goto demo_menu
if "%CHOICE%"=="3" goto compress_menu
if "%CHOICE%"=="4" goto decompress_menu
if "%CHOICE%"=="5" goto tests
if "%CHOICE%"=="6" goto bench
if "%CHOICE%"=="7" goto build
if "%CHOICE%"=="0" exit /b 0
goto menu

REM ======================================================================
:website
call :need || goto end
echo.
echo   Starting the C++ web server in a new window...
if "%MODE%"=="win" (
    start "Huffman Lab server - close this window to stop" "build\huffman_server.exe" --port 8080
) else (
    start "Huffman Lab server - close this window to stop" wsl -d Ubuntu -e ./build-linux/huffman_server --port 8080 --host 0.0.0.0
)
ping -n 3 127.0.0.1 >nul
start "" http://localhost:8080
echo.
echo   The website is open at  http://localhost:8080
echo   Keep the server window open while you use it. Close it to stop.
goto end

REM ======================================================================
:demo_menu
echo.
set "TEXT="
set /p "TEXT=  Text to encode (just press Enter for "abracadabra"): "
if "%TEXT%"=="" set "TEXT=abracadabra"
call :cli demo "%TEXT%" --pause
goto end

:demo_args
call :need || goto end
if "%~2"=="" ( call :cli demo abracadabra --pause ) else ( call :cli demo "%~2" --pause )
goto end

REM ======================================================================
:compress_menu
echo.
echo   Drag a file into this window (or type its path) and press Enter.
set "FILE="
set /p "FILE=  File: "
set "FILE=%FILE:"=%"
if not exist "%FILE%" ( echo   File not found: %FILE% & goto end )
goto do_compress

:decompress_menu
echo.
echo   Drag a .huf file into this window (or type its path) and press Enter.
set "FILE="
set /p "FILE=  File: "
set "FILE=%FILE:"=%"
if not exist "%FILE%" ( echo   File not found: %FILE% & goto end )
goto do_decompress

:do_file
if /i "%~x1"==".huf" goto do_decompress
goto do_compress

:do_compress
call :need || goto end
echo.
call :cli compress "%FILE%" "%FILE%.huf"
if not errorlevel 1 (
    echo.
    call :cli verify "%FILE%" "%FILE%.huf"
    echo.
    echo   Saved: %FILE%.huf
)
goto end

:do_decompress
call :need || goto end
set "OUT=%FILE:~0,-4%"
if exist "%OUT%" set "OUT=%FILE:~0,-4%.restored"
echo.
call :cli decompress "%FILE%" "%OUT%"
if not errorlevel 1 echo   Saved: %OUT%
goto end

REM ======================================================================
:tests
call :need || goto end
echo.
if "%MODE%"=="win" ( "build\test_huffman.exe" ) else ( wsl -d Ubuntu -e ./build-linux/test_huffman )
goto end

:bench
call :need || goto end
echo.
echo   Running the experiment suite. Results go to benchmarks\results\
echo   and appear in the "Experiments" tab of the website.
echo.
if "%MODE%"=="win" (
    python benchmarks\run_benchmarks.py --runs 5
) else (
    wsl -d Ubuntu -e bash benchmarks/run_wsl.sh --runs 5
    python benchmarks\run_benchmarks.py --figures-only
)
goto end

:build
echo.
call build.bat
echo.
echo   Building the Linux (WSL) version as a fallback...
wsl -d Ubuntu -e bash ./build-wsl.sh 2>nul
call :detect
goto end

REM ======================================================================
REM  helpers
REM ======================================================================
:detect
set "MODE=none"
if exist "build\huffman.exe" (
    "build\huffman.exe" --version >nul 2>&1
    if not errorlevel 1 (
        set "MODE=win"
        exit /b 0
    )
)
if exist "build-linux\huffman" (
    wsl -d Ubuntu -e ./build-linux/huffman --version >nul 2>&1
    if not errorlevel 1 set "MODE=wsl"
)
exit /b 0

:need
if "%MODE%"=="none" (
    echo.
    echo   The programs are not built yet ^(or Windows is blocking them^).
    echo   Choose option 7 to build them, then try again.
    exit /b 1
)
exit /b 0

REM Runs the command-line tool; converts Windows paths for WSL when needed.
:cli
if "%MODE%"=="win" (
    "build\huffman.exe" %*
    exit /b !errorlevel!
)
set "ARGS="
for %%A in (%*) do (
    set "A=%%~A"
    if exist "%%~A" (
        for /f "usebackq delims=" %%P in (`wsl -d Ubuntu -e wslpath -a "%%~fA"`) do set "A=%%P"
    ) else if exist "%%~dpA" if not "%%~xA"=="" (
        for /f "usebackq delims=" %%P in (`wsl -d Ubuntu -e wslpath -a "%%~fA"`) do set "A=%%P"
    )
    set ARGS=!ARGS! "!A!"
)
wsl -d Ubuntu -e ./build-linux/huffman !ARGS!
exit /b !errorlevel!

:end
echo.
pause
if "%~1"=="" goto menu
endlocal
