#!/usr/bin/env sh
# build.sh - builds the CLI, web server and tests on Linux / macOS / MSYS2
set -e
cd "$(dirname "$0")"
mkdir -p build
CXX="${CXX:-g++}"
FLAGS="-std=c++17 -O2 -Wall -Wextra"
LIBS=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS="-static -lws2_32 -lpsapi";; esac

echo "[1/3] huffman (CLI)"
$CXX $FLAGS -o build/huffman src/main_cli.cpp src/huffman.cpp $LIBS
echo "[2/3] huffman_server (web server)"
$CXX $FLAGS -o build/huffman_server src/server.cpp src/http.cpp src/huffman.cpp -pthread $LIBS
echo "[3/3] test_huffman (unit tests)"
$CXX $FLAGS -o build/test_huffman tests/test_huffman.cpp src/huffman.cpp $LIBS
echo "Build OK. Run ./build/test_huffman, then ./run_server.sh"
