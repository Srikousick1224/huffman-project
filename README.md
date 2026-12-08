<div align="center">
  <h1>Huffman Lab</h1>
  <p><strong>Compress a file. See every step. Verify every bit.</strong></p>
  <p>A hands-on lossless compression lab powered by a real C++17 engine.</p>
  <p><strong><a href="https://huffman-project-nu.vercel.app">Visit the live website ↗</a></strong><br><code>https://huffman-project-nu.vercel.app</code></p>
  <p>
    <a href="https://huffman-project-nu.vercel.app"><img src="https://img.shields.io/badge/TRY%20IT%20LIVE-Open%20the%20demo-625DF5?style=for-the-badge&logo=vercel&logoColor=white" alt="Open the live demo"></a>
    <img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++17">
    <img src="https://img.shields.io/badge/Algorithm-Canonical%20Huffman-845EF7?style=for-the-badge" alt="Canonical Huffman coding">
    <img src="https://img.shields.io/badge/Round%20trip-CRC--32%20verified-159B80?style=for-the-badge" alt="CRC-32 verified round trip">
  </p>
  <p>
    <a href="#quick-start">Quick start</a> ·
    <a href="#explore-the-lab">Explore the lab</a> ·
    <a href="#benchmark-highlights">Benchmark results</a> ·
    <a href="report/REPORT.md">Read the project report</a>
  </p>
</div>

<p align="center">
  <a href="https://huffman-project-nu.vercel.app">
    <img src="docs/huffman-ui.png" alt="Screenshot of the live Huffman Lab interface with compression controls and analysis panel." width="100%">
  </a>
</p>
<p align="center"><sub>Live interface preview · click the image to open the website</sub></p>

## A complete compression lab

Huffman Lab is a working compressor and an interactive way to understand why it works. Drop in a file, follow the algorithm from frequency counts to encoded bits, inspect the generated <code>.huf</code> format, and confirm the recovered output with CRC-32.

| What you can do | What you can see |
|---|---|
| Compress and restore real files | Size, entropy, code lengths, throughput, and integrity checks |
| Learn the algorithm step by step | Every min-heap merge, the tree, canonical codes, and the bitstream |
| Explore what changed the result | A byte histogram, searchable code table, and interactive tree |
| Reproduce the measurements | Scripts, source datasets, raw results, and benchmark figures |

## Benchmark highlights

These measurements come from five runs on a 12th Gen Intel Core i5-12450H under WSL2. They are tied to that machine and corpus; the linked results include the full methodology and tables.

<table>
  <tr>
    <td align="center"><strong>48.95%</strong><br>space saved on 1 MB English text</td>
    <td align="center"><strong>72.18%</strong><br>space saved on DNA data</td>
    <td align="center"><strong>98.9%</strong><br>mean efficiency vs. byte entropy</td>
    <td align="center"><strong>3.74 MB</strong><br>peak memory on a 100 MB input</td>
  </tr>
</table>

<p align="center">
  <img src="benchmarks/results/figures/fig1_savings_by_category.png" alt="Measured space savings for Huffman, gzip, bzip2, xz, and RLE across 11 file categories." width="100%">
</p>

The comparison is intentionally honest: Huffman captures byte frequencies, while gzip, bzip2, and xz also exploit repeated strings. Those dictionary compressors usually win on natural text. Huffman shines when the symbol distribution is skewed, and it has very little to save in already-compressed or random data.

<details>
  <summary><strong>More results: throughput, entropy, decoders, and memory</strong></summary>
  <p align="center"><img src="benchmarks/results/figures/fig2_entropy_vs_length.png" alt="Measured average Huffman code length against Shannon entropy." width="88%"></p>
  <p align="center"><img src="benchmarks/results/figures/fig3_throughput_vs_size.png" alt="Compression and decompression throughput by English-text input size." width="88%"></p>
  <p align="center"><img src="benchmarks/results/figures/fig6_memory.png" alt="Streaming compression and decompression peak memory remains nearly constant from 1 KB to 100 MB." width="88%"></p>
  <p>At 10 MB, the table-driven decoder reached 3.37× the throughput of the bit-by-bit tree decoder on English text. A 1 MB single-symbol file encodes to 54 bytes. The complete benchmark report includes raw tables and the remaining figures.</p>
