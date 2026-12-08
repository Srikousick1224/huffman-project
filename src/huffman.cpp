// =============================================================================
//  huffman.cpp — implementation of the Huffman compression engine
//  See huffman.hpp for the design overview and the on-disk file format.
// =============================================================================
#include "huffman.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>

#include "bitio.hpp"
#include "crc32.hpp"

namespace huff {

namespace {

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

double mbPerSec(std::uint64_t bytes, double ms) {
    return ms > 0.0 ? (static_cast<double>(bytes) / 1e6) / (ms / 1000.0) : 0.0;
}

// ------------------------------------------------------------ tree nodes ----
// The Huffman tree is owned through std::unique_ptr, so it is released
// automatically (no leaks, no manual delete) even if an exception is thrown.
struct Node {
    std::uint64_t freq = 0;
    std::uint32_t order = 0;     // creation order: deterministic tie-breaking
    int symbol = -1;             // -1 for internal nodes
    int id = -1;                 // trace id: byte value for leaves, 256+k for the k-th merge
    std::unique_ptr<Node> left;
    std::unique_ptr<Node> right;
};
using NodePtr = std::unique_ptr<Node>;

// std::push_heap / pop_heap build a max-heap w.r.t. the comparator, so we
// invert it to obtain a min-heap on (freq, order).
// (std::priority_queue cannot be used with unique_ptr because top() is const,
//  which makes it impossible to move the node out.)
struct MinHeapCmp {
    bool operator()(const NodePtr& a, const NodePtr& b) const {
        if (a->freq != b->freq) return a->freq > b->freq;
        return a->order > b->order;
    }
};

void collectDepths(const Node* n, unsigned depth, LenTable& lens, unsigned& maxDepth) {
    if (!n->left) {  // leaf (Huffman trees are full: no node has one child)
        lens[static_cast<std::size_t>(n->symbol)] = static_cast<std::uint8_t>(depth);
        maxDepth = std::max(maxDepth, depth);
        return;
    }
    collectDepths(n->left.get(), depth + 1, lens, maxDepth);
    collectDepths(n->right.get(), depth + 1, lens, maxDepth);
}

// ------------------------------------------------------------ LE helpers ----
void put16(std::uint8_t* p, std::uint16_t v) { p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8); }
void put32(std::uint8_t* p, std::uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = std::uint8_t(v >> (8 * i)); }
void put64(std::uint8_t* p, std::uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = std::uint8_t(v >> (8 * i)); }
std::uint16_t get16(const std::uint8_t* p) { return std::uint16_t(p[0] | (p[1] << 8)); }
std::uint32_t get32(const std::uint8_t* p) {
    std::uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
std::uint64_t get64(const std::uint8_t* p) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}

const std::uint8_t kMagic[4] = {'H', 'U', 'F', '1'};

void readExact(ByteSource& in, std::uint8_t* dst, std::size_t n, const char* what) {
    std::size_t got = 0;
    while (got < n) {
        std::size_t k = in.read(dst + got, n - got);
        if (k == 0) throw HuffmanError(std::string("truncated file: incomplete ") + what);
        got += k;
    }
}

std::size_t writeHeader(ByteSink& out, const Header& h) {
    std::uint8_t fixed[kFixedHeaderSize];
    std::memcpy(fixed, kMagic, 4);
    fixed[4] = h.version;
    fixed[5] = h.flags;
    put64(fixed + 6, h.originalSize);
    put32(fixed + 14, h.crc32);
    fixed[18] = h.paddingBits;
    put16(fixed + 19, h.symbolCount);
    out.write(fixed, sizeof fixed);
    std::size_t bytes = sizeof fixed;

    if (h.symbolCount > 0) {
        std::uint8_t bitmap[kBitmapSize] = {};
        std::vector<std::uint8_t> lens;
        lens.reserve(h.symbolCount);
        for (int s = 0; s < 256; ++s) {
            if (h.lengths[s]) {
                bitmap[s >> 3] |= std::uint8_t(1u << (s & 7));
                lens.push_back(h.lengths[s]);
            }
        }
        out.write(bitmap, sizeof bitmap);
        out.write(lens.data(), lens.size());
        bytes += sizeof bitmap + lens.size();
    }
    return bytes;
}

// Wraps a source and counts the bytes pulled through it.
class CountingSource final : public ByteSource {
public:
    explicit CountingSource(ByteSource& s) : s_(s) {}
    std::size_t read(std::uint8_t* d, std::size_t n) override {
        std::size_t k = s_.read(d, n);
        count += k;
        return k;
    }
    void rewind() override { s_.rewind(); count = 0; }
    std::uint64_t count = 0;

private:
    ByteSource& s_;
};

// --------------------------------------------------------------- decoders ---
// (1) Classic decoder: walk a binary trie one bit at a time.
// Both decoders write into a small stack block and hand whole blocks to the
// sink + CRC. Stores into a local array cannot alias the bit-reader state,
// so the compiler keeps that state in registers inside the hot loop.
template <class DecodeOne>
void decodeBlocks(BitReader& br, std::uint64_t count, ByteSink& sink, Crc32& crc, DecodeOne decodeOne) {
    std::uint8_t blk[16384];
    while (count > 0) {
        if (br.consumedBits() > br.availableBits()) throw HuffmanError("truncated file: payload ended early");
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(count, sizeof blk));
        for (std::size_t i = 0; i < n; ++i) blk[i] = decodeOne();
        crc.update(blk, n);
        sink.write(blk, n);
        count -= n;
    }
}

