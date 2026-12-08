// =============================================================================
//  report.hpp — shared helpers for the CLI and the web server:
//    * JSON serialisation of statistics / analysis (incl. the code tree)
//    * peak-memory measurement (Windows + POSIX)
//    * human-readable formatting
// =============================================================================
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "huffman.hpp"
#include "json.hpp"

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <psapi.h>
#else
  #include <sys/resource.h>
#endif

namespace report {

inline std::uint64_t peakMemoryBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc))
        return static_cast<std::uint64_t>(pmc.PeakWorkingSetSize);
    return 0;
#else
  #if defined(__linux__)
    // VmHWM is the peak resident set of *this* process image. ru_maxrss is
    // not usable here: Linux preserves it across fork+exec, so a child would
    // report its (large) parent's peak.
    if (std::FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof line, f))
            if (std::sscanf(line, "VmHWM: %llu kB", &kb) == 1) break;
        std::fclose(f);
        if (kb) return kb * 1024ull;
    }
  #endif
    struct rusage ru {};
    getrusage(RUSAGE_SELF, &ru);
  #if defined(__APPLE__)
    return static_cast<std::uint64_t>(ru.ru_maxrss);
  #else
    return static_cast<std::uint64_t>(ru.ru_maxrss) * 1024ull;
  #endif
#endif
}

inline std::string humanBytes(double b) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    int u = 0;
    while (b >= 1024.0 && u < 4) { b /= 1024.0; ++u; }
    char buf[32];
    std::snprintf(buf, sizeof buf, u == 0 ? "%.0f %s" : "%.2f %s", b, units[u]);
    return buf;
}

inline std::string codeString(const huff::Code& c) {
    std::string s;
    for (int b = c.len - 1; b >= 0; --b) s += ((c.bits >> b) & 1u) ? '1' : '0';
    return s;
}

// Printable label for a byte value (used in code tables / tree viewer).
inline std::string symbolLabel(int s) {
    switch (s) {
        case ' ': return "SP";
        case '\n': return "\\n";
        case '\r': return "\\r";
        case '\t': return "\\t";
        case 0: return "NUL";
        default: break;
    }
    if (s >= 33 && s < 127) return std::string(1, static_cast<char>(s));
    char b[8];
    std::snprintf(b, sizeof b, "0x%02X", s);
    return b;
}

inline void writeCompression(json::Writer& w, const huff::CompressionStats& s) {
    w.beginObject()
        .kv("originalSize", static_cast<unsigned long long>(s.originalSize))
        .kv("compressedSize", static_cast<unsigned long long>(s.compressedSize))
        .kv("headerSize", static_cast<unsigned long long>(s.headerSize))
        .kv("payloadSize", static_cast<unsigned long long>(s.payloadSize))
        .kv("naiveHeaderSize", static_cast<unsigned long long>(s.naiveHeaderSize))
        .kv("payloadBits", static_cast<unsigned long long>(s.payloadBits))
        .kv("uniqueSymbols", s.uniqueSymbols)
        .kv("maxCodeLen", s.maxCodeLen)
        .kv("paddingBits", s.paddingBits)
        .kv("lengthLimited", s.lengthLimited)
        .kv("entropy", s.entropy)
        .kv("avgCodeLen", s.avgCodeLen)
        .kv("efficiency", s.efficiency)
        .kv("ratio", s.ratio)
        .kv("spaceSavings", s.spaceSavings)
        .kv("millis", s.millis)
        .kv("throughputMBs", s.throughputMBs);
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08X", static_cast<unsigned>(s.crc32));
    w.kv("crc32", std::string(crc)).endObject();
}

inline void writeDecompression(json::Writer& w, const huff::DecompressionStats& s) {
    char a[16], b[16];
    std::snprintf(a, sizeof a, "%08X", static_cast<unsigned>(s.storedCrc));
    std::snprintf(b, sizeof b, "%08X", static_cast<unsigned>(s.computedCrc));
    w.beginObject()
        .kv("compressedSize", static_cast<unsigned long long>(s.compressedSize))
        .kv("originalSize", static_cast<unsigned long long>(s.originalSize))
        .kv("uniqueSymbols", s.uniqueSymbols)
        .kv("storedCrc", std::string(a))
        .kv("computedCrc", std::string(b))
        .kv("crcOk", s.crcOk)
        .kv("decoder", huff::decoderName(s.decoder))
        .kv("millis", s.millis)
        .kv("throughputMBs", s.throughputMBs)
        .endObject();
}

