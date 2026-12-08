# File Compression Using Huffman Coding with Experimental Performance Evaluation

**Capstone Project Report** · Data Structures and Algorithms (DSA-0115)

---

## Abstract

This project designs, implements and evaluates a lossless file compressor based on **Huffman coding**. The engine is written in standard C++17 with no external libraries. It works on raw bytes, so it accepts any file type. It uses **canonical Huffman codes** to keep the header small (53 + k bytes for k distinct byte values), **streams** files in two passes with constant memory, **limits code lengths** to 32 bits, and verifies every round trip with **CRC-32**. Two decoders are implemented and compared: the textbook bit-by-bit tree walk and a table-driven canonical decoder. The engine is exposed through a command-line tool and through a web application, which a small C++ HTTP server connects to the same library.

An experimental evaluation over a reproducible corpus of 11 file categories (text, source code, CSV, JSON, XML, logs, DNA, skewed binary, JPEG, ZIP, random), 5 sizes from 1 KB to 10 MB, 100 MB scaling runs and 3 edge cases measures compression ratio, space savings, throughput, peak memory and closeness to the Shannon entropy bound. It compares the results with gzip, bzip2, xz (LZMA) and run-length encoding. All 60 benchmark files are reproduced losslessly. Mean coding efficiency is **98.9%** of the entropy limit. Text and structured data shrink by 36–49%, DNA by 72% (better than gzip, bzip2 and xz), and random or already-compressed data cannot be compressed. Compression runs at 150–285 MB/s (8–48× faster than gzip). The table decoder is 3.2× faster than the tree walk, and peak memory stays constant at 3.7 MB from 1 KB to 100 MB. The results confirm Shannon's bound H ≤ L < H + 1 experimentally. They also show the main limitation of order-0 Huffman coding: it cannot exploit repeated strings, which is where LZ77-based tools gain their advantage.

---

## 1. Introduction and problem statement

Storage and bandwidth are finite, and many files contain statistical redundancy: in English text the letter *e* and the space character are far more common than *q* or *z*, yet a plain file spends 8 bits on each. **Lossless compression** removes this redundancy so that the original data can be restored *exactly*.

**Problem statement.** Build a lossless file compressor based on Huffman coding that:

1. compresses and decompresses *any* file (text or binary) correctly, including edge cases (empty files, files with a single distinct byte, very large files, corrupted input);
2. is efficient in time (O(n) passes over the data) and memory (independent of file size);
3. offers a usable interface: a command-line tool and a web application with visualisations of the algorithm;
4. is **evaluated experimentally**: how close does it get to the theoretical limit, how fast is it, how does file type and size affect it, and how does it compare with widely used compressors?

**Objectives.** (O1) a correct, robust C++ implementation; (O2) a compact, self-describing file format; (O3) a web front end that calls the real C++ engine; (O4) a reproducible benchmark methodology and an analysis of the results.

---

## 2. Background and literature review

### 2.1 Information theory

Shannon (1948) defined the **entropy** of a discrete source X with symbol probabilities p(x):

> H(X) = − Σₓ p(x) log₂ p(x)  bits per symbol

His *source coding theorem* states that no lossless symbol code can use fewer than H bits per symbol on average. It also states that an optimal prefix code achieves an average length **L** with **H ≤ L < H + 1**. For bytes, 0 ≤ H ≤ 8. H = 8 means all 256 values are equally likely, and such data is incompressible by any symbol code.

### 2.2 Huffman coding

Huffman (1952) gave a greedy algorithm that builds an **optimal prefix code** for known symbol frequencies:

1. create a leaf for every symbol, weighted by its frequency;
2. repeatedly remove the two lightest trees and join them under a new parent whose weight is their sum;
3. when one tree remains, label left edges 0 and right edges 1; the path from the root to a leaf is that symbol's code.

Its optimality follows from an exchange argument: the two least frequent symbols can always be siblings at the deepest level of some optimal tree (Cormen et al., *Introduction to Algorithms*, §16.3). Because no code is a prefix of another, the bit stream can be decoded without separators.

### 2.3 Canonical Huffman codes

