// =============================================================================
//  test_huffman.cpp — unit + property tests (no framework needed)
//  Build & run:  build\test_huffman.exe     (exit code 0 = all passed)
// =============================================================================
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "../src/bitio.hpp"
#include "../src/crc32.hpp"
#include "../src/huffman.hpp"
#include "../src/rle.hpp"

using Bytes = std::vector<std::uint8_t>;
using namespace huff;

static int g_pass = 0, g_fail = 0;
static std::string g_current;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::printf("    \x1b[31mFAIL\x1b[0m %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            throw std::runtime_error("check failed");                                     \
        }                                                                                 \
    } while (0)

#define CHECK_THROWS(expr)                                    \
    do {                                                      \
        bool threw = false;                                   \
        try { expr; } catch (const HuffmanError&) { threw = true; } \
        CHECK(threw && #expr " should throw HuffmanError");    \
    } while (0)

static void test(const char* name, const std::function<void()>& fn) {
    try {
        fn();
        ++g_pass;
        std::printf("  \x1b[32m✔\x1b[0m %s\n", name);
    } catch (const std::exception& e) {
        ++g_fail;
        std::printf("  \x1b[31m✘ %s\x1b[0m  (%s)\n", name, e.what());
    }
}

static Bytes roundTrip(const Bytes& in, DecoderKind d = DecoderKind::Table, CompressionStats* cs = nullptr) {
    Bytes c = compressBuffer(in, cs);
    return decompressBuffer(c, nullptr, d);
}

static Bytes randomBytes(std::size_t n, std::mt19937& rng, int alphabet = 256) {
    std::uniform_int_distribution<int> d(0, alphabet - 1);
    Bytes v(n);
    for (auto& b : v) b = static_cast<std::uint8_t>(d(rng));
    return v;
}

static Bytes skewed(std::size_t n, std::mt19937& rng, double p) {
    std::geometric_distribution<int> g(p);
    Bytes v(n);
    for (auto& b : v) b = static_cast<std::uint8_t>(std::min(255, g(rng)));
    return v;
}

int main() {
#if defined(_WIN32)
    std::system("");  // enables ANSI colours in the Windows console
#endif
    std::printf("\nHuffman engine test suite\n\n");
    std::mt19937 rng(12345);

    // ------------------------------------------------------------ bit I/O --
    test("BitWriter/BitReader round-trip of mixed-width codes", [&] {
        MemorySink sink;
        std::vector<std::pair<std::uint32_t, unsigned>> items;
        {
            BitWriter w(sink, 7);  // tiny buffer forces many flushes
            std::uniform_int_distribution<unsigned> len(1, 32);
            for (int i = 0; i < 5000; ++i) {
                unsigned L = len(rng);
                std::uint32_t v = static_cast<std::uint32_t>(rng()) & (L == 32 ? 0xFFFFFFFFu : ((1u << L) - 1));
                items.push_back({v, L});
                w.write(v, L);
            }
            w.finish();
        }
        MemorySource src(sink.buf);
        BitReader r(src, 5);
        for (auto& it : items) CHECK(r.read(it.second) == it.first);
    });

    test("BitWriter pads the final byte with zeros and reports padding", [&] {
        MemorySink sink;
        BitWriter w(sink);
        w.write(0b101, 3);
        CHECK(w.finish() == 5);
        CHECK(sink.buf.size() == 1 && sink.buf[0] == 0b10100000);
    });

    // -------------------------------------------------------------- CRC ---
    test("CRC-32 matches the standard check value (\"123456789\" -> CBF43926)", [&] {
        const char* s = "123456789";
        CHECK(Crc32::of(reinterpret_cast<const std::uint8_t*>(s), 9) == 0xCBF43926u);
        Bytes big = randomBytes(100003, rng);
        Crc32 inc;
        inc.update(big.data(), 7);
        inc.update(big.data() + 7, big.size() - 7);
        CHECK(inc.value() == Crc32::of(big.data(), big.size()));
    });

    // ------------------------------------------------------- code building --
    test("Huffman lengths satisfy Kraft equality and are prefix-free", [&] {
        for (int trial = 0; trial < 50; ++trial) {
            Bytes data = skewed(2000 + trial * 97, rng, 0.05 + 0.01 * trial);
            MemorySource src(data);
            FreqTable f = countFrequencies(src);
            CodeBook b = buildCanonicalCodes(buildCodeLengths(f));
            double kraft = 0;
            for (int s = 0; s < 256; ++s) if (b.lengths[s]) kraft += std::ldexp(1.0, -b.lengths[s]);
            if (b.symbolCount >= 2) CHECK(std::fabs(kraft - 1.0) < 1e-12);
            for (int x = 0; x < 256; ++x)
                for (int y = 0; y < 256; ++y) {
                    if (x == y || !b.codes[x].len || !b.codes[y].len || b.codes[x].len > b.codes[y].len) continue;
                    unsigned shift = b.codes[y].len - b.codes[x].len;
                    CHECK((b.codes[y].bits >> shift) != b.codes[x].bits);  // x is not a prefix of y
                }
        }
    });

    test("Average code length obeys Shannon bound  H <= L < H + 1", [&] {
        for (int trial = 0; trial < 40; ++trial) {
            Bytes data = skewed(5000, rng, 0.02 + 0.02 * trial);
            MemorySource src(data);
            Analysis a = analyze(src);
            if (a.book.symbolCount < 2) continue;
            CHECK(a.avgCodeLen + 1e-9 >= a.entropy);
            CHECK(a.avgCodeLen < a.entropy + 1.0);
        }
    });

    test("Textbook example: frequencies a:45 b:13 c:12 d:16 e:9 f:5 -> 224 bits", [&] {
        FreqTable f{};
        f['a'] = 45; f['b'] = 13; f['c'] = 12; f['d'] = 16; f['e'] = 9; f['f'] = 5;
        LenTable L = buildCodeLengths(f);
        std::uint64_t bits = 0;
        for (int s = 0; s < 256; ++s) bits += f[s] * L[s];
        CHECK(bits == 224);  // CLRS, section 16.3
        CHECK(L['a'] == 1);
    });

    test("Fibonacci frequencies trigger 32-bit length limiting, still lossless", [&] {
        FreqTable f{};
        std::uint64_t a = 1, b = 1;
        for (int s = 0; s < 45; ++s) { f[s] = a; std::uint64_t c = a + b; a = b; b = c; }
        bool limited = false;
        LenTable L = buildCodeLengths(f, kMaxCodeLen, &limited);
        unsigned mx = 0;
        for (auto l : L) mx = std::max<unsigned>(mx, l);
        CHECK(limited);
        CHECK(mx <= kMaxCodeLen);
        CodeBook book = buildCanonicalCodes(L);  // must not throw
        CHECK(book.symbolCount == 45);

        // a real (smaller) Fibonacci-distributed file through the whole pipeline
        Bytes data;
        a = 1; b = 1;
        for (int s = 0; s < 26; ++s) { data.insert(data.end(), a, static_cast<std::uint8_t>(s)); std::uint64_t c = a + b; a = b; b = c; }
        std::shuffle(data.begin(), data.end(), rng);
        CompressionStats cs;
        CHECK(roundTrip(data, DecoderKind::Table, &cs) == data);
        CHECK(roundTrip(data, DecoderKind::Tree) == data);
        CHECK(cs.maxCodeLen == 25);  // depth n-1 for n Fibonacci symbols, under the limit
    });

    test("Deep codes (> 11 bits) exercise the slow path of the table decoder", [&] {
        Bytes data;
        std::uint64_t a = 1, b = 1;
        for (int s = 0; s < 22; ++s) { data.insert(data.end(), a, static_cast<std::uint8_t>(s + 40)); std::uint64_t c = a + b; a = b; b = c; }
        std::shuffle(data.begin(), data.end(), rng);
        CompressionStats cs;
        CHECK(roundTrip(data, DecoderKind::Table, &cs) == data);
        CHECK(cs.maxCodeLen > kLookupBits);
    });

    // ---------------------------------------------------------- edge cases --
    test("Empty input -> 21-byte header, decodes to empty", [&] {
        Bytes e;
        CompressionStats cs;
        Bytes c = compressBuffer(e, &cs);
        CHECK(c.size() == kFixedHeaderSize);
        CHECK(decompressBuffer(c).empty());
    });

    test("Single byte input", [&] {
        Bytes one{0x42};
        CHECK(roundTrip(one) == one);
        CHECK(roundTrip(one, DecoderKind::Tree) == one);
    });

    test("1 MB of one repeated byte -> header only (entropy 0)", [&] {
        Bytes same(1 << 20, 'A');
        CompressionStats cs;
        Bytes c = compressBuffer(same, &cs);
        CHECK(c.size() == kFixedHeaderSize + kBitmapSize + 1);
        CHECK(cs.payloadSize == 0);
        CHECK(decompressBuffer(c) == same);
    });

    test("Two symbols -> exactly 1 bit per symbol", [&] {
        Bytes d = randomBytes(80000, rng, 2);
        CompressionStats cs;
        CHECK(roundTrip(d, DecoderKind::Table, &cs) == d);
        CHECK(cs.payloadSize == 10000);
        CHECK(std::fabs(cs.avgCodeLen - 1.0) < 1e-12);
    });

    test("All 256 byte values, uniform -> 8 bits per symbol", [&] {
        Bytes d;
        for (int r = 0; r < 64; ++r) for (int s = 0; s < 256; ++s) d.push_back(static_cast<std::uint8_t>(s));
        CompressionStats cs;
        CHECK(roundTrip(d, DecoderKind::Table, &cs) == d);
        CHECK(cs.maxCodeLen == 8 && cs.payloadSize == d.size());
    });

    // ------------------------------------------------------ property tests --
    test("Randomised round trips (300 cases, both decoders, varied sizes/alphabets)", [&] {
        std::uniform_int_distribution<int> sz(0, 20000), al(1, 256);
        for (int i = 0; i < 300; ++i) {
            Bytes d = (i % 3 == 0) ? skewed(static_cast<std::size_t>(sz(rng)), rng, 0.1 + (i % 7) * 0.1)
                                   : randomBytes(static_cast<std::size_t>(sz(rng)), rng, al(rng));
            Bytes c = compressBuffer(d);
            CHECK(decompressBuffer(c, nullptr, DecoderKind::Table) == d);
            CHECK(decompressBuffer(c, nullptr, DecoderKind::Tree) == d);
        }
    });

    test("Streaming file round trip across 1 MiB chunk boundaries (3.5 MB)", [&] {
        Bytes d = skewed((7u << 20) / 2 + 12345, rng, 0.07);
        const std::string a = "test_tmp_in.bin", b = "test_tmp_out.huf", c = "test_tmp_back.bin";
        { FileSink s(a); s.write(d.data(), d.size()); s.close(); }
        CompressionStats cs = compressFile(a, b);
        DecompressionStats ds = decompressFile(b, c);
        FileSource back(c);
        Bytes r(d.size() + 10);
        std::size_t got = 0, k;
        while ((k = back.read(r.data() + got, r.size() - got)) > 0) got += k;
        r.resize(got);
        std::remove(a.c_str()); std::remove(b.c_str()); std::remove(c.c_str());
        CHECK(r == d);
        CHECK(ds.crcOk && cs.crc32 == ds.computedCrc);
    });

    // ---------------------------------------------------------- corruption --
    Bytes text;
    const char* lorem = "It was the best of times, it was the worst of times, it was the age of wisdom. ";
    for (int i = 0; i < 400; ++i) text.insert(text.end(), lorem, lorem + std::strlen(lorem));
    Bytes good = compressBuffer(text);

    test("Rejects a bad magic number", [&] {
        Bytes bad = good; bad[0] = 'X';
        CHECK_THROWS(decompressBuffer(bad));
        Bytes junk = {'h', 'e', 'l', 'l', 'o'};
        CHECK_THROWS(decompressBuffer(junk));
        CHECK_THROWS(decompressBuffer(Bytes{}));
    });

    test("Rejects an unsupported version", [&] {
        Bytes bad = good; bad[4] = 99;
        CHECK_THROWS(decompressBuffer(bad));
    });

    test("Rejects a truncated header and a truncated payload", [&] {
        CHECK_THROWS(decompressBuffer(Bytes(good.begin(), good.begin() + 30)));
        CHECK_THROWS(decompressBuffer(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(good.size() / 2))));
    });

    test("Detects a flipped payload bit via CRC-32 or invalid code", [&] {
        for (std::size_t pos = 120; pos < good.size(); pos += good.size() / 25) {
            Bytes bad = good; bad[pos] ^= 0x10;
            CHECK_THROWS(decompressBuffer(bad));
        }
    });

    test("Rejects code lengths that violate the Kraft inequality", [&] {
        Bytes bad = good;
        for (std::size_t i = kFixedHeaderSize + kBitmapSize; i < kFixedHeaderSize + kBitmapSize + 8; ++i) bad[i] = 1;
        CHECK_THROWS(decompressBuffer(bad));
    });

    // ------------------------------------------------------------------ RLE --
    test("RLE baseline round trip", [&] {
        for (int i = 0; i < 100; ++i) {
            Bytes d = (i % 2) ? randomBytes(static_cast<std::size_t>(i * 37), rng, 3) : Bytes(static_cast<std::size_t>(i * 11), 7);
            CHECK(rle::decode(rle::encode(d)) == d);
        }
    });

    std::printf("\n  %d passed, %d failed\n\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
