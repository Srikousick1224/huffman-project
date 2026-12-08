// =============================================================================
//  explain.hpp — step-by-step walkthrough of the algorithm (teaching mode)
//
//  Runs the real engine on a (small) input and records every stage:
//    1. frequency table          4. original vs. canonical codes
//    2. every heap merge         5. the encoded bit stream
//    3. the Huffman tree         6. the .huf bytes (header fields) + decoding
//  Used by `huffman demo` (terminal) and POST /api/explain (web "Step by step").
// =============================================================================
#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "huffman.hpp"
#include "json.hpp"
#include "report.hpp"

namespace explain {

struct TreeNode {
    int id = -1;
    int left = -1, right = -1;      // child ids (-1 for leaves)
    std::uint64_t weight = 0;
    int symbol = -1;
};

struct Walkthrough {
    std::vector<std::uint8_t> input;
    huff::Analysis analysis;                // frequencies + canonical code book
    huff::MergeTrace merges;                // every greedy merge, in order
    std::map<int, TreeNode> tree;           // the Huffman tree built by the merges
    int root = -1;
    std::array<std::string, 256> treeCode;  // code read off the merge tree (before canonicalisation)
    std::vector<std::uint8_t> compressed;   // the real .huf output
    huff::CompressionStats stats;
    std::vector<std::uint8_t> decoded;
    bool lossless = false;
};

inline std::string nodeLabel(const Walkthrough&, int id) {
    if (id < 256) return report::symbolLabel(id);
    return "N" + std::to_string(id - 255);   // N1, N2, ... in merge order
}

inline Walkthrough run(const std::vector<std::uint8_t>& input) {
    Walkthrough w;
    w.input = input;
    huff::MemorySource src(input);
    w.analysis = huff::analyze(src);
    huff::buildCodeLengths(w.analysis.freq, huff::kMaxCodeLen, nullptr, &w.merges);

    for (int s = 0; s < 256; ++s)
        if (w.analysis.freq[static_cast<std::size_t>(s)]) {
            TreeNode n;
            n.id = s;
            n.symbol = s;
            n.weight = w.analysis.freq[static_cast<std::size_t>(s)];
            w.tree[s] = n;
            w.root = s;
        }
    for (const auto& m : w.merges) {
        TreeNode n;
        n.id = m.parent;
        n.left = m.left;
        n.right = m.right;
        n.weight = m.leftWeight + m.rightWeight;
        w.tree[m.parent] = n;
        w.root = m.parent;
    }
    // codes along the merge tree (left = 0, right = 1)
    std::vector<std::pair<int, std::string>> stack;
    if (w.root >= 0) stack.push_back({w.root, ""});
    while (!stack.empty()) {
        auto [id, code] = stack.back();
        stack.pop_back();
        const TreeNode& n = w.tree[id];
        if (n.symbol >= 0) {
            w.treeCode[static_cast<std::size_t>(n.symbol)] = code.empty() ? "0" : code;
        } else {
            stack.push_back({n.left, code + "0"});
            stack.push_back({n.right, code + "1"});
        }
    }

    w.compressed = huff::compressBuffer(input, &w.stats);
    w.decoded = huff::decompressBuffer(w.compressed);
    w.lossless = w.decoded == input;
    return w;
}

// ----------------------------------------------------------------- JSON ----
inline void writeJson(json::Writer& j, const Walkthrough& w, std::size_t maxSymbols = 400) {
    const auto& a = w.analysis;
    j.beginObject().kv("ok", true).kv("length", static_cast<unsigned long long>(w.input.size()))
        .kv("entropy", a.entropy).kv("avgCodeLen", a.avgCodeLen).kv("lossless", w.lossless)
        .kv("decoded", std::string(w.decoded.begin(), w.decoded.end()));

    j.key("symbols").beginArray();
    for (int s = 0; s < 256; ++s) {
        std::size_t i = static_cast<std::size_t>(s);
        if (!a.freq[i]) continue;
        j.beginObject().kv("s", s).kv("l", report::symbolLabel(s))
            .kv("f", static_cast<unsigned long long>(a.freq[i]))
            .kv("treeCode", w.treeCode[i])
            .kv("code", report::codeString(a.book.codes[i]))
            .kv("len", static_cast<unsigned>(a.book.codes[i].len)).endObject();
    }
    j.endArray();

    j.key("merges").beginArray();
    for (const auto& m : w.merges) {
        j.beginObject()
            .kv("left", m.left).kv("leftLabel", nodeLabel(w, m.left))
            .kv("leftWeight", static_cast<unsigned long long>(m.leftWeight))
            .kv("right", m.right).kv("rightLabel", nodeLabel(w, m.right))
            .kv("rightWeight", static_cast<unsigned long long>(m.rightWeight))
            .kv("parent", m.parent).kv("parentLabel", nodeLabel(w, m.parent))
            .kv("parentWeight", static_cast<unsigned long long>(m.leftWeight + m.rightWeight))
            .endObject();
    }
    j.endArray();
    j.kv("root", w.root);

    // first symbols of the input with their canonical codes (the bit stream)
    j.key("encoded").beginArray();
    for (std::size_t i = 0; i < w.input.size() && i < maxSymbols; ++i) {
        int s = w.input[i];
        const auto& c = a.book.codes[static_cast<std::size_t>(s)];
        j.beginObject().kv("l", report::symbolLabel(s))
            .kv("code", a.book.symbolCount >= 2 ? report::codeString(c) : std::string()).endObject();
    }
    j.endArray();

    j.key("stats");
    report::writeCompression(j, w.stats);

    j.key("bytes").beginArray();
    for (std::size_t i = 0; i < w.compressed.size() && i < 600; ++i) j.value(static_cast<unsigned>(w.compressed[i]));
    j.endArray();
    j.kv("compressedSize", static_cast<unsigned long long>(w.compressed.size()));
    j.endObject();
}

// ------------------------------------------------------------- terminal ----
struct Style {
    const char *reset, *bold, *dim, *green, *cyan, *yellow, *magenta;
};

inline void printTree(const Walkthrough& w, int id, const std::string& prefix, bool isRight, bool isRoot,
                      const Style& c, const std::string& bit) {
    const TreeNode& n = w.tree.at(id);
    if (n.symbol < 0) printTree(w, n.right, prefix + (isRoot ? "" : (isRight ? "        " : "│       ")), true, false, c, "1");
    std::printf("%s%s", prefix.c_str(), isRoot ? "" : (isRight ? "┌── " : "└── "));
    if (!isRoot) std::printf("%s%s%s── ", c.yellow, bit.c_str(), c.reset);
    if (n.symbol >= 0)
        std::printf("%s%s'%s'%s (%llu)\n", c.bold, c.cyan, report::symbolLabel(n.symbol).c_str(), c.reset,
                    static_cast<unsigned long long>(n.weight));
    else
        std::printf("%s%s(%llu)%s\n", c.dim, nodeLabel(w, id).c_str(), static_cast<unsigned long long>(n.weight), c.reset);
    if (n.symbol < 0) printTree(w, n.left, prefix + (isRoot ? "" : (isRight ? "│       " : "        ")), false, false, c, "0");
}

} // namespace explain
