#!/usr/bin/env bash
# run_wsl.sh - runs the experiment suite with the Linux build (WSL), logging to benchmarks/results/run.log
cd "$(dirname "$0")/.."
[ -x build-linux/huffman ] || ./build-wsl.sh
mkdir -p benchmarks/results
python3 -u benchmarks/run_benchmarks.py --cli build-linux/huffman --no-figures "$@" 2>&1 | tee benchmarks/results/run.log
