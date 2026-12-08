// =============================================================================
//  main_cli.cpp — command-line front end + benchmark harness
//
//    huffman compress   <input> [output.huf]
//    huffman decompress <input.huf> [output] [--decoder table|tree]
//    huffman verify     <original> <file.huf>
//    huffman info       <file.huf>
//    huffman analyze    <input> [--top N]
//    huffman bench      <input> [--runs N]
//
//  Add --json to any command for machine-readable output (used by the
//  benchmark scripts in benchmarks/).
// =============================================================================
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#include "crc32.hpp"
#include "explain.hpp"
#include "huffman.hpp"
#include "json.hpp"
#include "report.hpp"
#include "rle.hpp"

#if defined(_WIN32)
  #include <io.h>
  #define ISATTY _isatty
  #define FILENO _fileno
#else
  #include <unistd.h>
  #define ISATTY isatty
  #define FILENO fileno
#endif

namespace {

constexpr const char* kVersionString = "1.0.0";

struct Options {
    std::string command;
    std::vector<std::string> positional;
    bool json = false;
    bool quiet = false;
    bool pause = false;
    std::string file;
    int runs = 5;
    int top = 20;
    huff::DecoderKind decoder = huff::DecoderKind::Table;
};

bool g_color = false;
const char* C(const char* code) { return g_color ? code : ""; }
#define RESET C("\x1b[0m")
#define BOLD  C("\x1b[1m")
#define DIM   C("\x1b[2m")
#define GREEN C("\x1b[32m")
#define CYAN  C("\x1b[36m")
#define YELLOW C("\x1b[33m")
#define RED   C("\x1b[31m")

void enableColor() {
    if (!ISATTY(FILENO(stdout))) return;
#if defined(_WIN32)
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) return;
    if (!SetConsoleMode(h, mode | 0x0004 /*ENABLE_VIRTUAL_TERMINAL_PROCESSING*/)) return;
    SetConsoleOutputCP(CP_UTF8);
#endif
    g_color = true;
}

void usage() {
    std::printf(
        "%sHuffman Compressor %s%s - lossless compression with canonical Huffman codes\n\n"
        "%sUSAGE%s\n"
        "  huffman compress   <input> [output.huf]          compress a file (streaming)\n"
        "  huffman decompress <input.huf> [output]          restore the original file\n"
        "  huffman verify     <original> <file.huf>         decompress in memory and compare\n"
        "  huffman info       <file.huf>                    show the .huf header\n"
        "  huffman analyze    <input> [--top N]             entropy, code table, statistics\n"
        "  huffman bench      <input> [--runs N]            timed benchmark (in memory)\n"
        "  huffman demo       [\"text\" | --file F] [--pause]  step-by-step walkthrough of the algorithm\n\n"
        "%sOPTIONS%s\n"
        "  --decoder table|tree   decoding algorithm (default: table)\n"
        "  --runs N               benchmark repetitions (default: 5)\n"
        "  --top N                rows shown by analyze (default: 20, 0 = all)\n"
        "  --json                 machine-readable JSON output\n"
        "  -q, --quiet            print nothing on success\n"
        "  -h, --help             show this help\n"
        "  -v, --version          show version\n",
        BOLD, kVersionString, RESET, BOLD, RESET, BOLD, RESET);
}

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw huff::HuffmanError("cannot open file: " + path);
    std::streamsize n = f.tellg();
    f.seekg(0);
    std::vector<std::uint8_t> v(static_cast<std::size_t>(n));
    if (n > 0 && !f.read(reinterpret_cast<char*>(v.data()), n)) throw huff::HuffmanError("read error: " + path);
    return v;
}

std::string pct(double f) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f%%", f * 100.0);
    return b;
}

void row(const char* label, const std::string& value) {
    std::printf("  %s%-22s%s %s\n", DIM, label, RESET, value.c_str());
}

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

// ------------------------------------------------------------------ stats --
struct Summary {
    double mean = 0, stdev = 0, min = 0, max = 0;
};

