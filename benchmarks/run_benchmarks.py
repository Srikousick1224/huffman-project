#!/usr/bin/env python3
"""
run_benchmarks.py - experimental performance evaluation of the Huffman engine.

For every file in benchmarks/data (see generate_dataset.py) it measures:
  * Huffman (C++ CLI `huffman bench`): size, ratio, entropy, avg. code length,
    efficiency, compress / decompress time (table + tree decoders), N runs,
    lossless verification (byte-by-byte), RLE baseline size
  * gzip -6, bzip2 -9 and xz/LZMA -6 (Python's zlib/bz2/lzma C libraries, the
    same algorithms used by gzip, bzip2 and 7-Zip)
  * peak memory of the streaming CLI (compress + decompress from disk)

Outputs (benchmarks/results/):
  results.json   consumed by the web UI ("Experiments" tab)
  results.csv    for spreadsheets
  RESULTS.md     tables for the report
  figures/*.png  graphs for the report (needs matplotlib)

Usage:
  python benchmarks/run_benchmarks.py [--runs 5] [--quick] [--no-100mb] [--no-figures]
"""
import argparse
import bz2
import csv
import datetime as dt
import gzip
import json
import lzma
import os
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "benchmarks" / "data"
OUT = ROOT / "benchmarks" / "results"
MB = 1024 * 1024


def find_cli(explicit=None):
    if explicit:
        return explicit
    cands = ["build/huffman.exe", "build/Release/huffman.exe", "build-linux/huffman", "build/huffman"]
    if sys.platform != "win32":
        cands = ["build-linux/huffman", "build/huffman", "build/bin/huffman"]
    for c in cands:
        p = ROOT / c
        if p.exists():
            return str(p)
    sys.exit("error: huffman CLI not found - build it first (build.bat / ./build.sh / cmake)")


def cpu_name():
    if sys.platform == "win32":
        try:
            import winreg
            k = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0")
            return winreg.QueryValueEx(k, "ProcessorNameString")[0].strip()
        except OSError:
            pass
    try:
        for line in open("/proc/cpuinfo"):
            if line.startswith("model name"):
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or platform.machine()


def size_label(n):
    if n >= MB:
        return f"{n // MB} MB"
    if n >= 1024:
        return f"{n // 1024} KB"
    return f"{n} B"


def run_json(args):
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{' '.join(args)} failed: {r.stderr.strip()}")
    return json.loads(r.stdout)


def time_codec(name, data, comp, decomp, runs):
    ct, dtm = [], []
    out = None
    for _ in range(runs):
        t0 = time.perf_counter()
        out = comp(data)
        ct.append((time.perf_counter() - t0) * 1000)
        t0 = time.perf_counter()
        back = decomp(out)
        dtm.append((time.perf_counter() - t0) * 1000)
        assert back == data, f"{name} round trip failed"
    cms = statistics.mean(ct)
    dms = statistics.mean(dtm)
    n = len(data)
    return {
        "size": len(out),
        "ratio": len(out) / n if n else 0,
        "savings": 1 - len(out) / n if n else 0,
        "compressMs": cms,
        "decompressMs": dms,
        "compressMBs": (n / 1e6) / (cms / 1000) if cms > 0 and n else 0,
        "decompressMBs": (n / 1e6) / (dms / 1000) if dms > 0 and n else 0,
    }


CODECS = {
    "gzip": (lambda d: gzip.compress(d, 6, mtime=0), gzip.decompress),
    "bzip2": (lambda d: bz2.compress(d, 9), bz2.decompress),
    "xz": (lambda d: lzma.compress(d, preset=6), lzma.decompress),
}