// Canonical code tree (exactly the tree the decoder walks), with weights.
namespace detail {
struct TreeNode {
    int child[2] = {-1, -1};
    int symbol = -1;
    std::uint64_t weight = 0;
};

inline void emit(json::Writer& w, const std::vector<TreeNode>& t, int i) {
    const TreeNode& n = t[static_cast<std::size_t>(i)];
    w.beginObject().kv("w", static_cast<unsigned long long>(n.weight));
    if (n.symbol >= 0) {
        w.kv("s", n.symbol).kv("l", symbolLabel(n.symbol));
    } else {
        w.key("c").beginArray();
        for (int k = 0; k < 2; ++k) {
            if (n.child[k] >= 0) emit(w, t, n.child[k]);
            else w.null();
        }
        w.endArray();
    }
    w.endObject();
}

inline std::uint64_t sumWeights(std::vector<TreeNode>& t, int i) {
    TreeNode& n = t[static_cast<std::size_t>(i)];
    if (n.symbol >= 0) return n.weight;
    std::uint64_t s = 0;
    for (int k = 0; k < 2; ++k)
        if (t[static_cast<std::size_t>(i)].child[k] >= 0) s += sumWeights(t, t[static_cast<std::size_t>(i)].child[k]);
    t[static_cast<std::size_t>(i)].weight = s;
    return s;
}
} // namespace detail

inline void writeTree(json::Writer& w, const huff::Analysis& a) {
    using detail::TreeNode;
    const auto& book = a.book;
    if (book.symbolCount == 0) { w.null(); return; }
    std::vector<TreeNode> t(1);
    if (book.symbolCount == 1) {
        for (int s = 0; s < 256; ++s)
            if (book.lengths[s]) { t[0].symbol = s; t[0].weight = a.freq[static_cast<std::size_t>(s)]; }
        detail::emit(w, t, 0);
        return;
    }
    for (int s = 0; s < 256; ++s) {
        const huff::Code& c = book.codes[static_cast<std::size_t>(s)];
        if (!c.len) continue;
        int cur = 0;
        for (int b = c.len - 1; b >= 0; --b) {
            int bit = (c.bits >> b) & 1;
            if (t[static_cast<std::size_t>(cur)].child[bit] < 0) {
                t[static_cast<std::size_t>(cur)].child[bit] = static_cast<int>(t.size());
                t.emplace_back();
            }
            cur = t[static_cast<std::size_t>(cur)].child[bit];
        }
        t[static_cast<std::size_t>(cur)].symbol = s;
        t[static_cast<std::size_t>(cur)].weight = a.freq[static_cast<std::size_t>(s)];
    }
    detail::sumWeights(t, 0);
    detail::emit(w, t, 0);
}

inline void writeAnalysis(json::Writer& w, const huff::Analysis& a, bool includeTree = true) {
    w.beginObject()
        .kv("total", static_cast<unsigned long long>(a.total))
        .kv("uniqueSymbols", a.book.symbolCount)
        .kv("maxCodeLen", a.book.maxLen)
        .kv("lengthLimited", a.book.lengthLimited)
        .kv("entropy", a.entropy)
        .kv("avgCodeLen", a.avgCodeLen);
    w.key("freq").beginArray();
    for (auto f : a.freq) w.value(static_cast<unsigned long long>(f));
    w.endArray();
    w.key("codes").beginArray();
    for (int s = 0; s < 256; ++s) {
        const huff::Code& c = a.book.codes[static_cast<std::size_t>(s)];
        if (!c.len) continue;
        w.beginObject()
            .kv("s", s)
            .kv("l", symbolLabel(s))
            .kv("f", static_cast<unsigned long long>(a.freq[static_cast<std::size_t>(s)]))
            .kv("len", static_cast<unsigned>(c.len))
            .kv("code", codeString(c))
            .endObject();
    }
    w.endArray();
    if (includeTree) { w.key("tree"); writeTree(w, a); }
    w.endObject();
}

} // namespace report
