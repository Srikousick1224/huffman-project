#!/usr/bin/env python3
"""
make_package.py - builds the submission archive huffman-project.zip

Includes: source, web app (with samples), prebuilt Windows + Linux binaries, tests,
benchmark scripts, results + figures, report, build scripts.
Excludes: benchmarks/data (≈300 MB, regenerate with generate_dataset.py),
          temporary files, __pycache__.
"""
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT.parent / "huffman-project.zip"

EXCLUDE_DIRS = {"__pycache__", ".git", "data"}
EXCLUDE_SUFFIX = {".huf", ".out", ".pyc", ".o", ".obj"}
INCLUDE_BUILD = {"huffman.exe", "huffman_server.exe", "test_huffman.exe"}


def wanted(p: Path) -> bool:
    rel = p.relative_to(ROOT)
    parts = rel.parts
    if any(d in EXCLUDE_DIRS for d in parts[:-1]) and not (parts[0] == "web"):
        return False
    if parts[0] == "build":
        return len(parts) == 2 and parts[1] in INCLUDE_BUILD
    if parts[0] == "build-linux":
        return len(parts) == 2 and parts[1] in {"huffman", "huffman_server", "test_huffman"}
    if p.suffix in EXCLUDE_SUFFIX or p.name.startswith("test_tmp"):
        return False
    return True


def main():
    files = sorted(p for p in ROOT.rglob("*") if p.is_file() and wanted(p))
    with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in files:
            z.write(p, Path("huffman-project") / p.relative_to(ROOT))
    print(f"{OUT}  ({OUT.stat().st_size / 1024 / 1024:.2f} MB, {len(files)} files)")


if __name__ == "__main__":
    sys.exit(main())
