#!/usr/bin/env bash
# run_server_wsl.sh - start the web UI from WSL/Linux (open http://localhost:8080 in Windows)
cd "$(dirname "$0")"
[ -x build-linux/huffman_server ] || ./build-wsl.sh
exec ./build-linux/huffman_server --port 8080 --host 0.0.0.0 "$@"