Many different trees share the same multiset of code *lengths* and are equally optimal. A **canonical** code (Schwartz & Kallick, 1964) assigns codes in order of (length, symbol): the first code is all zeros, and each next code is `(previous + 1) << (len − prevLen)`. Only the lengths need to be transmitted, and the decoder can rebuild the code exactly. DEFLATE (zip, gzip, PNG), JPEG and bzip2 all store their Huffman tables this way.

### 2.4 Related compressors used for comparison

| Tool | Method | Models |
|---|---|---|
| RLE | run-length encoding | runs of identical bytes |
| gzip (DEFLATE) | LZ77 (32 KB window) + Huffman | repeated strings, then symbol frequencies |
| bzip2 | Burrows–Wheeler transform + MTF + Huffman | context (sorted rotations) |
| xz / 7-Zip | LZMA: LZ77 with a large dictionary + range coding | long repeats + adaptive context modelling |

Huffman coding alone is an **order-0** model: it sees each byte independently. The comparison therefore shows how much additional redundancy lies in *patterns* rather than in single-symbol frequencies.

---

## 3. System design

### 3.1 Architecture

```
┌──────────────────────┐   HTTP/JSON   ┌────────────────────────┐   C++ calls   ┌───────────────────────┐
│  Browser (HTML/CSS/JS)│ ───────────► │ huffman_server (C++17)  │ ────────────► │ Huffman engine         │
│  upload, charts, tree │ ◄─────────── │ REST API + static files │ ◄──────────── │ (huffman.hpp/.cpp)     │
└──────────────────────┘               └────────────────────────┘               └───────────────────────┘
                                                                                   ▲
                               huffman (CLI)  ── compress / decompress / bench ────┘
                               run_benchmarks.py ── drives the CLI, compares gzip/bzip2/xz
```

The engine is a library with **no knowledge of files or sockets**: it reads from an abstract `ByteSource` and writes to a `ByteSink`. File-backed implementations stream through fixed 1 MiB buffers, and memory-backed ones serve the web server. The CLI, the server and the unit tests all link the same library, so the website demonstrates exactly the code that is benchmarked.

### 3.2 Data structures

| Structure | Used for | Notes |
|---|---|---|
| `uint64_t freq[256]` (×4 interleaved) | frequency table | 4 tables reduce store-to-load stalls on runs |
| min-heap of `std::unique_ptr<Node>` (`std::push_heap`/`pop_heap`) | Huffman tree construction | `priority_queue::top()` is const, so the nodes could not be moved out of it |
| binary tree of `Node{freq, order, symbol, left, right}` | code lengths | the `order` field makes tie-breaking deterministic |
| `CodeBook{codes[256], lengths[256]}` | encoding | code value plus length per byte |
| 2¹¹-entry lookup table + per-length `firstCode/count/firstIndex` | fast decoding | canonical property |
| flat array trie | tree-walk decoding | baseline decoder |
| 64-bit bit accumulator | `BitWriter` / `BitReader` | MSB-first packing with 32-bit peek |

### 3.3 File format (`.huf`)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | magic number `HUF1` |
| 4 | 1 | format version (1) |
| 5 | 1 | flags: bit 0 = lengths were limited, bit 1 = single-symbol input |
| 6 | 8 | original size (bytes) |
| 14 | 4 | CRC-32 of the original data |
| 18 | 1 | padding bits in the final byte |
| 19 | 2 | k = number of distinct byte values |
| 21 | 32 | presence bitmap (bit *i* set ⇔ byte value *i* occurs) |
| 53 | k | code length of each present byte, in increasing byte order |
| 53 + k | … | payload: canonical codes packed MSB-first |

**Header size: 53 + k bytes** (21 for an empty file). A naïve design that stores the 256 × 64-bit frequency table needs 2 069 bytes. That is 7 to 39 times more, and on small files it decides whether compression helps at all (§5.4).

### 3.4 Algorithms and complexity

Let *n* be the file size and *k ≤ 256* the number of distinct bytes.