Summary summarize(const std::vector<double>& v) {
    Summary s;
    if (v.empty()) return s;
    s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    double var = 0;
    for (double x : v) var += (x - s.mean) * (x - s.mean);
    s.stdev = v.size() > 1 ? std::sqrt(var / static_cast<double>(v.size() - 1)) : 0.0;
    s.min = *std::min_element(v.begin(), v.end());
    s.max = *std::max_element(v.begin(), v.end());
    return s;
}

void writeSummary(json::Writer& w, const char* k, const Summary& s) {
    w.key(k).beginObject().kv("mean", s.mean).kv("stdev", s.stdev).kv("min", s.min).kv("max", s.max).endObject();
}

// --------------------------------------------------------------- commands --
int cmdCompress(const Options& o) {
    if (o.positional.empty()) throw huff::HuffmanError("compress: missing <input>");
    const std::string in = o.positional[0];
    const std::string out = o.positional.size() > 1 ? o.positional[1] : in + ".huf";
    auto st = huff::compressFile(in, out);
    if (o.json) {
        json::Writer w;
        w.beginObject().kv("command", "compress").kv("input", in).kv("output", out).key("stats");
        report::writeCompression(w, st);
        w.kv("peakMemoryBytes", static_cast<unsigned long long>(report::peakMemoryBytes())).endObject();
        std::puts(w.str().c_str());
        return 0;
    }
    if (o.quiet) return 0;
    std::printf("%s%s✔ Compressed%s  %s  →  %s\n\n", BOLD, GREEN, RESET, in.c_str(), out.c_str());
    row("Original size", report::humanBytes(static_cast<double>(st.originalSize)) + "  (" + std::to_string(st.originalSize) + " B)");
    row("Compressed size", report::humanBytes(static_cast<double>(st.compressedSize)) + "  (" + std::to_string(st.compressedSize) + " B)");
    row("Header (canonical)", std::to_string(st.headerSize) + " B  " + std::string(DIM) + "vs " +
                                  std::to_string(st.naiveHeaderSize) + " B for a raw frequency table" + RESET);
    row("Compression ratio", fmt("%.4f", st.ratio));
    row("Space saved", std::string(st.spaceSavings >= 0 ? GREEN : RED) + pct(st.spaceSavings) + RESET);
    row("Unique symbols", std::to_string(st.uniqueSymbols));
    row("Entropy", fmt("%.4f bits/symbol", st.entropy));
    row("Avg. code length", fmt("%.4f bits/symbol", st.avgCodeLen));
    row("Coding efficiency", pct(st.efficiency));
    row("Longest code", std::to_string(st.maxCodeLen) + " bits" + (st.lengthLimited ? "  (length-limited)" : ""));
    row("Time", fmt("%.2f ms", st.millis) + fmt("  (%.1f MB/s)", st.throughputMBs));
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08X", static_cast<unsigned>(st.crc32));
    row("CRC-32", crc);
    return 0;
}

int cmdDecompress(const Options& o) {
    if (o.positional.empty()) throw huff::HuffmanError("decompress: missing <input.huf>");
    const std::string in = o.positional[0];
    std::string out;
    if (o.positional.size() > 1) out = o.positional[1];
    else if (in.size() > 4 && in.compare(in.size() - 4, 4, ".huf") == 0) out = in.substr(0, in.size() - 4);
    else out = in + ".out";
    if (out == in) throw huff::HuffmanError("output path equals input path");

    huff::DecompressionStats st;
    try {
        st = huff::decompressFile(in, out, o.decoder);
    } catch (...) {
        std::remove(out.c_str());  // never leave a partial / corrupt output behind
        throw;
    }
    if (o.json) {
        json::Writer w;
        w.beginObject().kv("command", "decompress").kv("input", in).kv("output", out).key("stats");
        report::writeDecompression(w, st);
        w.kv("peakMemoryBytes", static_cast<unsigned long long>(report::peakMemoryBytes())).endObject();
        std::puts(w.str().c_str());
        return 0;
    }
    if (o.quiet) return 0;
    std::printf("%s%s✔ Decompressed%s  %s  →  %s\n\n", BOLD, GREEN, RESET, in.c_str(), out.c_str());
    row("Restored size", report::humanBytes(static_cast<double>(st.originalSize)) + "  (" + std::to_string(st.originalSize) + " B)");
    row("Decoder", huff::decoderName(st.decoder));
    row("Time", fmt("%.2f ms", st.millis) + fmt("  (%.1f MB/s)", st.throughputMBs));
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08X", static_cast<unsigned>(st.computedCrc));
    row("CRC-32", std::string(crc) + "  " + GREEN + "✔ verified" + RESET);
    return 0;
}

