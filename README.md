# Huffman Lab: File Compression with Huffman Coding and Experimental Performance Evaluation

A complete, dependency-free implementation of **canonical Huffman coding** in **C++17**, with:

- a streaming **compression engine** (constant memory, CRC-32 verified, 32-bit length-limited codes)
- a **command-line tool** with a built-in benchmark harness
- a **web interface** (drag-and-drop compression, frequency histogram, code table, interactive Huffman tree viewer and experiment dashboards), served by a small C++ HTTP server, so the website calls the real C++ engine
- a **reproducible experiment suite** that compares Huffman with gzip, bzip2, xz/LZMA and RLE across 11 file categories and 5 file sizes (plus 100 MB scaling runs)
- **21 unit and property tests** (edge cases, corrupted input, Shannon bound, Kraft equality, …)
- a full **project report** in [`report/REPORT.md`](report/REPORT.md)

```
Browser (HTML/CSS/JS)  ──HTTP──►  huffman_server (C++ REST API)  ──►  Huffman engine (C++ library)
      ▲                                     │
      └──── stats + analysis (JSON), compressed / restored file download
```

---

## ▶ The easiest way to run it (no typing)

**Double-click `START.bat`.** A menu opens:

```
  1   Open the website                       (best for the demo)
  2   Step-by-step demo in this window       (shows the algorithm)
  3   Compress a file
  4   Decompress a .huf file
  5   Run the unit tests
  6   Run the experiments                    (about 10 minutes)
  7   Build the programs from source
```

- **Compress or restore a file:** drag it onto `START.bat`. A `.huf` file is decompressed; any other file is compressed and verified.
- **In VS Code:** open the `huffman-project` folder, then **Terminal → Run Task…** and pick a task (*Open the website*, *Step-by-step demo*, *Run the unit tests*, …). **Ctrl+Shift+B** opens the website directly.
- The launcher uses the ready-made programs in `build\`. If Windows *Smart App Control* blocks them, it switches to the Linux build in `build-linux\` through WSL automatically.

### Showing the implementation (viva / presentation)

| Where | What it shows |
|---|---|
| Website → **Step by step** tab | Type any text (e.g. `abracadabra`) and click through the 6 steps: frequency count → **every min-heap merge, animated** (orange = the two lightest nodes, green = the new parent) → tree with 0/1 edges and tree vs. canonical codes → the bit stream → the `.huf` bytes coloured by header field → decoding and CRC check. Arrow keys move between steps. |
| `START.bat` → **2** (or `huffman demo "text" --pause`) | The same 7 steps printed in the terminal, pausing after each one: frequency bars, the priority queue before every merge, the tree drawn sideways, the code table, the encoded bits, a hex dump of the header and decoding. |
| Website → **Compress / Analysis** | Real files: compression ratio, entropy, the full code table and an interactive tree for up to 256 symbols. |
| Website → **Experiments** | All benchmark results as interactive charts. |

---

## 1. Quick start from the command line (Windows)

Requirements: a C++17 compiler (MSYS2 MinGW-w64 `g++`, or Visual Studio 2019+ via CMake) and Python 3.8+ for the experiments (with `matplotlib` for figures; `Pillow` for the JPEG test files).

```powershell
.\build.bat                    # builds build\huffman.exe, build\huffman_server.exe, build\test_huffman.exe
.\build\test_huffman.exe       # run the unit tests (21 tests)
.\run_server.bat               # opens http://localhost:8080
```

To run the experiments (writes `benchmarks/results/`, which the **Experiments** tab of the website reads):

```powershell
python benchmarks\run_benchmarks.py             # full suite (~5–10 min)
python benchmarks\run_benchmarks.py --quick     # files up to 1 MB only (~1 min)
```

> **Windows note:** if *Smart App Control / Application Control* says it "has blocked this file" right after a build, wait a few minutes and try again. Windows checks the reputation of new, unsigned executables. You can also use the prebuilt binaries in `build/`.

### Windows with Smart App Control (WSL route)

If Windows blocks the freshly built `.exe` files, build and run the Linux version inside WSL instead. It needs `g++` (`sudo apt install g++`) or the Zig compiler in `~/zig-linux-x86_64-0.13.0`:

```powershell
wsl -d Ubuntu -e bash ./build-wsl.sh                       # builds build-linux/
wsl -d Ubuntu -e ./build-linux/test_huffman                # unit tests
wsl -d Ubuntu -e bash ./run_server_wsl.sh                  # then open http://localhost:8080
wsl -d Ubuntu -e bash ./benchmarks/run_wsl.sh --runs 5     # experiments
```

### Linux / macOS

```sh
./build.sh && ./build/test_huffman && ./run_server.sh
python3 benchmarks/run_benchmarks.py
```

### CMake (any platform, including Visual Studio)

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build
```