| Step | Algorithm | Time | Space |
|---|---|---|---|
| Pass 1 | count frequencies + CRC-32 (slicing-by-8) | O(n) | O(1) + 1 MiB buffer |
| Tree | greedy merge on a binary min-heap | O(k log k) | O(k) |
| Length limiting | halve frequencies and rebuild while depth > 32 | O(k log k) per round, rarely needed | O(k) |
| Canonical codes | sort by (length, symbol) | O(k log k) | O(k) |
| Pass 2 | table lookup + bit packing per byte | O(n) | O(1) + buffers |
| Decode (tree) | one branch per bit | O(n · L̄) | O(k) |
| Decode (table) | one lookup per symbol for codes ≤ 11 bits | O(n) amortised | O(2¹¹) |

Overall compression is **O(n + k log k) ⊆ O(n log k)**, and memory does not depend on *n*.

### 3.5 Edge cases and robustness

| Situation | Handling |
|---|---|
| Empty file | 21-byte header, no symbols, no payload |
| One distinct byte value | entropy = 0, so **no payload** is written; the decoder repeats the symbol *originalSize* times |
| Fibonacci-like frequencies (tree depth up to 255) | code lengths limited to 32 bits by frequency rescaling (flag bit 0) |
| Very large files | two streaming passes with 1 MiB buffers; 64-bit sizes |
| Input changes between passes | detected (byte count mismatch) |
| Not a `.huf` file / wrong version | rejected via magic number / version byte |
| Corrupted code-length table | Kraft inequality checked while rebuilding the codes |
| Truncated payload | bit reader detects over-run |
| Flipped bits in the payload | invalid code detected, or CRC-32 mismatch |
| CLI failure mid-way | the partial output file is deleted |

---

## 4. Implementation

The implementation is about 2 900 lines of C++17 (including tests) and 1 600 lines of HTML/CSS/JavaScript, with no third-party code.

### 4.1 Engine (`src/huffman.cpp`)

**Tree construction with smart pointers.**

```cpp
std::vector<std::unique_ptr<Node>> heap;          // min-heap on (freq, order)
...
while (heap.size() > 1) {
    std::pop_heap(heap.begin(), heap.end(), MinHeapCmp{});
    NodePtr a = std::move(heap.back()); heap.pop_back();
    std::pop_heap(heap.begin(), heap.end(), MinHeapCmp{});
    NodePtr b = std::move(heap.back()); heap.pop_back();
    auto parent = std::make_unique<Node>();
    parent->freq  = a->freq + b->freq;
    parent->left  = std::move(a);
    parent->right = std::move(b);
    heap.push_back(std::move(parent));
    std::push_heap(heap.begin(), heap.end(), MinHeapCmp{});
}
```

Ownership is explicit, so the tree is freed automatically even if an exception occurs. There is no `new`/`delete` anywhere in the project.

**Canonical code assignment.**

```cpp
code = (i == 0) ? 0 : (code + 1) << (len - prevLen);
if (code >> len) throw HuffmanError("Kraft inequality violated");
```

The same function validates headers read from disk: if the lengths cannot form a prefix code, the code value overflows its length and the file is rejected.

**Table-driven decoding.** For every code of length L ≤ 11, all 2^(11−L) table entries that start with that code map to (symbol, L). Decoding a symbol is then `peek(11)`, one lookup and `consume(L)`. Longer codes, which are rare by construction, use the canonical property: codes of length L are the consecutive integers starting at `firstCode[L]`.

### 4.2 Bit I/O (`src/bitio.hpp`)

`BitWriter` shifts each code into a 64-bit accumulator and emits whole bytes. `BitReader` keeps at least 57 bits buffered so that `peek(n)` for n ≤ 32 never needs a branch on the stream. Past the end of the data it supplies zero bits, and the decoder stops at exactly *originalSize* symbols.

### 4.3 Command-line tool (`src/main_cli.cpp`)

The commands are `compress`, `decompress`, `verify`, `info`, `analyze` and `bench`. Each has human-readable coloured output and `--json` for scripts. `bench` loads the file once and times *N* in-memory compress/decompress cycles with both decoders. It reports the mean, standard deviation, minimum and maximum, checks byte-for-byte equality, and adds an RLE baseline.

**Teaching mode.** `huffman demo "abracadabra" --pause` runs the real engine on a short text and prints each stage, pausing after each: the frequency table; the priority queue before **every merge**, recorded by an optional `MergeTrace` that `buildCodeLengths` fills while it builds the tree; the tree drawn sideways; tree codes vs. canonical codes; the bit stream; an annotated hex dump of the `.huf` header; and the verified decoding. The trace comes from the production tree-building function itself, not from a separate re-implementation.

