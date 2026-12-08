// =============================================================================
//  crc32.hpp — CRC-32 (IEEE 802.3, polynomial 0xEDB88320), slicing-by-8
//
//  Stored in the .huf header and re-computed after decompression to prove
//  the round trip is lossless. Same polynomial as zip / gzip / PNG, so the
//  values can be cross-checked with standard tools (e.g. Python zlib.crc32).
// =============================================================================
#pragma once

#include <cstdint>
#include <cstddef>
#include <array>

namespace huff {

class Crc32 {
public:
    Crc32() = default;

    void update(const std::uint8_t* p, std::size_t n) {
        const auto& T = tables();
        std::uint32_t c = ~crc_;
        while (n >= 8) {
            std::uint32_t a = c ^ (std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 |
                                   std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24);
            std::uint32_t b = std::uint32_t(p[4]) | std::uint32_t(p[5]) << 8 |
                              std::uint32_t(p[6]) << 16 | std::uint32_t(p[7]) << 24;
            c = T[7][a & 0xFF] ^ T[6][(a >> 8) & 0xFF] ^ T[5][(a >> 16) & 0xFF] ^ T[4][a >> 24] ^
                T[3][b & 0xFF] ^ T[2][(b >> 8) & 0xFF] ^ T[1][(b >> 16) & 0xFF] ^ T[0][b >> 24];
            p += 8;
            n -= 8;
        }
        while (n--) c = T[0][(c ^ *p++) & 0xFF] ^ (c >> 8);
        crc_ = ~c;
    }

    std::uint32_t value() const { return crc_; }

    static std::uint32_t of(const std::uint8_t* p, std::size_t n) {
        Crc32 c;
        c.update(p, n);
        return c.value();
    }

private:
    using Tables = std::array<std::array<std::uint32_t, 256>, 8>;

    static const Tables& tables() {
        static const Tables t = [] {
            Tables tb{};
            for (std::uint32_t i = 0; i < 256; ++i) {
                std::uint32_t c = i;
                for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                tb[0][i] = c;
            }
            for (std::uint32_t i = 0; i < 256; ++i)
                for (int s = 1; s < 8; ++s)
                    tb[s][i] = (tb[s - 1][i] >> 8) ^ tb[0][tb[s - 1][i] & 0xFF];
            return tb;
        }();
        return t;
    }

    std::uint32_t crc_ = 0;
};

} // namespace huff
