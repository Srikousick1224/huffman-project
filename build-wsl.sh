#!/usr/bin/env bash
# build-wsl.sh - builds Linux binaries into build-linux/ (WSL / Linux).
# Uses g++ if installed, otherwise the Zig toolchain in ~/zig-linux-x86_64-0.13.0
set -e
cd "$(dirname "$0")"
mkdir -p build-linux
if command -v g++ >/dev/null 2>&1; then CXX="g++"
elif [ -x "$HOME/zig-linux-x86_64-0.13.0/zig" ]; then CXX="$HOME/zig-linux-x86_64-0.13.0/zig c++"
else echo "error: install g++ (sudo apt install g++)"; exit 1; fi
FLAGS="-std=c++17 -O2 -Wall -Wextra"
echo "Compiler: $CXX"
echo "[1/3] huffman";        $CXX $FLAGS -o build-linux/huffman src/main_cli.cpp src/huffman.cpp
echo "[2/3] test_huffman";   $CXX $FLAGS -o build-linux/test_huffman tests/test_huffman.cpp src/huffman.cpp
echo "[3/3] huffman_server"; $CXX $FLAGS -pthread -o build-linux/huffman_server src/server.cpp src/http.cpp src/huffman.cpp
echo "Build OK -> build-linux/"