void decodeWithTree(BitReader& br, const CodeBook& book, std::uint64_t count, ByteSink& sink, Crc32& crc) {
    struct TNode {
        std::int32_t child[2] = {-1, -1};
        std::int32_t symbol = -1;
    };
    std::vector<TNode> nodes(1);
    nodes.reserve(2 * book.symbolCount);
    for (int s = 0; s < 256; ++s) {
        const Code& c = book.codes[s];
        if (!c.len) continue;
        std::size_t cur = 0;
        for (int bit = c.len - 1; bit >= 0; --bit) {
            unsigned b = (c.bits >> bit) & 1u;
            if (nodes[cur].child[b] < 0) {
                nodes[cur].child[b] = static_cast<std::int32_t>(nodes.size());
                nodes.emplace_back();
            }
            cur = static_cast<std::size_t>(nodes[cur].child[b]);
        }
        nodes[cur].symbol = s;
    }

    const TNode* t = nodes.data();
    decodeBlocks(br, count, sink, crc, [&]() -> std::uint8_t {
        std::int32_t cur = 0;
        while (t[cur].symbol < 0) {
            cur = t[cur].child[br.readBit()];
            if (cur < 0) throw HuffmanError("corrupted payload: invalid code sequence");
        }
        return static_cast<std::uint8_t>(t[cur].symbol);
    });
}

// (2) Fast decoder: one table lookup resolves every code of <= kLookupBits
//     bits; longer (rare) codes use the canonical "first code" property:
//     all codes of length L are consecutive integers starting at firstCode[L].
void decodeWithTable(BitReader& br, const CodeBook& book, std::uint64_t count, ByteSink& sink, Crc32& crc) {
    constexpr unsigned K = kLookupBits;
    std::vector<std::uint16_t> fast(std::size_t(1) << K, 0);  // (len << 8) | symbol, len 0 = slow path

    std::uint32_t firstCode[kMaxCodeLen + 1] = {};
    std::uint32_t lenCount[kMaxCodeLen + 1] = {};
    std::uint32_t firstIndex[kMaxCodeLen + 1] = {};
    std::vector<std::uint8_t> sorted;  // symbols in canonical order
    sorted.reserve(book.symbolCount);

    std::vector<int> order;
    for (int s = 0; s < 256; ++s) if (book.lengths[s]) order.push_back(s);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return book.lengths[a] != book.lengths[b] ? book.lengths[a] < book.lengths[b] : a < b;
    });
    for (std::size_t i = 0; i < order.size(); ++i) {
        int s = order[i];
        unsigned L = book.lengths[s];
        if (lenCount[L] == 0) { firstCode[L] = book.codes[s].bits; firstIndex[L] = static_cast<std::uint32_t>(i); }
        ++lenCount[L];
        sorted.push_back(static_cast<std::uint8_t>(s));
        if (L <= K) {
            std::uint32_t base = book.codes[s].bits << (K - L);
            std::uint32_t span = 1u << (K - L);
            for (std::uint32_t j = 0; j < span; ++j)
                fast[base + j] = static_cast<std::uint16_t>((L << 8) | static_cast<unsigned>(s));
        }
    }

    const unsigned maxLen = book.maxLen;
    const std::uint16_t* ft = fast.data();
    decodeBlocks(br, count, sink, crc, [&]() -> std::uint8_t {
        const std::uint16_t e = ft[br.peek(K)];
        if (e >> 8) {
            br.consume(e >> 8);
            return static_cast<std::uint8_t>(e & 0xFF);
        }
        for (unsigned L = K + 1; L <= maxLen; ++L) {
            if (!lenCount[L]) continue;
            const std::uint32_t off = br.peek(L) - firstCode[L];   // wraps if smaller
            if (off < lenCount[L]) {
                br.consume(L);
                return sorted[firstIndex[L] + off];
            }
        }
        throw HuffmanError("corrupted payload: invalid code sequence");
    });
}

} // namespace

