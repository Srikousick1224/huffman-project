@echo off
REM ==========================================================================
REM  build.bat - builds the CLI, web server and tests on Windows (MinGW/MSYS2)
REM  Uses g++ if available; falls back to "gcc -lstdc++" (same compiler).
REM  With CMake + Visual Studio instead:  cmake -B build && cmake --build build --config Release
REM ==========================================================================
setlocal
cd /d "%~dp0"
if not exist build mkdir build

set CXX=g++
set EXTRA=
where g++ >nul 2>nul || goto try_gcc
g++ --version >nul 2>nul && goto have_compiler
:try_gcc
where gcc >nul 2>nul || goto no_compiler
set CXX=gcc
set EXTRA=-lstdc++
:have_compiler
set FLAGS=-std=c++17 -O2 -Wall -Wextra -static
echo Using compiler: %CXX%

echo [1/3] huffman.exe (CLI)
%CXX% %FLAGS% -o build\huffman.exe src\main_cli.cpp src\huffman.cpp %EXTRA% -lpsapi || goto fail
echo [2/3] huffman_server.exe (web server)
%CXX% %FLAGS% -o build\huffman_server.exe src\server.cpp src\http.cpp src\huffman.cpp %EXTRA% -lws2_32 -lpsapi || goto fail
echo [3/3] test_huffman.exe (unit tests)
%CXX% %FLAGS% -o build\test_huffman.exe tests\test_huffman.cpp src\huffman.cpp %EXTRA% || goto fail

echo.
echo Build OK.  Next steps:
echo   build\test_huffman.exe                     run unit tests
echo   run_server.bat                             start the web UI at http://localhost:8080
echo   python benchmarks\run_benchmarks.py        run the experiments
exit /b 0

:no_compiler
echo error: no C++ compiler found. Install MSYS2 (https://www.msys2.org) and run:
echo   pacman -S mingw-w64-ucrt-x86_64-gcc
exit /b 1
:fail
echo Build FAILED.
exit /b 1