int cmdVerify(const Options& o) {
    if (o.positional.size() < 2) throw huff::HuffmanError("verify: need <original> <file.huf>");
    auto orig = readAll(o.positional[0]);
    auto comp = readAll(o.positional[1]);
    huff::DecompressionStats st;
    auto restored = huff::decompressBuffer(comp, &st, o.decoder);
    bool same = restored == orig;
    std::size_t firstDiff = 0;
    if (!same) {
        std::size_t n = std::min(orig.size(), restored.size());
        while (firstDiff < n && orig[firstDiff] == restored[firstDiff]) ++firstDiff;
    }
    if (o.json) {
        json::Writer w;
        w.beginObject().kv("command", "verify").kv("identical", same)
            .kv("originalSize", static_cast<unsigned long long>(orig.size()))
            .kv("restoredSize", static_cast<unsigned long long>(restored.size()));
        if (!same) w.kv("firstDifference", static_cast<unsigned long long>(firstDiff));
        w.endObject();
        std::puts(w.str().c_str());
    } else if (!o.quiet || !same) {
        if (same) std::printf("%s%s✔ Lossless%s: %zu bytes identical (byte-by-byte) and CRC-32 matches\n", BOLD, GREEN, RESET, orig.size());
        else std::printf("%s%s✘ MISMATCH%s at byte %zu (original %zu B, restored %zu B)\n", BOLD, RED, RESET, firstDiff, orig.size(), restored.size());
    }
    return same ? 0 : 2;
}

int cmdInfo(const Options& o) {
    if (o.positional.empty()) throw huff::HuffmanError("info: missing <file.huf>");
    huff::FileSource src(o.positional[0]);
    huff::Header h = huff::readHeader(src);
    huff::CodeBook book = huff::buildCanonicalCodes(h.lengths);
    if (o.json) {
        json::Writer w;
        char crc[16];
        std::snprintf(crc, sizeof crc, "%08X", static_cast<unsigned>(h.crc32));
        w.beginObject().kv("command", "info").kv("version", static_cast<unsigned>(h.version))
            .kv("flags", static_cast<unsigned>(h.flags))
            .kv("originalSize", static_cast<unsigned long long>(h.originalSize))
            .kv("crc32", std::string(crc)).kv("paddingBits", static_cast<unsigned>(h.paddingBits))
            .kv("symbolCount", static_cast<unsigned>(h.symbolCount))
            .kv("headerBytes", static_cast<unsigned long long>(h.headerBytes))
            .kv("maxCodeLen", book.maxLen).endObject();
        std::puts(w.str().c_str());
        return 0;
    }
    std::printf("%s.huf header%s  %s\n\n", BOLD, RESET, o.positional[0].c_str());
    row("Magic / version", "HUF1 / v" + std::to_string(h.version));
    row("Original size", std::to_string(h.originalSize) + " B");
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08X", static_cast<unsigned>(h.crc32));
    row("CRC-32", crc);
    row("Distinct symbols", std::to_string(h.symbolCount));
    row("Longest code", std::to_string(book.maxLen) + " bits");
    row("Padding bits", std::to_string(h.paddingBits));
    row("Header size", std::to_string(h.headerBytes) + " B");
    std::string flags;
    if (h.flags & huff::kFlagLengthLimited) flags += "length-limited ";
    if (h.flags & huff::kFlagSingleSymbol) flags += "single-symbol ";
    row("Flags", flags.empty() ? "none" : flags);
    return 0;
}