// =============================================================== building ===
FreqTable countFrequencies(ByteSource& in, std::uint32_t* crcOut, std::uint64_t* totalOut) {
    // Four interleaved tables break the store->load dependency chain when the
    // same byte repeats (e.g. long runs), which speeds up counting.
    std::vector<std::uint64_t> t(4 * 256, 0);
    std::vector<std::uint8_t> buf(kChunkSize);
    Crc32 crc;
    std::uint64_t total = 0;
    for (;;) {
        std::size_t n = in.read(buf.data(), buf.size());
        if (n == 0) break;
        if (crcOut) crc.update(buf.data(), n);
        total += n;
        std::size_t i = 0;
        const std::uint8_t* p = buf.data();
        for (; i + 4 <= n; i += 4) {
            ++t[p[i]];
            ++t[256 + p[i + 1]];
            ++t[512 + p[i + 2]];
            ++t[768 + p[i + 3]];
        }
        for (; i < n; ++i) ++t[p[i]];
    }
    FreqTable f{};
    for (int s = 0; s < 256; ++s) f[s] = t[s] + t[256 + s] + t[512 + s] + t[768 + s];
    if (crcOut) *crcOut = crc.value();
    if (totalOut) *totalOut = total;
    return f;
}

LenTable buildCodeLengths(const FreqTable& freq, unsigned maxLen, bool* limited, MergeTrace* trace) {
    LenTable lens{};
    if (limited) *limited = false;

    int used = 0, last = -1;
    for (int s = 0; s < 256; ++s) if (freq[s]) { ++used; last = s; }
    if (used == 0) return lens;
    if (used == 1) { lens[static_cast<std::size_t>(last)] = 1; return lens; }

    std::vector<std::uint64_t> f(freq.begin(), freq.end());
    for (;;) {
        if (trace) trace->clear();
        int nextId = 256;
        std::vector<NodePtr> heap;
        heap.reserve(static_cast<std::size_t>(used));
        std::uint32_t order = 0;
        for (int s = 0; s < 256; ++s) {
            if (!f[s]) continue;
            auto n = std::make_unique<Node>();
            n->freq = f[s];
            n->order = order++;
            n->symbol = s;
            n->id = s;
            heap.push_back(std::move(n));
        }
        std::make_heap(heap.begin(), heap.end(), MinHeapCmp{});

        // Greedy merge of the two lightest subtrees: O(k log k), k <= 256.
        while (heap.size() > 1) {
            std::pop_heap(heap.begin(), heap.end(), MinHeapCmp{});
            NodePtr a = std::move(heap.back());
            heap.pop_back();
            std::pop_heap(heap.begin(), heap.end(), MinHeapCmp{});
            NodePtr b = std::move(heap.back());
            heap.pop_back();

            auto parent = std::make_unique<Node>();
            parent->freq = a->freq + b->freq;
            parent->order = order++;
            parent->id = nextId++;
            if (trace) trace->push_back({a->id, b->id, parent->id, a->freq, b->freq});
            parent->left = std::move(a);
            parent->right = std::move(b);
            heap.push_back(std::move(parent));
            std::push_heap(heap.begin(), heap.end(), MinHeapCmp{});
        }

        lens.fill(0);
        unsigned maxDepth = 0;
        collectDepths(heap.front().get(), 0, lens, maxDepth);
        if (maxDepth <= maxLen) break;

        // Too deep (only happens for Fibonacci-like distributions):
        // flatten the distribution and rebuild. Each halving keeps every used
        // symbol at frequency >= 1, so the loop always terminates (in the
        // limit all frequencies are 1 -> a balanced tree of depth 8).
        if (limited) *limited = true;
        for (auto& x : f) if (x) x = (x + 1) / 2;
    }
    return lens;
}