</details>

## Explore the lab

The <a href="https://huffman-project-nu.vercel.app">live demo</a> is ready in your browser. No install or account is needed.

| View | Try it |
|---|---|
| <strong>Compress</strong> | Drop a file or choose a bundled sample. Review the size change, code table, timing, and CRC-32 round-trip check, then download the <code>.huf</code> file. |
| <strong>Step by step</strong> | Enter a short string such as <code>abracadabra</code>. Move through frequency counting, animated heap merges, the Huffman tree, canonical codes, the bitstream, and decoding. |
| <strong>Analysis</strong> | Search the canonical tree, hover a leaf to trace its code, filter and sort the code table, or export the table as CSV. |
| <strong>Experiments</strong> | Explore measured results across 11 data categories and input sizes from 1 KB to 100 MB. |
| <strong>How it works</strong> | Review the entropy bound, algorithm complexity, and the <code>.huf</code> file layout. |

The interface includes light and dark themes, adapts to mobile, and draws its charts and trees with SVG without a CDN.

## How it works

<p align="center">
  <img src="docs/huffman-hero.svg" alt="Illustration of byte frequencies becoming a Huffman tree, canonical codes, and a bitstream." width="92%">
</p>
~~~mermaid
flowchart LR
    F[Input file] --> E[Frequency count]
    E --> H[Min-heap tree]
    H --> C[Canonical codes]
    C --> B[Bit-packed .huf file]
    B --> D[Decode and verify]
    D --> O[Original bytes restored]
    D --> CRC[CRC-32 check]
~~~

The core supports all 256 byte values, uses a length-limited canonical code, and can decode with either a bit-by-bit tree walk or a faster table-driven decoder. The CLI streams files with bounded memory. The browser visualizes the same C++ engine used by the command-line tool.

## Quick start

### Try it online