int cmdAnalyze(const Options& o) {
    if (o.positional.empty()) throw huff::HuffmanError("analyze: missing <input>");
    huff::FileSource src(o.positional[0]);
    huff::Analysis a = huff::analyze(src);
    if (o.json) {
        json::Writer w;
        w.beginObject().kv("command", "analyze").kv("input", o.positional[0]).key("analysis");
        report::writeAnalysis(w, a, false);
        w.endObject();
        std::puts(w.str().c_str());
        return 0;
    }
    std::printf("%sAnalysis%s  %s\n\n", BOLD, RESET, o.positional[0].c_str());
    row("Size", report::humanBytes(static_cast<double>(a.total)));
    row("Distinct symbols", std::to_string(a.book.symbolCount) + " / 256");
    row("Shannon entropy", fmt("%.4f bits/symbol", a.entropy));
    row("Huffman avg. length", fmt("%.4f bits/symbol", a.avgCodeLen));
    row("Redundancy", fmt("%.4f bits/symbol", a.avgCodeLen - a.entropy));
    row("Best possible size", report::humanBytes(a.entropy * static_cast<double>(a.total) / 8.0) + "  (entropy bound)");

    std::vector<int> syms;
    for (int s = 0; s < 256; ++s) if (a.freq[static_cast<std::size_t>(s)]) syms.push_back(s);
    std::sort(syms.begin(), syms.end(), [&](int x, int y) { return a.freq[static_cast<std::size_t>(x)] > a.freq[static_cast<std::size_t>(y)]; });
    std::size_t shown = o.top <= 0 ? syms.size() : std::min<std::size_t>(syms.size(), static_cast<std::size_t>(o.top));

    std::printf("\n  %s%-6s %-6s %12s %9s %4s  %s%s\n", BOLD, "Byte", "Char", "Frequency", "Prob.", "Len", "Code", RESET);
    for (std::size_t i = 0; i < shown; ++i) {
        int s = syms[i];
        const auto& c = a.book.codes[static_cast<std::size_t>(s)];
        double p = static_cast<double>(a.freq[static_cast<std::size_t>(s)]) / static_cast<double>(a.total);
        std::printf("  %-6d %-6s %12llu %8.3f%% %4u  %s%s%s\n", s, report::symbolLabel(s).c_str(),
                    static_cast<unsigned long long>(a.freq[static_cast<std::size_t>(s)]), p * 100.0, c.len, CYAN,
                    report::codeString(c).c_str(), RESET);
    }
    if (shown < syms.size()) std::printf("  %s… %zu more (use --top 0 to list all)%s\n", DIM, syms.size() - shown, RESET);
    return 0;
}