CodeBook buildCanonicalCodes(const LenTable& lengths) {
    CodeBook book;
    book.lengths = lengths;

    std::vector<int> syms;
    for (int s = 0; s < 256; ++s) {
        if (lengths[s] > kMaxCodeLen) throw HuffmanError("invalid code length > 32");
        if (lengths[s]) syms.push_back(s);
    }
    std::sort(syms.begin(), syms.end(), [&](int a, int b) {
        return lengths[a] != lengths[b] ? lengths[a] < lengths[b] : a < b;
    });

    std::uint64_t code = 0;
    unsigned prevLen = 0;
    for (std::size_t i = 0; i < syms.size(); ++i) {
        int s = syms[i];
        unsigned len = lengths[s];
        if (i == 0) code = 0;
        else code = (code + 1) << (len - prevLen);
        // Kraft inequality check: the code must fit in `len` bits.
        if (code >> len) throw HuffmanError("invalid code lengths (Kraft inequality violated)");
        book.codes[s].bits = static_cast<std::uint32_t>(code);
        book.codes[s].len = static_cast<std::uint8_t>(len);
        prevLen = len;
        book.maxLen = std::max(book.maxLen, len);
    }
    book.symbolCount = static_cast<unsigned>(syms.size());
    return book;
}

double shannonEntropy(const FreqTable& freq) {
    double total = 0;
    for (auto f : freq) total += static_cast<double>(f);
    if (total == 0) return 0.0;
    double h = 0.0;
    for (auto f : freq) {
        if (!f) continue;
        double p = static_cast<double>(f) / total;
        h -= p * std::log2(p);
    }
    return h;
}

double averageCodeLength(const FreqTable& freq, const LenTable& lengths) {
    double total = 0, bits = 0;
    int used = 0;
    for (int s = 0; s < 256; ++s) {
        if (!freq[s]) continue;
        ++used;
        total += static_cast<double>(freq[s]);
        bits += static_cast<double>(freq[s]) * lengths[s];
    }
    if (total == 0 || used < 2) return 0.0;  // single symbol: no payload at all
    return bits / total;
}

Analysis analyze(ByteSource& in) {
    Analysis a;
    a.freq = countFrequencies(in, &a.crc32, &a.total);
    bool limited = false;
    a.book = buildCanonicalCodes(buildCodeLengths(a.freq, kMaxCodeLen, &limited));
    a.book.lengthLimited = limited;
    a.entropy = shannonEntropy(a.freq);
    a.avgCodeLen = averageCodeLength(a.freq, a.book.lengths);
    return a;
}