---

## 2. Command-line tool

```
huffman compress   <input> [output.huf]          compress a file (streaming)
huffman decompress <input.huf> [output]          restore the original file
huffman verify     <original> <file.huf>         decompress in memory and compare byte-by-byte
huffman info       <file.huf>                    show the .huf header
huffman analyze    <input> [--top N]             entropy, code table, statistics
huffman bench      <input> [--runs N]            timed benchmark (both decoders + RLE baseline)
huffman demo       ["text" | --file F] [--pause] step-by-step walkthrough of the algorithm

Options: --decoder table|tree   --runs N   --top N   --json   -q
```

Example:

```text
> huffman compress book.txt
✔ Compressed  book.txt  →  book.txt.huf

  Original size          1.00 MB  (1048576 B)
  Compressed size        522.72 KB  (535264 B)
  Header (canonical)     119 B  vs 2069 B for a raw frequency table
  Compression ratio      0.5105
  Space saved            48.95%
  Unique symbols         66
  Entropy                4.0529 bits/symbol
  Avg. code length       4.0828 bits/symbol
  Coding efficiency      99.27%
  Longest code           17 bits
  Time                   6.26 ms  (167.6 MB/s)
  CRC-32                 11E9AFBD
```

Every command accepts `--json` for machine-readable output. The benchmark scripts use this.

---

## 3. Web interface

| Tab | What it shows |
|---|---|
| **Step by step** | Type a short text and click through counting, every heap merge (animated forest of trees), tree codes vs. canonical codes, the bit stream, the `.huf` bytes and decoding |
| **Compress** | Drag-and-drop or one-click samples, upload progress, space-saved ring, ratio, timing, throughput, entropy, efficiency, header size, CRC-32 verification badge, download button, and a size comparison against the entropy bound and RLE |
| **Analysis** | Byte-frequency histogram, entropy vs. average code length gauge, code-length distribution, bits contributed per symbol, an **interactive canonical Huffman tree** (pan, zoom, hover a leaf to trace its code, search), and a sortable, filterable **code table** with CSV export |
| **Experiments** | Key findings, savings by category vs. gzip / bzip2 / xz / RLE, entropy-limit scatter, throughput vs. size, small-file header overhead, decoder comparison, memory scaling, speed/compression trade-off, full results table |
| **How it works** | The algorithm, theory (Shannon entropy, H ≤ L < H + 1), complexity, and the `.huf` file format |

It supports light and dark themes, works on mobile, and needs no CDN: charts and the tree viewer are hand-written SVG, so the demo also runs offline.

REST API (used by the page, usable with `curl`):

| Method | Endpoint | Description |
|---|---|---|
| GET | `/api/health` | status and version |
| POST | `/api/compress?name=F` | body = raw file → JSON stats + analysis + tree + download id |
| POST | `/api/decompress?name=F` | body = `.huf` file → JSON stats + download id |
| GET | `/api/download/<id>` | the resulting file |
| GET | `/api/benchmarks` | experiment results JSON |

### Vercel deployment

The Vercel adapter runs the bundled Linux C++ server behind a Node function, while Vercel serves the static web files. The hosted demo accepts files up to 4 MB per request; the standalone C++ server keeps its normal larger limits.

---

## 4. Engineering highlights