int cmdBench(const Options& o) {
    if (o.positional.empty()) throw huff::HuffmanError("bench: missing <input>");
    const std::string in = o.positional[0];
    auto data = readAll(in);
    const int runs = std::max(1, o.runs);

    std::vector<double> tc, tdTable, tdTree;
    std::vector<std::uint8_t> comp;
    huff::CompressionStats cs;
    bool lossless = true;

    for (int r = 0; r < runs; ++r) {
        auto t0 = std::chrono::steady_clock::now();
        comp = huff::compressBuffer(data, &cs);
        tc.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());

        t0 = std::chrono::steady_clock::now();
        auto back = huff::decompressBuffer(comp, nullptr, huff::DecoderKind::Table);
        tdTable.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        lossless = lossless && back == data;

        t0 = std::chrono::steady_clock::now();
        auto back2 = huff::decompressBuffer(comp, nullptr, huff::DecoderKind::Tree);
        tdTree.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        lossless = lossless && back2 == data;
    }

    // RLE baseline (single run is enough: we only need its size)
    auto t0 = std::chrono::steady_clock::now();
    auto rleData = rle::encode(data);
    double rleMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    bool rleOk = rle::decode(rleData) == data;

    Summary sc = summarize(tc), sdt = summarize(tdTable), sdr = summarize(tdTree);
    auto mbs = [&](double ms) { return ms > 0 ? (static_cast<double>(data.size()) / 1e6) / (ms / 1000.0) : 0.0; };

    if (o.json) {
        json::Writer w;
        w.beginObject().kv("command", "bench").kv("input", in).kv("runs", runs)
            .kv("lossless", lossless).key("stats");
        report::writeCompression(w, cs);
        writeSummary(w, "compressMs", sc);
        writeSummary(w, "decompressTableMs", sdt);
        writeSummary(w, "decompressTreeMs", sdr);
        w.kv("compressMBs", mbs(sc.mean)).kv("decompressTableMBs", mbs(sdt.mean)).kv("decompressTreeMBs", mbs(sdr.mean));
        w.key("rle").beginObject().kv("size", static_cast<unsigned long long>(rleData.size())).kv("millis", rleMs).kv("lossless", rleOk).endObject();
        w.kv("peakMemoryBytes", static_cast<unsigned long long>(report::peakMemoryBytes())).endObject();
        std::puts(w.str().c_str());
        return lossless ? 0 : 2;
    }

    std::printf("%sBenchmark%s  %s  %s(%d runs, in memory)%s\n\n", BOLD, RESET, in.c_str(), DIM, runs, RESET);
    row("Original size", report::humanBytes(static_cast<double>(cs.originalSize)));
    row("Compressed size", report::humanBytes(static_cast<double>(cs.compressedSize)) + "  (" + pct(cs.spaceSavings) + " saved)");
    row("Entropy / avg. length", fmt("%.4f", cs.entropy) + fmt(" / %.4f bits", cs.avgCodeLen));
    row("Compress", fmt("%.2f ms", sc.mean) + fmt(" ± %.2f", sc.stdev) + fmt("   %.1f MB/s", mbs(sc.mean)));
    row("Decompress (table)", fmt("%.2f ms", sdt.mean) + fmt(" ± %.2f", sdt.stdev) + fmt("   %.1f MB/s", mbs(sdt.mean)));
    row("Decompress (tree)", fmt("%.2f ms", sdr.mean) + fmt(" ± %.2f", sdr.stdev) + fmt("   %.1f MB/s", mbs(sdr.mean)));
    row("Table vs tree speed-up", fmt("%.2fx", sdt.mean > 0 ? sdr.mean / sdt.mean : 0.0));
    row("RLE baseline size", report::humanBytes(static_cast<double>(rleData.size())));
    row("Peak memory", report::humanBytes(static_cast<double>(report::peakMemoryBytes())));
    row("Lossless", lossless ? std::string(GREEN) + "✔ yes (byte-by-byte)" + RESET : std::string(RED) + "✘ NO" + RESET);
    return lossless ? 0 : 2;
}

// ------------------------------------------------------------------- demo --
void stepHeader(const Options& o, int n, const char* title, const char* what) {
    static bool first = true;
    if (o.pause && !first) {
        std::printf("\n%s   press Enter for the next step...%s", DIM, RESET);
        std::fflush(stdout);
        std::string dummy;
        std::getline(std::cin, dummy);
    }
    first = false;
    std::printf("\n%s%s STEP %d %s %s%s%s\n", BOLD, C("\x1b[45;97m"), n, RESET, BOLD, title, RESET);
    std::printf("%s%s%s\n\n", DIM, what, RESET);
}

