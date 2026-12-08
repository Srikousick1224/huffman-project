#!/usr/bin/env sh
# Starts the web UI on http://localhost:8080
cd "$(dirname "$0")"
[ -x build/huffman_server ] || ./build.sh
echo "Open http://localhost:8080 in your browser"
exec ./build/huffman_server --port 8080 "$@"