// =========================================================== compression ===
CompressionStats compress(ByteSource& in, ByteSink& out) {
    const auto t0 = Clock::now();
    CompressionStats st;

    // ---- pass 1: statistics
    std::uint32_t crc = 0;
    std::uint64_t total = 0;
    FreqTable freq = countFrequencies(in, &crc, &total);

    bool limited = false;
    CodeBook book = buildCanonicalCodes(buildCodeLengths(freq, kMaxCodeLen, &limited));

    std::uint64_t payloadBits = 0;
    if (book.symbolCount >= 2)
        for (int s = 0; s < 256; ++s) payloadBits += freq[s] * book.codes[s].len;

    Header h;
    h.flags = static_cast<std::uint8_t>((limited ? kFlagLengthLimited : 0) |
                                        (book.symbolCount == 1 ? kFlagSingleSymbol : 0));
    h.originalSize = total;
    h.crc32 = crc;
    h.paddingBits = static_cast<std::uint8_t>((8 - payloadBits % 8) % 8);
    h.symbolCount = static_cast<std::uint16_t>(book.symbolCount);
    h.lengths = book.lengths;
    h.headerBytes = writeHeader(out, h);

    // ---- pass 2: encode
    if (book.symbolCount >= 2) {
        in.rewind();
        // Hot loop: the bit accumulator lives in registers and is flushed
        // 32 bits at a time (each input byte adds at most 32 bits, so a
        // chunk of n bytes produces at most 4n output bytes).
        std::uint32_t cbits[256];
        std::uint8_t clen[256];
        for (int s = 0; s < 256; ++s) { cbits[s] = book.codes[s].bits; clen[s] = book.codes[s].len; }
        std::vector<std::uint8_t> buf(kChunkSize);
        std::vector<std::uint8_t> obuf(kChunkSize * 4 + 16);
        std::uint64_t acc = 0;   // pending bits are the low `nb` bits
        unsigned nb = 0;
        std::uint64_t seen = 0;
        std::uint8_t* o = obuf.data();
        for (;;) {
            std::size_t n = in.read(buf.data(), buf.size());
            if (n == 0) break;
            seen += n;
            o = obuf.data();
            const std::uint8_t* p = buf.data();
            for (std::size_t i = 0; i < n; ++i) {
                const unsigned b = p[i];
                acc = (acc << clen[b]) | cbits[b];
                nb += clen[b];
                if (nb >= 32) {
                    nb -= 32;
                    const std::uint32_t w = static_cast<std::uint32_t>(acc >> nb);
                    o[0] = static_cast<std::uint8_t>(w >> 24);
                    o[1] = static_cast<std::uint8_t>(w >> 16);
                    o[2] = static_cast<std::uint8_t>(w >> 8);
                    o[3] = static_cast<std::uint8_t>(w);
                    o += 4;
                }
            }
            out.write(obuf.data(), static_cast<std::size_t>(o - obuf.data()));
        }
        if (seen != total) throw HuffmanError("input changed between the two passes");
        o = obuf.data();
        while (nb >= 8) { nb -= 8; *o++ = static_cast<std::uint8_t>(acc >> nb); }
        if (nb > 0) *o++ = static_cast<std::uint8_t>(acc << (8 - nb));  // zero padding
        out.write(obuf.data(), static_cast<std::size_t>(o - obuf.data()));
    }

    st.originalSize = total;
    st.headerSize = h.headerBytes;
    st.payloadBits = payloadBits;
    st.payloadSize = (payloadBits + 7) / 8;
    st.compressedSize = st.headerSize + st.payloadSize;
    st.naiveHeaderSize = kFixedHeaderSize + 256 * 8;
    st.uniqueSymbols = book.symbolCount;
    st.maxCodeLen = book.maxLen;
    st.paddingBits = h.paddingBits;
    st.lengthLimited = limited;
    st.entropy = shannonEntropy(freq);
    st.avgCodeLen = averageCodeLength(freq, book.lengths);
    st.efficiency = st.avgCodeLen > 0 ? st.entropy / st.avgCodeLen : 1.0;
    st.ratio = total ? static_cast<double>(st.compressedSize) / static_cast<double>(total) : 0.0;
    st.spaceSavings = total ? 1.0 - st.ratio : 0.0;
    st.crc32 = crc;
    st.millis = elapsedMs(t0);
    st.throughputMBs = mbPerSec(total, st.millis);
    return st;
}

// ========================================================= decompression ===
Header readHeader(ByteSource& in) {
    Header h;
    std::uint8_t fixed[kFixedHeaderSize];
    std::size_t got = 0;
    while (got < sizeof fixed) {
        std::size_t k = in.read(fixed + got, sizeof fixed - got);
        if (k == 0) break;
        got += k;
    }
    if (got < 4 || std::memcmp(fixed, kMagic, 4) != 0)
        throw HuffmanError("not a .huf file (bad magic number)");
    if (got < sizeof fixed) throw HuffmanError("truncated file: incomplete header");

    h.version = fixed[4];
    if (h.version != kVersion)
        throw HuffmanError("unsupported .huf format version " + std::to_string(h.version));
    h.flags = fixed[5];
    h.originalSize = get64(fixed + 6);
    h.crc32 = get32(fixed + 14);
    h.paddingBits = fixed[18];
    h.symbolCount = get16(fixed + 19);
    h.headerBytes = sizeof fixed;

    if (h.paddingBits > 7) throw HuffmanError("corrupted header: invalid padding");
    if (h.symbolCount > 256) throw HuffmanError("corrupted header: symbol count > 256");
    if (h.symbolCount == 0 && h.originalSize != 0) throw HuffmanError("corrupted header: no symbols for non-empty data");
    if (h.symbolCount > 0 && h.originalSize == 0) throw HuffmanError("corrupted header: symbols for empty data");
    if (((h.flags & kFlagSingleSymbol) != 0) != (h.symbolCount == 1))
        throw HuffmanError("corrupted header: inconsistent single-symbol flag");

    if (h.symbolCount > 0) {
        std::uint8_t bitmap[kBitmapSize];
        readExact(in, bitmap, sizeof bitmap, "symbol bitmap");
        std::vector<std::uint8_t> lens(h.symbolCount);
        readExact(in, lens.data(), lens.size(), "code length table");
        std::size_t k = 0;
        for (int s = 0; s < 256; ++s) {
            if (bitmap[s >> 3] & (1u << (s & 7))) {
                if (k >= lens.size()) throw HuffmanError("corrupted header: bitmap/symbol count mismatch");
                std::uint8_t L = lens[k++];
                if (L == 0 || L > kMaxCodeLen) throw HuffmanError("corrupted header: invalid code length");
                h.lengths[s] = L;
            }
        }
        if (k != lens.size()) throw HuffmanError("corrupted header: bitmap/symbol count mismatch");
        h.headerBytes += sizeof bitmap + lens.size();
    }
    return h;
}