### 4.4 Web server (`src/http.cpp`, `src/server.cpp`)

The server is a minimal HTTP/1.1 implementation on Winsock/POSIX sockets, with one thread per connection, `Content-Length` bodies, an upload limit, and path-traversal protection for static files. `/api/explain` returns the same step-by-step walkthrough as JSON for the website's *Step by step* tab. The `/api/compress` handler analyses the upload, compresses it, decompresses it again to verify, and returns JSON. The JSON holds the statistics, the full code table and the canonical tree with subtree weights. The output is kept in a bounded in-memory store for download.

### 4.5 Web front end (`web/`)

The front end is a single-page application in plain HTML/CSS/JS. Charts (bar, line, scatter, with tooltips) and the tree viewer (pan, zoom, path highlighting, search) are custom SVG code, so the page works offline. The *Step by step* tab animates the min-heap merges as a growing forest of trees (the two nodes about to be merged in orange, the new parent in green). It colours the `.huf` bytes by header field. Light and dark themes are implemented with CSS custom properties.

### 4.6 Testing (`tests/test_huffman.cpp`)

21 automated tests, all passing:

- **Bit I/O**: 5 000 random codes of width 1–32 written and read back with tiny buffers (stress-tests buffer boundaries); padding.
- **CRC-32**: standard check value `CBF43926`, incremental updates.
- **Code properties**: Kraft equality Σ2^(−Lᵢ) = 1 and prefix-freeness on 50 random distributions; **H ≤ L < H + 1** on 40 distributions; the CLRS textbook example (224 bits).
- **Edge cases**: empty input, a single byte, 1 MB of one byte (header only), two symbols (exactly 1 bit/symbol), uniform 256 symbols (exactly 8 bits/symbol), Fibonacci frequencies (length limiting), codes longer than 11 bits (slow decoding path).
- **Property tests**: 300 random inputs (random sizes, alphabets and skew), both decoders.
- **Streaming**: a 3.5 MB file through the file API, crossing several 1 MiB chunk boundaries.
- **Corruption**: bad magic number, bad version, truncated header and payload, flipped payload bits, Kraft-violating length table.

---

## 5. Experimental setup and results

### 5.1 Methodology

**Test corpus.** `benchmarks/generate_dataset.py` builds every file from a fixed random seed, so the experiment can be reproduced exactly with no downloads:

| Category | Kind | How it is generated |
|---|---|---|
| English text | text | Zipf-distributed English words with punctuation, sentences and chapters |
| C++ source code | text | this project's own source files, concatenated |
| CSV records | structured | employee table (names, e-mails, cities, salaries, dates) |
| JSON documents | structured | order records with nested objects and arrays |
| XML catalog | structured | book catalog with nested elements |
| Server logs | structured | timestamped HTTP access-log lines |
| DNA sequence | structured | FASTA file, A/C/G/T with skewed base frequencies |
| Skewed binary | binary | geometrically distributed byte values (like sensor deltas) |
| JPEG image | already compressed | real JPEG files encoded by Pillow (quality 90) |
| ZIP archive | already compressed | real DEFLATE-compressed ZIP of text and CSV |
| Random bytes | random | uniform random bytes |
| Edge cases | edge | empty file, 1 MB of a single byte, Fibonacci-distributed bytes |

**Sizes.** 1 KB, 10 KB, 100 KB, 1 MB and 10 MB for every category, plus 100 MB for English text and random bytes (scaling): **60 files** in total.

