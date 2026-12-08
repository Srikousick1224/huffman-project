// =============================================================================
//  rle.hpp — PackBits-style run-length encoding (baseline for experiments)
//
//  Control byte c:
//    0..127   -> copy the next c+1 literal bytes
//    129..255 -> repeat the next byte 257-c times (2..128)
//    128      -> unused
// =============================================================================
#pragma once

#include <cstdint>
#include <vector>
#include <stdexcept>

namespace rle {

inline std::vector<std::uint8_t> encode(const std::vector<std::uint8_t>& in) {
    std::vector<std::uint8_t> out;
    out.reserve(in.size() + in.size() / 128 + 1);
    std::size_t i = 0, n = in.size();
    while (i < n) {
        std::size_t run = 1;
        while (i + run < n && run < 128 && in[i + run] == in[i]) ++run;
        if (run >= 2) {
            out.push_back(static_cast<std::uint8_t>(257 - run));
            out.push_back(in[i]);
            i += run;
            continue;
        }
        // literal block: stop before the next run of >= 2
        std::size_t start = i, len = 0;
        while (i < n && len < 128) {
            if (i + 1 < n && in[i + 1] == in[i]) break;
            ++i;
            ++len;
        }
        out.push_back(static_cast<std::uint8_t>(len - 1));
        out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(start),
                   in.begin() + static_cast<std::ptrdiff_t>(start + len));
    }
    return out;
}

inline std::vector<std::uint8_t> decode(const std::vector<std::uint8_t>& in) {
    std::vector<std::uint8_t> out;
    std::size_t i = 0;
    while (i < in.size()) {
        std::uint8_t c = in[i++];
        if (c < 128) {
            std::size_t len = c + 1u;
            if (i + len > in.size()) throw std::runtime_error("rle: truncated literal");
            out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(i),
                       in.begin() + static_cast<std::ptrdiff_t>(i + len));
            i += len;
        } else if (c > 128) {
            if (i >= in.size()) throw std::runtime_error("rle: truncated run");
            out.insert(out.end(), 257u - c, in[i++]);
        }
    }
    return out;
}

} // namespace rle