def bench_file(cli, entry, runs):
    path = DATA / entry["file"]
    size = entry["size"]
    hr = runs if size <= 10 * MB else 2
    j = run_json([cli, "bench", str(path), "--runs", str(hr), "--json"])
    s = j["stats"]
    huff = {
        "compressedSize": s["compressedSize"], "ratio": s["ratio"], "savings": s["spaceSavings"],
        "size": s["compressedSize"], "entropy": s["entropy"], "avgCodeLen": s["avgCodeLen"],
        "efficiency": s["efficiency"], "headerSize": s["headerSize"], "uniqueSymbols": s["uniqueSymbols"],
        "maxCodeLen": s["maxCodeLen"], "lengthLimited": s["lengthLimited"], "lossless": j["lossless"],
        "compressMs": j["compressMs"]["mean"], "compressMsStd": j["compressMs"]["stdev"],
        "decompressTableMs": j["decompressTableMs"]["mean"], "decompressTableMsStd": j["decompressTableMs"]["stdev"],
        "decompressTreeMs": j["decompressTreeMs"]["mean"], "decompressTreeMsStd": j["decompressTreeMs"]["stdev"],
        "compressMBs": j["compressMBs"], "decompressTableMBs": j["decompressTableMBs"],
        "decompressTreeMBs": j["decompressTreeMBs"], "runs": hr,
    }
    rec = {**entry, "sizeLabel": size_label(size), "huffman": huff,
           "entropyBoundBytes": s["entropy"] * size / 8}
    rec["rle"] = {"size": j["rle"]["size"], "ratio": j["rle"]["size"] / size if size else 0,
                  "savings": 1 - j["rle"]["size"] / size if size else 0, "compressMs": j["rle"]["millis"],
                  "compressMBs": (size / 1e6) / (j["rle"]["millis"] / 1000) if j["rle"]["millis"] > 0 and size else 0}

    data = path.read_bytes()
    if size > 0:
        cr = runs if size <= MB else (2 if size <= 10 * MB else 1)
        for name, (c, d) in CODECS.items():
            if size > 10 * MB and name != "gzip":
                continue  # bzip2/xz on 100 MB would take minutes; gzip is enough for scaling
            rec[name] = time_codec(name, data, c, d, cr)
    return rec


def memory_experiment(cli, manifest):
    rows = []
    files = sorted([m for m in manifest if m["category"] == "English text"], key=lambda m: m["size"])
    with tempfile.TemporaryDirectory() as tmp:
        for m in files:
            src = DATA / m["file"]
            huf = Path(tmp) / "x.huf"
            back = Path(tmp) / "x.out"
            c = run_json([cli, "compress", str(src), str(huf), "--json"])
            d = run_json([cli, "decompress", str(huf), str(back), "--json"])
            rows.append({"size": m["size"], "sizeLabel": size_label(m["size"]),
                         "compressPeakMB": c["peakMemoryBytes"] / MB, "decompressPeakMB": d["peakMemoryBytes"] / MB})
            print(f"  memory {size_label(m['size']):>7s}: compress {rows[-1]['compressPeakMB']:.2f} MB, "
                  f"decompress {rows[-1]['decompressPeakMB']:.2f} MB")
    return rows