Open **[huffman-project-nu.vercel.app](https://huffman-project-nu.vercel.app)** and use a sample file or drag in your own. The hosted demo accepts uploads up to 4 MB per request.

### Run on Windows

Clone the public repository, then double-click <code>START.bat</code> for the launcher menu. To build from source, install a C++17 compiler such as MSYS2 MinGW-w64, then run:

~~~powershell
git clone https://github.com/Srikousick1224/huffman-project.git
cd huffman-project
.\build.bat
.\build\test_huffman.exe
.\run_server.bat
~~~

The local server opens at <code>http://localhost:8080</code>. <code>START.bat</code> also includes a step-by-step terminal demo, file compression and decompression, tests, and the experiment runner.

### Run on Linux or macOS

With a C++17 compiler and Python 3 available:

~~~sh
git clone https://github.com/Srikousick1224/huffman-project.git
cd huffman-project
./build.sh
./build/test_huffman
./run_server.sh
~~~

The server runs at <code>http://localhost:8080</code>.

### Build with CMake

~~~sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build
~~~

## Command-line toolkit

The <code>huffman</code> executable can compress, restore, verify, inspect, analyze, and benchmark files. Run it from <code>build/</code> or add it to your <code>PATH</code> (the Windows build is <code>build/huffman.exe</code>):

~~~text
huffman compress   <input> [output.huf]
huffman decompress <input.huf> [output]
huffman verify     <original> <file.huf>
huffman info       <file.huf>
huffman analyze    <input> [--top N]
huffman bench      <input> [--runs N]
huffman demo       ["text" | --file F] [--pause]
~~~

For example:

~~~sh
huffman compress book.txt
huffman verify book.txt book.txt.huf
huffman analyze book.txt --top 10
huffman decompress book.txt.huf
~~~

Use <code>--json</code> for machine-readable command output. Run <code>huffman --help</code> for the full option list.

## Engineering highlights

- **Canonical Huffman coding** — store code lengths in the header and reconstruct the codes deterministically.
- **Streaming two-pass encoder** — process large files with bounded memory instead of loading them whole.
- **Two decoders** — compare a clear tree walk with a table-driven canonical decoder.
- **32-bit code-length limit** — handle adversarial frequency distributions without overflowing a code word.
- **CRC-32 integrity check** — detect corruption and prove that a round trip restored the original bytes.
- **Input validation** — reject malformed headers, invalid code lengths, truncated streams, and checksum mismatches.
- **Dependency-free core and UI** — standard C++17 for the engine; the browser UI draws its own charts and tree.

## API and hosted deployment

The standalone C++ server exposes JSON analysis endpoints and file downloads. On Vercel, stateless download endpoints return the file in the same request, which suits serverless execution.

| Method | Endpoint | Description |
|---|---|---|
| <code>GET</code> | <code>/api/health</code> | Server status and version |
| <code>POST</code> | <code>/api/compress?name=F</code> | Raw file body → compression stats, analysis, and a download id |
| <code>POST</code> | <code>/api/decompress?name=F</code> | <code>.huf</code> body → decompression stats and a download id |
| <code>GET</code> | <code>/api/download/&lt;id&gt;</code> | Download the result from the standalone server |
| <code>POST</code> | <code>/api/compress/download?name=F</code> | Compress and return a <code>.huf</code> file in one request |
| <code>POST</code> | <code>/api/decompress/download?name=F.huf</code> | Decompress and return the restored file in one request |
| <code>GET</code> | <code>/api/benchmarks</code> | Read the committed experiment results |

The public demo is hosted at **[huffman-project-nu.vercel.app](https://huffman-project-nu.vercel.app)**. Vercel requests are limited to 4 MB; the local server keeps its separate upload limit.

## Reproduce the experiments

The corpus generator is seeded and does not download datasets. The full suite compares Huffman with gzip, bzip2, xz/LZMA, and RLE across text, source code, structured data, DNA, binary, image, archive, and random inputs.

~~~sh
python3 benchmarks/generate_dataset.py
python3 benchmarks/run_benchmarks.py --quick
~~~

Run the full benchmark suite with:

~~~sh
python3 benchmarks/run_benchmarks.py
~~~

The full run includes scaling measurements up to 100 MB and takes about 5–10 minutes. It needs Python 3 and a built Huffman CLI. The scripts use Python standard-library gzip, bzip2, and xz implementations; Pillow adds the generated JPEG sample, and Matplotlib is needed to regenerate the figures. Results are written under <code>benchmarks/results/</code>.

- **[Full benchmark tables and methodology](benchmarks/results/RESULTS.md)**
- **[Capstone project report](report/REPORT.md)**

## Project structure

~~~text
huffman-project/
├── api/                        Vercel adapter for the C++ server
├── benchmarks/
│   ├── generate_dataset.py     Seeded reproducible corpus
│   ├── run_benchmarks.py       Compression experiments
│   └── results/                Tables, raw data, and figures
├── docs/huffman-hero.svg       README illustration
├── report/REPORT.md            Project report
├── src/                        Huffman engine, CLI, and HTTP server
├── tests/                      Unit and property tests
├── web/                        Browser interface and bundled samples
├── CMakeLists.txt
├── START.bat                   Windows launcher menu
├── build.bat / build.sh
└── run_server.bat / run_server.sh
~~~

## The <code>.huf</code> format

Version 1 stores a compact header followed by canonical Huffman bits packed most-significant-bit first.

<details>
  <summary><strong>Header layout (little-endian fields)</strong></summary>

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 bytes | Magic: <code>HUF1</code> |
| 4 | 1 byte | Version |
| 5 | 1 byte | Flags |
| 6 | 8 bytes | Original size |
| 14 | 4 bytes | CRC-32 of original bytes |
| 18 | 1 byte | Padding bits in the final byte |
| 19 | 2 bytes | Number of distinct byte values |
| 21 | 32 bytes | Presence bitmap for all 256 byte values |
| 53 | <code>k</code> bytes | Code length for each present byte |
| <code>53 + k</code> | Remaining bytes | Encoded payload |

</details>

---

<div align="center">
  <strong>Built to make a classic algorithm tangible.</strong><br>
  <a href="https://huffman-project-nu.vercel.app">Open the live Huffman Lab →</a> ·
  <a href="benchmarks/results/RESULTS.md">Explore the measurements</a> ·
  <a href="report/REPORT.md">Read the report</a>
</div>