DecompressionStats decompress(ByteSource& rawIn, ByteSink& out, DecoderKind decoder) {
    const auto t0 = Clock::now();
    CountingSource in(rawIn);
    DecompressionStats st;
    st.decoder = decoder;

    Header h = readHeader(in);
    CodeBook book = buildCanonicalCodes(h.lengths);  // also validates Kraft
    Crc32 crc;

    if (h.symbolCount == 1) {
        // Entropy is 0: no payload is stored, just repeat the only symbol.
        std::uint8_t sym = 0;
        for (int s = 0; s < 256; ++s) if (h.lengths[s]) sym = static_cast<std::uint8_t>(s);
        std::vector<std::uint8_t> blk(static_cast<std::size_t>(std::min<std::uint64_t>(h.originalSize, kChunkSize)), sym);
        for (std::uint64_t left = h.originalSize; left > 0;) {
            std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, blk.size()));
            crc.update(blk.data(), n);
            out.write(blk.data(), n);
            left -= n;
        }
    } else if (h.symbolCount >= 2) {
        BitReader br(in);
        if (decoder == DecoderKind::Tree) decodeWithTree(br, book, h.originalSize, out, crc);
        else decodeWithTable(br, book, h.originalSize, out, crc);
        if (br.consumedBits() > br.availableBits())
            throw HuffmanError("truncated file: payload ended early");
    }

    st.originalSize = h.originalSize;
    st.compressedSize = in.count;
    st.uniqueSymbols = h.symbolCount;
    st.storedCrc = h.crc32;
    st.computedCrc = crc.value();
    st.crcOk = st.storedCrc == st.computedCrc;
    if (!st.crcOk) {
        char msg[96];
        std::snprintf(msg, sizeof msg, "integrity check failed: CRC-32 %08X != stored %08X",
                      static_cast<unsigned>(st.computedCrc), static_cast<unsigned>(st.storedCrc));
        throw HuffmanError(msg);
    }
    st.millis = elapsedMs(t0);
    st.throughputMBs = mbPerSec(h.originalSize, st.millis);
    return st;
}

// ============================================================ wrappers ======
std::vector<std::uint8_t> compressBuffer(const std::vector<std::uint8_t>& data, CompressionStats* stats) {
    MemorySource src(data);
    MemorySink sink;
    sink.buf.reserve(data.size() / 2 + 64);
    CompressionStats st = compress(src, sink);
    if (stats) *stats = st;
    return std::move(sink.buf);
}

std::vector<std::uint8_t> decompressBuffer(const std::vector<std::uint8_t>& data, DecompressionStats* stats,
                                           DecoderKind decoder) {
    MemorySource src(data);
    MemorySink sink;
    DecompressionStats st = decompress(src, sink, decoder);
    if (stats) *stats = st;
    return std::move(sink.buf);
}

CompressionStats compressFile(const std::string& inPath, const std::string& outPath) {
    FileSource src(inPath);
    FileSink sink(outPath);
    CompressionStats st = compress(src, sink);
    sink.close();
    return st;
}

DecompressionStats decompressFile(const std::string& inPath, const std::string& outPath, DecoderKind decoder) {
    FileSource src(inPath);
    FileSink sink(outPath);
    DecompressionStats st = decompress(src, sink, decoder);
    sink.close();
    return st;
}

const char* decoderName(DecoderKind k) { return k == DecoderKind::Tree ? "tree" : "table"; }

} // namespace huff