int cmdDemo(const Options& o) {
    std::vector<std::uint8_t> input;
    std::string source;
    if (!o.file.empty()) {
        input = readAll(o.file);
        source = o.file;
    } else {
        std::string text = o.positional.empty() ? "abracadabra" : o.positional[0];
        for (std::size_t i = 1; i < o.positional.size(); ++i) text += " " + o.positional[i];
        input.assign(text.begin(), text.end());
        source = "\"" + text + "\"";
    }
    if (input.empty()) throw huff::HuffmanError("demo: input is empty");
    explain::Walkthrough w = explain::run(input);
    const auto& a = w.analysis;
    const explain::Style st{RESET, BOLD, DIM, GREEN, CYAN, YELLOW, C("\x1b[35m")};
    const std::size_t n = input.size();

    std::printf("\n%s%s  HUFFMAN CODING - STEP BY STEP  %s\n", BOLD, C("\x1b[44;97m"), RESET);
    std::string shownSource = source.size() > 70 ? source.substr(0, 67) + "..." : source;
    std::printf("  Input: %s%s%s  (%zu bytes = %zu bits uncompressed)\n", CYAN, shownSource.c_str(), RESET, n, n * 8);

    // 1. frequencies -----------------------------------------------------
    stepHeader(o, 1, "Count how often each byte occurs", "One pass over the input fills a 256-entry table freq[byte].");
    std::vector<int> syms;
    for (int s = 0; s < 256; ++s) if (a.freq[static_cast<std::size_t>(s)]) syms.push_back(s);
    std::sort(syms.begin(), syms.end(), [&](int x, int y) {
        auto fx = a.freq[static_cast<std::size_t>(x)], fy = a.freq[static_cast<std::size_t>(y)];
        return fx != fy ? fx > fy : x < y;
    });
    std::uint64_t maxF = a.freq[static_cast<std::size_t>(syms[0])];
    std::size_t shown = std::min<std::size_t>(syms.size(), 24);
    for (std::size_t i = 0; i < shown; ++i) {
        int s = syms[i];
        auto f = a.freq[static_cast<std::size_t>(s)];
        int bar = static_cast<int>(1 + 30 * f / maxF);
        std::printf("  %s%-7s%s %6llu  %5.1f%%  %s", CYAN, ("'" + report::symbolLabel(s) + "'").c_str(), RESET,
                    static_cast<unsigned long long>(f), 100.0 * static_cast<double>(f) / static_cast<double>(n), GREEN);
        for (int b = 0; b < bar; ++b) std::printf("█");
        std::printf("%s\n", RESET);
    }
    if (shown < syms.size()) std::printf("  %s... and %zu more symbols%s\n", DIM, syms.size() - shown, RESET);
    std::printf("\n  %zu distinct symbols. Entropy H = %s%.4f bits/symbol%s (the theoretical minimum).\n",
                syms.size(), BOLD, a.entropy, RESET);

    // 2. merges -----------------------------------------------------------
    stepHeader(o, 2, "Build the tree with a min-heap (priority queue)",
               "Repeat: remove the TWO lightest nodes, join them under a new parent whose weight is their sum.");
    if (w.merges.empty()) {
        std::printf("  Only one distinct symbol - no merges needed (entropy is 0).\n");
    } else {
        // simulate the queue so it can be printed before every merge
        std::vector<std::pair<std::uint64_t, int>> queue;
        for (int s : syms) queue.push_back({a.freq[static_cast<std::size_t>(s)], s});
        std::size_t k = 0;
        for (const auto& m : w.merges) {
            ++k;
            if (w.merges.size() <= 30 || k <= 12 || k > w.merges.size() - 3) {
                std::sort(queue.begin(), queue.end());
                std::printf("  %sQueue:%s ", DIM, RESET);
                std::size_t q = 0;
                for (const auto& e : queue) {
                    if (q++ == 10) { std::printf("%s...%s", DIM, RESET); break; }
                    bool taken = e.second == m.left || e.second == m.right;
                    std::printf("%s%s:%llu%s  ", taken ? YELLOW : DIM, explain::nodeLabel(w, e.second).c_str(),
                                static_cast<unsigned long long>(e.first), RESET);
                }
                std::printf("\n  %2zu. merge %s%s%s(%llu) + %s%s%s(%llu)  ->  %s%s%s(%llu)\n\n", k, YELLOW,
                            explain::nodeLabel(w, m.left).c_str(), RESET, static_cast<unsigned long long>(m.leftWeight),
                            YELLOW, explain::nodeLabel(w, m.right).c_str(), RESET,
                            static_cast<unsigned long long>(m.rightWeight), GREEN,
                            explain::nodeLabel(w, m.parent).c_str(), RESET,
                            static_cast<unsigned long long>(m.leftWeight + m.rightWeight));
            } else if (k == 13) {
                std::printf("  %s... (%zu more merges) ...%s\n\n", DIM, w.merges.size() - 15, RESET);
            }
            queue.erase(std::remove_if(queue.begin(), queue.end(),
                                       [&](const std::pair<std::uint64_t, int>& e) {
                                           return e.second == m.left || e.second == m.right;
                                       }),
                        queue.end());
            queue.push_back({m.leftWeight + m.rightWeight, m.parent});
        }
        std::printf("  %zu merges for %zu symbols (always k - 1). Cost: O(k log k) with a binary heap.\n",
                    w.merges.size(), syms.size());
    }

    // 3. tree ---------------------------------------------------------------
    stepHeader(o, 3, "The Huffman tree", "Read sideways: the root is on the left. Upper branch = 1, lower branch = 0.");
    if (w.tree.size() <= 80) explain::printTree(w, w.root, "", true, true, st, "");
    else std::printf("  (tree has %zu nodes - too large to print; see the web viewer)\n", w.tree.size());

    // 4. codes --------------------------------------------------------------
    stepHeader(o, 4, "Read off the codes, then make them canonical",
               "Path from the root gives each symbol's code. Canonical form keeps the LENGTHS but renumbers codes\n"
               "in (length, symbol) order, so the file only has to store the lengths.");
    std::printf("  %s%-7s %6s  %-14s %-14s %4s%s\n", BOLD, "Symbol", "Freq", "Tree code", "Canonical", "Bits", RESET);
    for (std::size_t i = 0; i < shown; ++i) {
        int s = syms[i];
        const auto& c = a.book.codes[static_cast<std::size_t>(s)];
        std::printf("  %s%-7s%s %6llu  %-14s %s%-14s%s %4u\n", CYAN, ("'" + report::symbolLabel(s) + "'").c_str(), RESET,
                    static_cast<unsigned long long>(a.freq[static_cast<std::size_t>(s)]),
                    w.treeCode[static_cast<std::size_t>(s)].c_str(), GREEN, report::codeString(c).c_str(), RESET,
                    static_cast<unsigned>(c.len));
    }
    std::printf("\n  Frequent symbols get SHORT codes, rare symbols get LONG codes.\n");
    std::printf("  Average code length L = %s%.4f bits%s  (entropy H = %.4f, so H <= L < H + 1 holds)\n", BOLD,
                a.avgCodeLen, RESET, a.entropy);

    // 5. encode -------------------------------------------------------------
    stepHeader(o, 5, "Encode: replace every byte by its code", "The codes are packed bit by bit into bytes (MSB first).");
    if (a.book.symbolCount >= 2) {
        std::size_t lim = std::min<std::size_t>(n, 16);
        for (std::size_t i = 0; i < lim; ++i)
            std::printf("  %s'%s'%s -> %s%s%s\n", CYAN, report::symbolLabel(input[i]).c_str(), RESET, GREEN,
                        report::codeString(a.book.codes[input[i]]).c_str(), RESET);
        if (lim < n) std::printf("  %s... %zu more symbols%s\n", DIM, n - lim, RESET);
        std::printf("\n  Bit stream: %s", GREEN);
        std::size_t bitsShown = 0;
        for (std::size_t i = 0; i < n && bitsShown < 96; ++i) {
            std::string cs = report::codeString(a.book.codes[input[i]]);
            std::printf("%s ", cs.c_str());
            bitsShown += cs.size();
        }
        std::printf("%s%s\n", bitsShown >= 96 ? "..." : "", RESET);
    } else {
        std::printf("  Single symbol: entropy 0, so NO payload bits are needed at all.\n");
    }
    std::printf("\n  Payload: %s%llu bits%s instead of %zu bits  ->  %s%.1f%% smaller%s\n", BOLD,
                static_cast<unsigned long long>(w.stats.payloadBits), RESET, n * 8, GREEN,
                100.0 * (1.0 - static_cast<double>(w.stats.payloadBits) / static_cast<double>(n * 8)), RESET);

    // 6. file ---------------------------------------------------------------
    stepHeader(o, 6, "Write the .huf file", "Header (so the decoder can rebuild the codes) + packed payload.");
    struct Field { std::size_t from, to; const char* name; };
    std::vector<Field> fields = {{0, 4, "magic \"HUF1\""}, {4, 5, "version"}, {5, 6, "flags"}, {6, 14, "original size"},
                                 {14, 18, "CRC-32"}, {18, 19, "padding bits"}, {19, 21, "symbol count k"}};
    if (a.book.symbolCount > 0) {
        fields.push_back({21, 53, "symbol bitmap (256 bits)"});
        fields.push_back({53, 53 + a.book.symbolCount, "code lengths (1 byte each)"});
    }
    std::size_t hdr = static_cast<std::size_t>(w.stats.headerSize);
    if (w.compressed.size() > hdr) fields.push_back({hdr, w.compressed.size(), "payload (the bit stream)"});
    for (const auto& f : fields) {
        std::printf("  %s%-27s%s ", YELLOW, f.name, RESET);
        std::size_t shownB = 0;
        for (std::size_t i = f.from; i < f.to && shownB < 12; ++i, ++shownB) std::printf("%02X ", w.compressed[i]);
        if (f.to - f.from > 12) std::printf("%s... (%zu bytes)%s", DIM, f.to - f.from, RESET);
        std::printf("\n");
    }
    std::printf("\n  File size: %s%zu bytes%s (header %llu + payload %llu) vs. original %zu bytes\n", BOLD,
                w.compressed.size(), RESET, static_cast<unsigned long long>(w.stats.headerSize),
                static_cast<unsigned long long>(w.stats.payloadSize), n);
    if (w.compressed.size() >= n)
        std::printf("  %sNote: for tiny inputs the header costs more than it saves - try a longer text or a file.%s\n",
                    YELLOW, RESET);

    // 7. decode -------------------------------------------------------------
    stepHeader(o, 7, "Decode and verify",
               "Rebuild the codes from the stored lengths, read bits until a code matches, repeat.");
    std::size_t peek = std::min<std::size_t>(w.decoded.size(), 200);
    bool printable = std::all_of(w.decoded.begin(), w.decoded.begin() + static_cast<std::ptrdiff_t>(peek),
                                 [](std::uint8_t ch) { return ch == '\n' || ch == '\t' || (ch >= 32 && ch < 127); });
    if (printable) {
        std::string dec(w.decoded.begin(), w.decoded.begin() + static_cast<std::ptrdiff_t>(peek));
        std::printf("  Decoded: %s%s%s%s\n", CYAN, dec.c_str(), w.decoded.size() > peek ? "..." : "", RESET);
    }
    std::printf("  %s%s%s\n\n", w.lossless ? GREEN : RED,
                w.lossless ? "✔ Identical to the input - lossless, CRC-32 verified." : "✘ MISMATCH", RESET);
    return w.lossless ? 0 : 2;
}

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* name) -> std::string {
            if (i + 1 >= argc) throw huff::HuffmanError(std::string("missing value for ") + name);
            return argv[++i];
        };
        if (a == "--json") o.json = true;
        else if (a == "-q" || a == "--quiet") o.quiet = true;
        else if (a == "--pause") o.pause = true;
        else if (a == "--file") o.file = need("--file");
        else if (a == "--runs") o.runs = std::stoi(need("--runs"));
        else if (a == "--top") o.top = std::stoi(need("--top"));
        else if (a == "--decoder") {
            std::string d = need("--decoder");
            if (d == "tree") o.decoder = huff::DecoderKind::Tree;
            else if (d == "table") o.decoder = huff::DecoderKind::Table;
            else throw huff::HuffmanError("--decoder must be 'table' or 'tree'");
        } else if (a == "-h" || a == "--help") o.command = "help";
        else if (a == "-v" || a == "--version") o.command = "version";
        else if (o.command.empty()) o.command = a;
        else o.positional.push_back(a);
    }
    return o;
}

} // namespace

int main(int argc, char** argv) {
    enableColor();
    try {
        Options o = parse(argc, argv);
        if (o.json) g_color = false;
        if (o.command.empty() || o.command == "help") { usage(); return o.command.empty() ? 1 : 0; }
        if (o.command == "version") { std::printf("huffman %s\n", kVersionString); return 0; }
        if (o.command == "compress" || o.command == "c") return cmdCompress(o);
        if (o.command == "decompress" || o.command == "d") return cmdDecompress(o);
        if (o.command == "verify") return cmdVerify(o);
        if (o.command == "info") return cmdInfo(o);
        if (o.command == "analyze" || o.command == "stats") return cmdAnalyze(o);
        if (o.command == "bench") return cmdBench(o);
        if (o.command == "demo") return cmdDemo(o);
        std::fprintf(stderr, "unknown command '%s' (try --help)\n", o.command.c_str());
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s%serror:%s %s\n", BOLD, RED, RESET, e.what());
        return 1;
    }
}