| Feature | Why it matters |
|---|---|
| **Byte-level alphabet (256 symbols)** | Works on any file type, not only text |
| **Min-heap of `std::unique_ptr<Node>`** | O(k log k) tree construction, no leaks, exception-safe |
| **Canonical Huffman codes** | The header stores only code lengths (53 + k bytes instead of 2 069), and decoding can be table-driven |
| **Two decoders** | Classic bit-by-bit tree walk, and an 11-bit lookup table plus canonical fallback (3.2× faster on average) |
| **Streaming two-pass design** | 1 MiB buffers. Memory stays constant (a few MB) for files of any size |
| **32-bit length limiting** | Adversarial (Fibonacci) frequencies cannot overflow the code word |
| **CRC-32 integrity check** | Proves the round trip is lossless, and detects corruption |
| **Input validation** | Bad magic number or version, Kraft violation, truncation and CRC mismatch are rejected with clear errors, not crashes |
| **Single-symbol optimisation** | Entropy 0 means no payload: 1 MB of `A` compresses to 54 bytes |
| **Zero dependencies** | Even the HTTP server is written from scratch on Winsock / POSIX sockets |

### `.huf` file format (little-endian)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | magic `HUF1` |
| 4 | 1 | version (1) |
| 5 | 1 | flags (bit 0 length-limited, bit 1 single-symbol) |
| 6 | 8 | original size |
| 14 | 4 | CRC-32 of the original data |
| 18 | 1 | padding bits in the last byte |
| 19 | 2 | k = number of distinct bytes |
| 21 | 32 | presence bitmap (256 bits) |
| 53 | k | code length of each present byte |
| 53 + k | … | payload: canonical codes, packed MSB-first |

---

## 5. Project layout

```
huffman-project/
├── src/
│   ├── huffman.hpp / huffman.cpp   engine: frequencies, tree, canonical codes, encode/decode
│   ├── bitio.hpp                   BitWriter / BitReader (64-bit bit buffer)
│   ├── stream.hpp                  ByteSource / ByteSink (file + memory, streaming)
│   ├── crc32.hpp                   CRC-32 (slicing-by-8)
│   ├── rle.hpp                     RLE baseline for comparison
│   ├── json.hpp, report.hpp        JSON output, statistics, peak-memory measurement
│   ├── main_cli.cpp                command-line tool + benchmark harness
│   ├── http.hpp / http.cpp         minimal HTTP/1.1 server
│   └── server.cpp                  REST API + static file server
├── web/                            index.html, style.css, app.js, charts.js, tree.js, samples/
├── tests/test_huffman.cpp          unit + property tests
├── benchmarks/
│   ├── generate_dataset.py         reproducible test corpus (seeded, no downloads)
│   ├── run_benchmarks.py           experiment runner → results.json / .csv / RESULTS.md / figures
│   └── results/                    measured results and figures
├── report/REPORT.md                capstone report
├── CMakeLists.txt, build.bat, build.sh, run_server.bat, run_server.sh
└── README.md
```

---

## 6. Results at a glance

Measured on an Intel Core i5-12450H (WSL2, 5 runs per measurement). See [`benchmarks/results/RESULTS.md`](benchmarks/results/RESULTS.md) for every table and [`report/REPORT.md`](report/REPORT.md) for the discussion.

| Finding | Number |
|---|---|
| Space saved on text and structured data (1 MB) | **36–49%** (English text 48.95%) |
| Space saved on DNA, better than gzip, bzip2 and xz | **72.2%** |
| Mean coding efficiency H / L over all files | **98.9%** of the entropy limit |
| Random, ZIP and JPEG data | ≈ 0% (incompressible, as entropy predicts) |
| Compression throughput (10 MB files) | **150–285 MB/s**, 8–48× faster than gzip -6 |
| Table decoder vs. tree walk | **3.2× faster** on average |
| Peak memory, 1 KB → 100 MB files | **constant ~3.7 MB** (streaming) |
| 1 MB of one repeated byte | **54 bytes** |
| Round trips verified lossless | **60 / 60** files, 21 / 21 unit tests |

The key insight: Huffman reaches the entropy of the *byte distribution* almost perfectly, but gzip, bzip2 and xz win on text because they also exploit repeated *strings*. That is exactly why DEFLATE combines LZ77 **with** Huffman coding.
