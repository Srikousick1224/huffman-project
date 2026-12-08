// =============================================================================
//  huffman.hpp — public API of the Huffman compression engine
//
//  Design highlights
//    * Works on raw bytes (alphabet of 256 symbols), so any file type works.
//    * Two-pass streaming: pass 1 counts frequencies + CRC-32, pass 2 encodes.
//      Memory use is O(1) w.r.t. file size (fixed 1 MiB buffers).
//    * Canonical Huffman codes: the header stores only code lengths
//      (32-byte presence bitmap + 1 byte per used symbol), never the tree
//      or the 2 KiB frequency table.
//    * Code lengths are limited to 32 bits (frequency rescaling), so codes
//      always fit in a machine word even for adversarial (Fibonacci) inputs.
//    * Two decoders: a classic bit-by-bit tree walk and a fast table-driven
//      canonical decoder (11-bit lookup + canonical fallback).
//    * CRC-32 integrity check, magic number + version, Kraft-inequality and
//      truncation checks reject corrupted input instead of crashing.
//
//  .huf file format (all integers little-endian)
//    off  size  field
//    0    4     magic "HUF1"
//    4    1     format version (1)
//    5    1     flags  bit0 = code lengths were limited to 32 bits
//                      bit1 = single-symbol input (no payload needed)
//    6    8     original size in bytes
//    14   4     CRC-32 of the original data
//    18   1     padding bits in the last payload byte (0..7)
//    19   2     n = number of distinct byte values (0..256)
//    21   32    presence bitmap: bit (i & 7) of byte (i >> 3) set => byte i used
//    53   n     code length of every used byte, in increasing byte order
//    53+n ...   payload: canonical Huffman codes, packed MSB-first
//    (when n == 0 the header is just the first 21 bytes)
// =============================================================================
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "stream.hpp"

namespace huff {

constexpr unsigned kMaxCodeLen   = 32;   // hard limit for code lengths
constexpr unsigned kLookupBits   = 11;   // table decoder: first-level table size 2^11
constexpr std::uint8_t kVersion  = 1;
constexpr std::size_t kFixedHeaderSize = 21;
constexpr std::size_t kBitmapSize      = 32;
constexpr std::size_t kChunkSize       = 1 << 20; // 1 MiB I/O buffers

enum HeaderFlags : std::uint8_t {
    kFlagLengthLimited = 0x01,
    kFlagSingleSymbol  = 0x02,
};

using FreqTable = std::array<std::uint64_t, 256>;
using LenTable  = std::array<std::uint8_t, 256>;

struct Code {
    std::uint32_t bits = 0;  // right-aligned code value
    std::uint8_t  len  = 0;  // 0 = symbol unused
};

struct CodeBook {
    std::array<Code, 256> codes{};
    LenTable lengths{};
    unsigned maxLen = 0;
    unsigned symbolCount = 0;
    bool lengthLimited = false;
};

enum class DecoderKind { Table, Tree };

struct Header {
    std::uint8_t  version = kVersion;
    std::uint8_t  flags = 0;
    std::uint64_t originalSize = 0;
    std::uint32_t crc32 = 0;
    std::uint8_t  paddingBits = 0;
    std::uint16_t symbolCount = 0;
    LenTable      lengths{};
    std::size_t   headerBytes = 0;   // total size of the header on disk
};

struct CompressionStats {
    std::uint64_t originalSize = 0;
    std::uint64_t compressedSize = 0;   // header + payload
    std::uint64_t headerSize = 0;
    std::uint64_t payloadSize = 0;
    std::uint64_t naiveHeaderSize = 0;  // what a raw 256 x u64 frequency table would cost
    std::uint64_t payloadBits = 0;
    unsigned uniqueSymbols = 0;
    unsigned maxCodeLen = 0;
    unsigned paddingBits = 0;
    bool lengthLimited = false;
    double entropy = 0.0;        // Shannon entropy, bits / symbol
    double avgCodeLen = 0.0;     // achieved bits / symbol (payload only)
    double efficiency = 0.0;     // entropy / avgCodeLen  (1.0 = optimal)
    double ratio = 0.0;          // compressed / original
    double spaceSavings = 0.0;   // 1 - ratio  (as a fraction)
    double millis = 0.0;
    double throughputMBs = 0.0;  // original MB (1e6 B) per second
    std::uint32_t crc32 = 0;
};

struct DecompressionStats {
    std::uint64_t compressedSize = 0;
    std::uint64_t originalSize = 0;
    unsigned uniqueSymbols = 0;
    std::uint32_t storedCrc = 0;
    std::uint32_t computedCrc = 0;
    bool crcOk = false;
    DecoderKind decoder = DecoderKind::Table;
    double millis = 0.0;
    double throughputMBs = 0.0;  // decompressed MB per second
};

// Everything needed to visualise / explain a compression run.
struct Analysis {
    FreqTable freq{};
    CodeBook  book;
    std::uint64_t total = 0;
    std::uint32_t crc32 = 0;
    double entropy = 0.0;
    double avgCodeLen = 0.0;
};

// ---------------------------------------------------------------- building --
// Pass 1: frequency table (+ optional CRC of the data).
FreqTable countFrequencies(ByteSource& in, std::uint32_t* crcOut = nullptr, std::uint64_t* totalOut = nullptr);

// One greedy merge of the two lightest subtrees (for teaching / visualisation).
// Node ids: 0..255 are leaves (the byte value), 256 + k is the k-th merged node.
struct MergeStep {
    int left, right, parent;
    std::uint64_t leftWeight, rightWeight;
};
using MergeTrace = std::vector<MergeStep>;

// Huffman code lengths using a min-heap of std::unique_ptr<Node>.
// Lengths are guaranteed <= maxLen (frequencies are rescaled when needed).
// If `trace` is given, every merge is recorded in order.
LenTable buildCodeLengths(const FreqTable& freq, unsigned maxLen = kMaxCodeLen, bool* limited = nullptr,
                          MergeTrace* trace = nullptr);

// Canonical code assignment from code lengths (sorted by (length, symbol)).
CodeBook buildCanonicalCodes(const LenTable& lengths);

double shannonEntropy(const FreqTable& freq);
double averageCodeLength(const FreqTable& freq, const LenTable& lengths);

Analysis analyze(ByteSource& in);

// -------------------------------------------------------------- top level ---
CompressionStats   compress(ByteSource& in, ByteSink& out);
DecompressionStats decompress(ByteSource& in, ByteSink& out, DecoderKind decoder = DecoderKind::Table);
Header readHeader(ByteSource& in);   // parses + validates; throws HuffmanError

// Convenience wrappers
std::vector<std::uint8_t> compressBuffer(const std::vector<std::uint8_t>& data, CompressionStats* stats = nullptr);
std::vector<std::uint8_t> decompressBuffer(const std::vector<std::uint8_t>& data, DecompressionStats* stats = nullptr,
                                           DecoderKind decoder = DecoderKind::Table);
CompressionStats   compressFile(const std::string& inPath, const std::string& outPath);
DecompressionStats decompressFile(const std::string& inPath, const std::string& outPath,
                                  DecoderKind decoder = DecoderKind::Table);

const char* decoderName(DecoderKind k);

} // namespace huff
