# Benchmark results

Generated 2026-11-27 06:59 on 12th Gen Intel(R) Core(TM) i5-12450H (WSL2 Linux 6.18.33.2), 5 runs per measurement. All Huffman outputs verified lossless: **True**.


## Table 1 - Space savings at 1 MB (higher is better)

| Category | Entropy (bits/B) | Huffman L | Efficiency | Huffman | gzip -6 | bzip2 -9 | xz -6 | RLE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| English text | 4.053 | 4.083 | 99.27% | **48.95%** | 66.22% | 75.28% | 71.70% | -1.39% |
| C++ source code | 5.005 | 5.031 | 99.48% | **37.09%** | 74.87% | 93.90% | 97.49% | 7.45% |
| CSV records | 5.046 | 5.077 | 99.39% | **36.53%** | 81.19% | 89.50% | 85.63% | -1.62% |
| JSON documents | 4.666 | 4.703 | 99.20% | **41.20%** | 90.39% | 95.36% | 92.93% | -2.02% |
| XML catalog | 4.815 | 4.850 | 99.28% | **39.37%** | 87.11% | 93.73% | 90.55% | -0.54% |
| Server logs | 5.076 | 5.116 | 99.21% | **36.04%** | 85.04% | 91.21% | 88.87% | -4.96% |
| DNA sequence | 2.050 | 2.225 | 92.16% | **72.18%** | 69.11% | 71.37% | 71.88% | -7.29% |
| Skewed binary | 5.089 | 5.115 | 99.49% | **36.04%** | 31.17% | 30.31% | 34.85% | -3.46% |
| JPEG image | 7.938 | 7.958 | 99.75% | **0.49%** | 4.68% | 5.53% | 4.77% | -0.98% |
| ZIP archive | 7.998 | 8.000 | 99.98% | **-0.03%** | -0.03% | -0.48% | -0.01% | -0.99% |
| Random bytes | 8.000 | 8.000 | 100.00% | **-0.03%** | -0.03% | -0.49% | -0.01% | -0.98% |

## Table 2 - Effect of file size (English text)

| Size | Compressed | Ratio | Header | Header share | Compress MB/s | Decompress MB/s (table) | (tree) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 KB | 605 | 0.5908 | 88 B | 14.55% | 0.7 | 35.1 | 23.4 |
| 10 KB | 5,336 | 0.5211 | 104 B | 1.95% | 5.4 | 71.0 | 22.3 |
| 100 KB | 52,293 | 0.5107 | 115 B | 0.22% | 37.3 | 96.9 | 26.3 |
| 1 MB | 535,264 | 0.5105 | 119 B | 0.02% | 161.1 | 88.6 | 30.4 |
| 10 MB | 5,356,431 | 0.5108 | 119 B | 0.00% | 150.7 | 101.2 | 30.1 |
| 100 MB | 53,578,003 | 0.5110 | 119 B | 0.00% | 143.6 | 92.2 | 26.7 |

## Table 3 - Timing at 10 MB (mean ± std. dev.)

| Category | Compress (ms) | Decompress table (ms) | Decompress tree (ms) | Speed-up | gzip compress (ms) |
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

## Table 4 - Edge cases

| Case | Input | Output | Distinct bytes | Longest code | Lossless |
|---|---:|---:|---:|---:|:---:|
| Empty file | 0 B | 21 B | 0 | 0 bits | ✔ |
| Single repeated byte | 1,048,576 B | 54 B | 1 | 1 bits | ✔ |
| Fibonacci frequencies | 514,228 B | 168,360 B | 27 | 26 bits | ✔ |

## Table 5 - Peak memory of the streaming CLI

| File size | Compress peak | Decompress peak |
|---|---:|---:|
| 1 KB | 3.71 MB | 2.61 MB |
| 10 KB | 3.78 MB | 2.62 MB |
| 100 KB | 3.76 MB | 2.54 MB |
| 1 MB | 3.75 MB | 2.65 MB |
| 10 MB | 3.73 MB | 2.54 MB |
| 100 MB | 3.74 MB | 2.59 MB |