**Metrics.** Compression ratio = compressed / original; space savings = 1 − ratio; compression and decompression time (`std::chrono::steady_clock`, in memory, so disk I/O is excluded); throughput in MB/s (10⁶ B/s); peak memory (the process's peak resident set, measured on the streaming file-to-file CLI); Shannon entropy H against the achieved average code length L and the efficiency H/L; and lossless verification (byte-by-byte comparison plus CRC-32).

**Repetitions.** Every Huffman measurement is the mean of **5 runs** (2 runs for 100 MB). Standard deviations are reported in Table 3 and in `results.csv`.

**Baselines.** gzip -6 (DEFLATE), bzip2 -9 and xz -6 (LZMA, the algorithm of 7-Zip) through Python's `zlib`, `bz2` and `lzma` modules. These wrap the same C libraries the command-line tools use. RLE (PackBits) is implemented in C++ in `src/rle.hpp`.

**Machine.** 12th Gen Intel Core i5-12450H (12 logical cores), 16 GB RAM, Ubuntu on WSL2 (Linux 6.18), C++17 compiled with Zig/Clang `-O2`, single-threaded. The complete suite ran in 8.5 minutes. Raw data: `benchmarks/results/results.json` and `results.csv`; tables: `RESULTS.md`; graphs: `figures/`.

### 5.2 Compression by file category (RQ1: which data does Huffman compress well?)

**Table 1 - Space savings at 1 MB (higher is better)**

| Category | Entropy H (bits/B) | Huffman L | Efficiency H/L | **Huffman** | gzip -6 | bzip2 -9 | xz -6 | RLE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| English text | 4.053 | 4.083 | 99.27% | **48.95%** | 66.22% | 75.28% | 71.70% | −1.39% |
| C++ source code | 5.005 | 5.031 | 99.48% | **37.09%** | 74.87% | 93.90% | 97.49% | 7.45% |
| CSV records | 5.046 | 5.077 | 99.39% | **36.53%** | 81.19% | 89.50% | 85.63% | −1.62% |
| JSON documents | 4.666 | 4.703 | 99.20% | **41.20%** | 90.39% | 95.36% | 92.93% | −2.02% |
| XML catalog | 4.815 | 4.850 | 99.28% | **39.37%** | 87.11% | 93.73% | 90.55% | −0.54% |
| Server logs | 5.076 | 5.116 | 99.21% | **36.04%** | 85.04% | 91.21% | 88.87% | −4.96% |
| DNA sequence | 2.050 | 2.225 | 92.16% | **72.18%** | 69.11% | 71.37% | 71.88% | −7.29% |
| Skewed binary | 5.089 | 5.115 | 99.49% | **36.04%** | 31.17% | 30.31% | 34.85% | −3.46% |
| JPEG image | 7.938 | 7.958 | 99.75% | **0.49%** | 4.68% | 5.53% | 4.77% | −0.98% |
| ZIP archive | 7.998 | 8.000 | 99.98% | **−0.03%** | −0.03% | −0.48% | −0.01% | −0.99% |
| Random bytes | 8.000 | 8.000 | 100.00% | **−0.03%** | −0.03% | −0.49% | −0.01% | −0.98% |

![Figure 1](../benchmarks/results/figures/fig1_savings_by_category.png)

*Figure 1 - Space savings by category (1 MB files).*

Observations:

- **Text and structured data compress by 36–49%** with Huffman alone, which matches the 40–60% expected for text. The saving is almost exactly 1 − L/8. For example, English text has H = 4.05 bits, so the best an order-0 code can do is 49.3%, and Huffman reaches 48.95%.
- **The LZ- and BWT-based tools win on text** by a wide margin (66–97%). These files contain repeated *words and fields* (`"status": "shipped"`, `GET /api/…`, `#include`), and LZ77 replaces each repeat with a short back-reference. Huffman codes each byte independently, so it cannot see those repeats.
- **Huffman beats all three general-purpose tools on DNA and skewed binary data** (72.2% vs. at most 71.9%, and 36.0% vs. at most 34.9%). These sources have skewed symbol frequencies but no repeated strings, so dictionary methods have nothing to exploit and pay for their extra overhead.
- **Already-compressed and random data cannot be compressed**: entropy is about 8 bits/byte. Huffman's output grows only by its 309-byte header (−0.03%). bzip2 expands random data more (−0.49%). RLE expands almost every file, because realistic data seldom contains long runs.

### 5.3 How close to the theoretical limit? (RQ2)

![Figure 2](../benchmarks/results/figures/fig2_entropy_vs_length.png)

*Figure 2 - Achieved average code length against Shannon entropy for all files of 1 KB and larger.*

Every point lies on or just above the line L = H and well below L = H + 1, exactly as Shannon's source coding theorem predicts. The **mean coding efficiency is 98.9%**. Every category except DNA stays above 95.9%.

The DNA sequence is the instructive exception (92.2%). With four main symbols of probability 0.3 / 0.2 / 0.2 / 0.3, the ideal code lengths are −log₂ p = 1.74 and 2.32 bits, but Huffman must use whole bits (2 bits each), leaving 0.175 bits/symbol of redundancy. Arithmetic or ANS coding can code fractional bits and would close this gap (§7).

### 5.4 Effect of file size: header overhead (RQ3)

**Table 2 - English text at increasing sizes**

| Size | Compressed (B) | Ratio | Header | Header share of output | Compress MB/s | Decompress MB/s (table) | (tree) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 KB | 605 | 0.5908 | 88 B | 14.55% | 0.7 | 35.1 | 23.4 |
| 10 KB | 5,336 | 0.5211 | 104 B | 1.95% | 5.4 | 71.0 | 22.3 |
| 100 KB | 52,293 | 0.5107 | 115 B | 0.22% | 37.3 | 96.9 | 26.3 |
| 1 MB | 535,264 | 0.5105 | 119 B | 0.02% | 161.1 | 88.6 | 30.4 |
| 10 MB | 5,356,431 | 0.5108 | 119 B | 0.00% | 150.7 | 101.2 | 30.1 |
| 100 MB | 53,578,003 | 0.5110 | 119 B | 0.00% | 143.6 | 92.2 | 26.7 |

![Figure 4](../benchmarks/results/figures/fig4_ratio_vs_size.png)

*Figure 4 - Compression ratio against file size.*

- At **1 KB the header is 14.6% of the output** and the ratio degrades from 0.51 to 0.59. For high-entropy data the effect is worse: **1 KB of random bytes grows by 27.9%** (306-byte header, 253 distinct bytes), and 1 KB of JPEG grows by 20.7%.
- The canonical header pays off here. Storing the raw 256 × 64-bit frequency table (2 069 B) would make *every* 1 KB file larger than the original.
- From 100 KB upwards the ratio is constant (0.511), because the statistics of the source no longer change with size.

### 5.5 Speed (RQ4)

![Figure 3](../benchmarks/results/figures/fig3_throughput_vs_size.png)

*Figure 3 - Throughput against file size (English text).*

**Table 3 - Timing at 10 MB (mean ± standard deviation of 5 runs)**

| Category | Compress (ms) | Decompress, table (ms) | Decompress, tree (ms) | Table speed-up | gzip -6 compress (ms) |
|---|---:|---:|---:|---:|---:|
| English text | 69.6 ± 19.4 | 103.6 ± 16.9 | 348.8 ± 30.5 | 3.37× | 1339.4 |
| C++ source code | 65.3 ± 19.3 | 100.6 ± 11.2 | 417.6 ± 63.4 | 4.15× | 557.9 |
| CSV records | 57.4 ± 23.1 | 94.7 ± 28.2 | 301.9 ± 18.7 | 3.19× | 564.0 |
| JSON documents | 55.9 ± 7.5 | 96.3 ± 12.5 | 283.8 ± 21.7 | 2.95× | 207.4 |
| XML catalog | 50.0 ± 11.5 | 92.3 ± 2.7 | 304.6 ± 21.1 | 3.30× | 204.6 |
| Server logs | 52.9 ± 9.4 | 98.3 ± 13.3 | 271.3 ± 12.6 | 2.76× | 156.0 |
| DNA sequence | 36.8 ± 0.9 | 78.4 ± 3.1 | 128.0 ± 7.5 | 1.63× | 1787.4 |
| Skewed binary | 54.0 ± 13.0 | 100.3 ± 17.4 | 428.1 ± 46.6 | 4.27× | 570.4 |
| JPEG image | 40.4 ± 8.6 | 82.1 ± 22.5 | 273.6 ± 14.9 | 3.33× | 439.3 |
| ZIP archive | 41.0 ± 8.0 | 71.3 ± 6.1 | 225.3 ± 10.5 | 3.16× | 393.4 |
| Random bytes | 41.4 ± 10.5 | 81.3 ± 23.8 | 270.0 ± 81.0 | 3.32× | 412.0 |

![Figure 5](../benchmarks/results/figures/fig5_decoders.png)

*Figure 5 - Decoder comparison at 10 MB.*

- **Compression runs at 150–285 MB/s** on 10 MB files and holds at 144 MB/s at 100 MB. That is **8–48× faster than gzip -6** and **2–3 orders of magnitude faster than xz** (0.5–3.8 MB/s), because Huffman does no string matching.
- **Table-driven decoding is 3.2× faster on average** than the classic tree walk: 101–147 MB/s against 24–82 MB/s. The tree walk takes one unpredictable branch per *bit*; the table resolves a whole code (up to 11 bits) per lookup. The speed-up is smallest for DNA (1.6×), whose 2-bit codes need only two tree steps.
- Small files are dominated by fixed costs: allocating the 1 MiB buffers, building the 2 KB lookup table, and timer granularity. This explains the low MB/s at 1–10 KB in Figure 3.
- An earlier version of the encoder wrote one byte at a time through a `BitWriter` object and reached only 71 MB/s. Keeping the 64-bit accumulator in registers and emitting 32 bits at a time doubled the speed. This is a concrete example of measurement-driven optimisation.

### 5.6 Memory (RQ5)

**Table 5 - Peak memory of the streaming CLI (file to file)**

| File size | Compress | Decompress |
|---|---:|---:|
| 1 KB | 3.71 MB | 2.61 MB |
| 10 KB | 3.78 MB | 2.62 MB |
| 100 KB | 3.76 MB | 2.54 MB |
| 1 MB | 3.75 MB | 2.65 MB |
| 10 MB | 3.73 MB | 2.54 MB |
| 100 MB | 3.74 MB | 2.59 MB |

![Figure 6](../benchmarks/results/figures/fig6_memory.png)

*Figure 6 - Peak memory against file size.*

Peak memory is **constant at about 3.7 MB** (compress) and **2.6 MB** (decompress) from 1 KB to 100 MB, a factor of 10⁵ in input size. This confirms the O(1) memory design: the engine never holds more than one 1 MiB input chunk, the encoder's output chunk and a few kilobytes of tables. Files far larger than RAM can be compressed.

*Measurement note.* On Linux, `getrusage().ru_maxrss` survives `fork` + `exec`, so a child started from a large Python process reports the parent's peak (we first measured a meaningless 519 MB everywhere). The tool therefore reads `VmHWM` from `/proc/self/status`. On Windows it uses `PeakWorkingSetSize`.

### 5.7 Edge cases and robustness (RQ6)

**Table 4 - Edge cases (all lossless)**

| Case | Input | Output | Distinct bytes | Longest code |
|---|---:|---:|---:|---:|
| Empty file | 0 B | 21 B | 0 | – |
| Single repeated byte | 1,048,576 B | **54 B** | 1 | – (no payload) |
| Fibonacci frequencies | 514,228 B | 168,360 B | 27 | 26 bits |

- One megabyte of a single repeated byte compresses to **54 bytes** (header only), because its entropy is 0.
- The Fibonacci file produces the deepest possible tree for 27 symbols (26-bit codes) and still round-trips correctly with both decoders. The unit test with 45 Fibonacci frequencies (which would need 44-bit codes) confirms that **length limiting** caps codes at 32 bits.
- All **60/60** benchmark files and all 300 random property-test inputs were verified lossless. The corruption tests (bad magic number, wrong version, truncation, flipped bits, invalid code lengths) are all rejected with descriptive errors. In the web app, uploading a damaged `.huf` returns *"integrity check failed: CRC-32 … != stored …"* (HTTP 422).

---

## 6. Discussion and limitations

**Summary of findings.**

1. Huffman coding is **optimal for what it models**. With 98.9% mean efficiency it achieves essentially the entropy of the byte distribution, and Figure 2 is a direct experimental confirmation of Shannon's theorem.
2. **What it models is limited**: single bytes, independently. Real files have structure between bytes (words, repeated fields, syntax). Exploiting that structure is why gzip saves 66–90% on our text and structured data where Huffman saves 36–49%, and why DEFLATE puts an LZ77 stage *in front of* Huffman coding.
3. When the redundancy *is* purely statistical (DNA, sensor-like skewed data), Huffman matches or beats much more complex compressors, and it is an order of magnitude faster.
4. Huffman should **not** be applied to already-compressed or encrypted data, or to very small files. A production tool would fall back to "stored" mode when the output is not smaller, as DEFLATE does.
5. Engineering choices matter as much as the algorithm: canonical codes cut the header by up to 39×, table decoding gives 3.2× speed, register-based bit packing gives 2×, and streaming keeps memory flat.

**Threats to validity / limitations.**

- **Synthetic corpus.** The text-like files are generated, not real-world documents. They have realistic byte statistics but are more repetitive than natural prose at the word level. That favours the LZ-based tools, so gzip/bzip2/xz savings on real text would be somewhat lower; Huffman's own result depends only on byte frequencies and is unaffected. The JPEG and ZIP files are real encodings of generated content. Standard corpora (Canterbury, Silesia) can be added by placing files in `benchmarks/data`.
- **Baselines through Python.** gzip/bzip2/xz are timed through Python bindings. Per-call overhead is negligible at 100 KB and above, but their sub-millisecond timings at 1 KB are not meaningful.
- **Environment.** Results come from a laptop under WSL2 with other processes running, which explains standard deviations of 10–30% at 10 MB. Relative comparisons (table vs. tree, Huffman vs. gzip) are stable across runs.
- **Single-threaded.** All implementations are single-threaded, so the comparison is fair, but no implementation uses the 12 available cores.
- **Static model.** One code table per file. Files whose statistics change (e.g. a text header followed by binary data) would benefit from block-wise tables.

---

## 7. Conclusion and future work

This project delivers a complete, robust and well-measured Huffman compressor. The C++ engine reaches the theoretical limit of an order-0 model on every test file and decodes at over 100 MB/s with the canonical table decoder. It handles every edge case and corruption scenario tested. The web application makes the algorithm visible: histogram, code table, tree and the gap to entropy. The experiment suite quantifies when Huffman coding works well (skewed byte distributions such as text, logs and DNA) and when it cannot work (random or already-compressed data).

The comparison with gzip, bzip2 and xz shows the main limitation: Huffman coding ignores *context*. Natural extensions are:

1. **LZ77 + Huffman (DEFLATE-style)**: replace repeated strings by (distance, length) pairs before Huffman coding. This is the step that separates Huffman from gzip in Table 1.
2. **Adaptive Huffman (FGK / Vitter)**: one pass, no header, adapts to changing statistics.
3. **Arithmetic / ANS coding**: removes the up-to-1-bit-per-symbol redundancy of integer code lengths (e.g. on the DNA data).
4. **Higher-order models**: one Huffman table per previous byte (order-1 context).
5. **Block-wise coding**: separate tables per block for files whose statistics change.
6. **Multithreading**: split the file into independent blocks and compress them in parallel.

---

## References

1. D. A. Huffman, "A Method for the Construction of Minimum-Redundancy Codes," *Proceedings of the IRE*, 40(9), pp. 1098–1101, 1952.
2. C. E. Shannon, "A Mathematical Theory of Communication," *Bell System Technical Journal*, 27, pp. 379–423, 623–656, 1948.
3. T. H. Cormen, C. E. Leiserson, R. L. Rivest, C. Stein, *Introduction to Algorithms*, 3rd ed., MIT Press, 2009, §16.3 "Huffman codes."
4. E. S. Schwartz and B. Kallick, "Generating a canonical prefix encoding," *Communications of the ACM*, 7(3), pp. 166–169, 1964.
5. P. Deutsch, "DEFLATE Compressed Data Format Specification version 1.3," RFC 1951, 1996.
6. J. Ziv and A. Lempel, "A Universal Algorithm for Sequential Data Compression," *IEEE Transactions on Information Theory*, 23(3), pp. 337–343, 1977.
7. M. Burrows and D. J. Wheeler, "A Block-sorting Lossless Data Compression Algorithm," DEC SRC Research Report 124, 1994.
8. K. Sayood, *Introduction to Data Compression*, 5th ed., Morgan Kaufmann, 2017.