def write_csv(results):
    cols = ["category", "kind", "file", "size", "entropy", "avgCodeLen", "efficiency", "huffmanSize", "huffmanSavings",
            "headerSize", "uniqueSymbols", "maxCodeLen", "compressMs", "compressMsStd", "decompressTableMs",
            "decompressTreeMs", "compressMBs", "decompressTableMBs", "decompressTreeMBs", "lossless",
            "rleSize", "gzipSize", "gzipSavings", "gzipCompressMBs", "bzip2Size", "bzip2Savings", "xzSize", "xzSavings"]
    with open(OUT / "results.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(cols)
        for r in results:
            h = r["huffman"]
            g = lambda k, f: r[k][f] if k in r else ""
            w.writerow([r["category"], r["kind"], r["file"], r["size"], f"{h['entropy']:.5f}", f"{h['avgCodeLen']:.5f}",
                        f"{h['efficiency']:.5f}", h["compressedSize"], f"{h['savings']:.5f}", h["headerSize"],
                        h["uniqueSymbols"], h["maxCodeLen"], f"{h['compressMs']:.4f}", f"{h['compressMsStd']:.4f}",
                        f"{h['decompressTableMs']:.4f}", f"{h['decompressTreeMs']:.4f}", f"{h['compressMBs']:.2f}",
                        f"{h['decompressTableMBs']:.2f}", f"{h['decompressTreeMBs']:.2f}", h["lossless"],
                        r["rle"]["size"], g("gzip", "size"), g("gzip", "savings"), g("gzip", "compressMBs"),
                        g("bzip2", "size"), g("bzip2", "savings"), g("xz", "size"), g("xz", "savings")])


def pct(x):
    return f"{x * 100:.2f}%"


def write_markdown(B):
    R = B["results"]
    L = [f"# Benchmark results\n", f"Generated {B['generated']} on {B['machine']['cpu']} "
         f"({B['machine']['os']}), {B['runs']} runs per measurement. All Huffman outputs verified lossless: "
         f"**{all(r['huffman']['lossless'] for r in R)}**.\n"]

    L.append("\n## Table 1 - Space savings at 1 MB (higher is better)\n")
    L.append("| Category | Entropy (bits/B) | Huffman L | Efficiency | Huffman | gzip -6 | bzip2 -9 | xz -6 | RLE |")
    L.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for r in [x for x in R if x["size"] == MB and x["kind"] != "edge"]:
        h = r["huffman"]
        L.append(f"| {r['category']} | {h['entropy']:.3f} | {h['avgCodeLen']:.3f} | {pct(h['efficiency'])} | "
                 f"**{pct(h['savings'])}** | {pct(r['gzip']['savings'])} | {pct(r['bzip2']['savings'])} | "
                 f"{pct(r['xz']['savings'])} | {pct(r['rle']['savings'])} |")

    L.append("\n## Table 2 - Effect of file size (English text)\n")
    L.append("| Size | Compressed | Ratio | Header | Header share | Compress MB/s | Decompress MB/s (table) | (tree) |")
    L.append("|---|---:|---:|---:|---:|---:|---:|---:|")
    for r in sorted([x for x in R if x["category"] == "English text"], key=lambda x: x["size"]):
        h = r["huffman"]
        L.append(f"| {r['sizeLabel']} | {h['compressedSize']:,} | {h['ratio']:.4f} | {h['headerSize']} B | "
                 f"{pct(h['headerSize'] / h['compressedSize'])} | {h['compressMBs']:.1f} | "
                 f"{h['decompressTableMBs']:.1f} | {h['decompressTreeMBs']:.1f} |")

    L.append("\n## Table 3 - Timing at 10 MB (mean ± std. dev.)\n")
    L.append("| Category | Compress (ms) | Decompress table (ms) | Decompress tree (ms) | Speed-up | gzip compress (ms) |")
    L.append("|---|---:|---:|---:|---:|---:|")
    for r in [x for x in R if x["size"] == 10 * MB]:
        h = r["huffman"]
        L.append(f"| {r['category']} | {h['compressMs']:.1f} ± {h['compressMsStd']:.1f} | "
                 f"{h['decompressTableMs']:.1f} ± {h['decompressTableMsStd']:.1f} | "
                 f"{h['decompressTreeMs']:.1f} ± {h['decompressTreeMsStd']:.1f} | "
                 f"{h['decompressTreeMs'] / max(h['decompressTableMs'], 1e-9):.2f}× | "
                 f"{r['gzip']['compressMs']:.1f} |")

    L.append("\n## Table 4 - Edge cases\n")
    L.append("| Case | Input | Output | Distinct bytes | Longest code | Lossless |")
    L.append("|---|---:|---:|---:|---:|:---:|")
    for r in [x for x in R if x["kind"] == "edge"]:
        h = r["huffman"]
        L.append(f"| {r['category']} | {r['size']:,} B | {h['compressedSize']:,} B | {h['uniqueSymbols']} | "
                 f"{h['maxCodeLen']} bits{' (limited)' if h['lengthLimited'] else ''} | {'✔' if h['lossless'] else '✘'} |")

    L.append("\n## Table 5 - Peak memory of the streaming CLI\n")
    L.append("| File size | Compress peak | Decompress peak |")
    L.append("|---|---:|---:|")
    for m in B["memory"]:
        L.append(f"| {m['sizeLabel']} | {m['compressPeakMB']:.2f} MB | {m['decompressPeakMB']:.2f} MB |")
    (OUT / "RESULTS.md").write_text("\n".join(L) + "\n", encoding="utf-8")


def figures(B):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("  (matplotlib not installed - skipping figures)")
        return
    fig_dir = OUT / "figures"
    fig_dir.mkdir(parents=True, exist_ok=True)
    R = B["results"]
    C = {"huffman": "#4f46e5", "gzip": "#0d9488", "bzip2": "#d97706", "xz": "#db2777", "rle": "#64748b"}
    names = {"huffman": "Huffman (this work)", "gzip": "gzip -6", "bzip2": "bzip2 -9", "xz": "xz / LZMA -6", "rle": "RLE"}
    plt.rcParams.update({"font.size": 10, "axes.spines.top": False, "axes.spines.right": False,
                         "axes.grid": True, "grid.alpha": 0.3, "figure.dpi": 150})

    # 1. savings by category at 1 MB
    rows = [r for r in R if r["size"] == MB and r["kind"] != "edge"]
    fig, ax = plt.subplots(figsize=(11, 4.6))
    w = 0.16
    for i, k in enumerate(["huffman", "gzip", "bzip2", "xz", "rle"]):
        ax.bar([x + (i - 2) * w for x in range(len(rows))], [max(-0.2, r[k]["savings"]) * 100 for r in rows], w,
               label=names[k], color=C[k])
    ax.set_xticks(range(len(rows)), [r["category"] for r in rows], rotation=25, ha="right")
    ax.set_ylabel("Space saved (%)")
    ax.set_title("Figure 1 - Space savings by file category (1 MB files)")
    ax.axhline(0, color="black", lw=0.8)
    ax.legend(ncol=5, fontsize=8.5, loc="upper right")
    fig.tight_layout()
    fig.savefig(fig_dir / "fig1_savings_by_category.png")
    plt.close(fig)

    # 2. entropy vs average code length
    pts = [r for r in R if r["huffman"]["avgCodeLen"] > 0]
    fig, ax = plt.subplots(figsize=(6, 5))
    ax.plot([0, 8], [0, 8], "--", color="#0d9488", label="L = H (entropy bound)")
    ax.plot([0, 8], [1, 9], "--", color="#db2777", label="L = H + 1")
    ax.scatter([r["huffman"]["entropy"] for r in pts], [r["huffman"]["avgCodeLen"] for r in pts], color=C["huffman"],
               zorder=3, label="Test files", s=26)
    ax.set_xlabel("Shannon entropy H (bits/symbol)")
    ax.set_ylabel("Huffman average code length L (bits/symbol)")
    ax.set_title("Figure 2 - Huffman vs. the entropy limit")
    ax.legend()
    fig.tight_layout()
    fig.savefig(fig_dir / "fig2_entropy_vs_length.png")
    plt.close(fig)

    # 3. throughput vs size
    T = sorted([r for r in R if r["category"] == "English text"], key=lambda r: r["size"])
    fig, ax = plt.subplots(figsize=(7, 4.4))
    xs = [r["size"] for r in T]
    ax.plot(xs, [r["huffman"]["compressMBs"] for r in T], "o-", color=C["huffman"], label="Huffman compress")
    ax.plot(xs, [r["huffman"]["decompressTableMBs"] for r in T], "o-", color=C["gzip"], label="Huffman decompress (table)")
    ax.plot(xs, [r["huffman"]["decompressTreeMBs"] for r in T], "o-", color=C["bzip2"], label="Huffman decompress (tree)")
    ax.plot([r["size"] for r in T if "gzip" in r], [r["gzip"]["compressMBs"] for r in T if "gzip" in r], "s--",
            color="#94a3b8", label="gzip -6 compress")
    ax.set_xscale("log")
    ax.set_xlabel("File size (bytes, log scale)")
    ax.set_ylabel("Throughput (MB/s)")
    ax.set_title("Figure 3 - Throughput vs. file size (English text)")
    ax.legend(fontsize=8.5)
    fig.tight_layout()
    fig.savefig(fig_dir / "fig3_throughput_vs_size.png")
    plt.close(fig)

    # 4. ratio vs size (header overhead)
    fig, ax = plt.subplots(figsize=(7, 4.4))
    for cat, col in [("English text", C["huffman"]), ("Server logs", C["gzip"]), ("DNA sequence", C["bzip2"]),
                     ("Random bytes", C["xz"])]:
        S = sorted([r for r in R if r["category"] == cat], key=lambda r: r["size"])
        ax.plot([r["size"] for r in S], [r["huffman"]["ratio"] for r in S], "o-", color=col, label=cat)
    ax.axhline(1, color="red", lw=0.8, ls=":")
    ax.set_xscale("log")
    ax.set_xlabel("File size (bytes, log scale)")
    ax.set_ylabel("Compression ratio (compressed / original)")
    ax.set_title("Figure 4 - Header overhead dominates small files")
    ax.legend(fontsize=8.5)
    fig.tight_layout()
    fig.savefig(fig_dir / "fig4_ratio_vs_size.png")
    plt.close(fig)

    # 5. decoder comparison at 10 MB
    rows = [r for r in R if r["size"] == 10 * MB]
    if rows:
        fig, ax = plt.subplots(figsize=(10, 4.4))
        x = range(len(rows))
        ax.bar([i - 0.2 for i in x], [r["huffman"]["decompressTableMBs"] for r in rows], 0.4, color=C["gzip"],
               label="Table-driven canonical decoder")
        ax.bar([i + 0.2 for i in x], [r["huffman"]["decompressTreeMBs"] for r in rows], 0.4, color=C["bzip2"],
               label="Bit-by-bit tree walk")
        ax.set_xticks(list(x), [r["category"] for r in rows], rotation=25, ha="right")
        ax.set_ylabel("Decompression throughput (MB/s)")
        ax.set_title("Figure 5 - Decoder comparison (10 MB files)")
        ax.legend()
        fig.tight_layout()
        fig.savefig(fig_dir / "fig5_decoders.png")
        plt.close(fig)

    # 6. memory
    if B["memory"]:
        fig, ax = plt.subplots(figsize=(7, 4.2))
        M = B["memory"]
        ax.plot([m["size"] for m in M], [m["compressPeakMB"] for m in M], "o-", color=C["huffman"], label="Compress")
        ax.plot([m["size"] for m in M], [m["decompressPeakMB"] for m in M], "o-", color=C["xz"], label="Decompress")
        ax.set_xscale("log")
        ax.set_ylim(bottom=0)
        ax.set_xlabel("File size (bytes, log scale)")
        ax.set_ylabel("Peak working set (MB)")
        ax.set_title("Figure 6 - Constant memory of the streaming engine")
        ax.legend()
        fig.tight_layout()
        fig.savefig(fig_dir / "fig6_memory.png")
        plt.close(fig)
    print(f"  figures written to {fig_dir}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--quick", action="store_true")
    ap.add_argument("--no-100mb", action="store_true")
    ap.add_argument("--no-figures", action="store_true")
    ap.add_argument("--figures-only", action="store_true", help="re-draw figures from results.json")
    ap.add_argument("--cli", help="path to the huffman CLI binary")
    ap.add_argument("--memory-only", action="store_true", help="re-run only the memory experiment")
    ap.add_argument("--fresh", action="store_true", help="ignore cached per-file results")
    args = ap.parse_args()

    if args.memory_only:   # re-measure memory only and patch results.json
        B = json.loads((OUT / "results.json").read_text())
        B["memory"] = memory_experiment(find_cli(args.cli), json.loads((DATA / "manifest.json").read_text()))
        (OUT / "results.json").write_text(json.dumps(B, indent=1))
        write_markdown(B)
        return 0
    if args.figures_only:
        figures(json.loads((OUT / "results.json").read_text()))
        return 0
    cli = find_cli(args.cli)
    print("Generating / checking dataset …")
    gen = [sys.executable, str(ROOT / "benchmarks" / "generate_dataset.py")]
    if args.quick:
        gen.append("--quick")
    if args.no_100mb:
        gen.append("--no-100mb")
    subprocess.run(gen, check=True)

    manifest = json.loads((DATA / "manifest.json").read_text())
    OUT.mkdir(parents=True, exist_ok=True)
    results = []
    t_start = time.time()
    print(f"\nBenchmarking {len(manifest)} files ({args.runs} runs each) …")
    cache = OUT / "partial"          # per-file results: an interrupted run resumes here
    cache.mkdir(parents=True, exist_ok=True)
    for i, m in enumerate(manifest, 1):
        cf = cache / (m["file"] + ".json")
        if cf.exists() and not args.fresh:
            rec = json.loads(cf.read_text())
        else:
            rec = bench_file(cli, m, args.runs)
            cf.write_text(json.dumps(rec))
        results.append(rec)
        h = rec["huffman"]
        gz = f"gzip {rec['gzip']['savings'] * 100:6.2f}%" if "gzip" in rec else ""
        print(f"  [{i:2d}/{len(manifest)}] {m['category']:22s} {size_label(m['size']):>7s}  "
              f"huffman {h['savings'] * 100:6.2f}%  H={h['entropy']:.3f} L={h['avgCodeLen']:.3f}  "
              f"{h['compressMBs']:7.1f} MB/s  {gz}  {'OK' if h['lossless'] else 'FAIL'}")

    print("\nMemory experiment (streaming from disk) …")
    memory = memory_experiment(cli, manifest)

    B = {
        "generated": dt.datetime.now().strftime("%Y-%m-%d %H:%M"),
        "machine": {"cpu": cpu_name(), "os": ("WSL2 " if "microsoft" in platform.release().lower() else "") + f"{platform.system()} {platform.release().split('-')[0]}",
                    "python": platform.python_version(), "cores": os.cpu_count()},
        "runs": args.runs,
        "categories": sorted({r["category"] for r in results if r["kind"] != "edge"}),
        "results": results,
        "memory": memory,
        "elapsedSeconds": round(time.time() - t_start, 1),
    }
    (OUT / "results.json").write_text(json.dumps(B, indent=1))
    write_csv(results)
    write_markdown(B)
    if not args.no_figures:
        figures(B)
    ok = all(r["huffman"]["lossless"] for r in results)
    if ok:
        import shutil
        shutil.rmtree(cache, ignore_errors=True)
    print(f"\nDone in {B['elapsedSeconds']} s. All lossless: {ok}. Results in {OUT}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
