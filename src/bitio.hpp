// =============================================================================
//  bitio.hpp — bit-level I/O on top of byte streams
//
//  BitWriter packs variable-length codes MSB-first into bytes.
//  BitReader reads them back with a 64-bit look-ahead buffer so the decoder
//  can "peek" up to 32 bits at once (used by the table-driven decoder).
//
//  Both classes work on the abstract ByteSink / ByteSource interfaces from
//  stream.hpp, so the same code serves files (streaming, constant memory)
//  and in-memory buffers (used by the web server).
// =============================================================================
#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <stdexcept>

#include "stream.hpp"

namespace huff {

class BitWriter {
public:
    explicit BitWriter(ByteSink& sink, std::size_t bufferSize = 1 << 16)
        : sink_(sink) { buf_.reserve(bufferSize); cap_ = bufferSize; }

    ~BitWriter() = default;
    BitWriter(const BitWriter&) = delete;
    BitWriter& operator=(const BitWriter&) = delete;

    // Append the low `len` bits of `code`, most significant bit first.
    // len must be in [0, 32].
    inline void write(std::uint32_t code, unsigned len) {
        acc_ = (acc_ << len) | (static_cast<std::uint64_t>(code) & ((len == 32) ? 0xFFFFFFFFull : ((1ull << len) - 1)));
        nbits_ += len;
        totalBits_ += len;
        while (nbits_ >= 8) {
            nbits_ -= 8;
            buf_.push_back(static_cast<std::uint8_t>(acc_ >> nbits_));
            if (buf_.size() >= cap_) flushBuffer();
        }
        // keep only the bits that are still pending (avoids overflow of acc_)
        acc_ &= (nbits_ == 0) ? 0 : ((1ull << nbits_) - 1);
    }

    // Pad the final partial byte with zeros and flush everything to the sink.
    // Returns the number of padding bits that were added (0..7).
    unsigned finish() {
        unsigned pad = 0;
        if (nbits_ > 0) {
            pad = 8 - nbits_;
            buf_.push_back(static_cast<std::uint8_t>(acc_ << pad));
            nbits_ = 0;
            acc_ = 0;
        }
        flushBuffer();
        return pad;
    }

    std::uint64_t totalBits() const { return totalBits_; }

private:
    void flushBuffer() {
        if (!buf_.empty()) {
            sink_.write(buf_.data(), buf_.size());
            buf_.clear();
        }
    }

    ByteSink& sink_;
    std::vector<std::uint8_t> buf_;
    std::size_t cap_ = 0;
    std::uint64_t acc_ = 0;     // pending bits (right-aligned)
    unsigned nbits_ = 0;        // number of pending bits in acc_ (< 8 after write)
    std::uint64_t totalBits_ = 0;
};

class BitReader {
public:
    explicit BitReader(ByteSource& src, std::size_t bufferSize = 1 << 16)
        : src_(src), buf_(bufferSize) {}

    BitReader(const BitReader&) = delete;
    BitReader& operator=(const BitReader&) = delete;

    // Look at the next `n` bits (n <= 32) without consuming them.
    // Past the end of the stream, zero bits are supplied; the caller is
    // responsible for not decoding beyond the known symbol count.
    inline std::uint32_t peek(unsigned n) {
        if (nbits_ < n) refill();
        return static_cast<std::uint32_t>((acc_ >> (nbits_ - n)) & ((n == 32) ? 0xFFFFFFFFull : ((1ull << n) - 1)));
    }

    inline void consume(unsigned n) {
        nbits_ -= n;
        consumedBits_ += n;
    }

    inline unsigned readBit() {
        std::uint32_t b = peek(1);
        consume(1);
        return b;
    }

    inline std::uint32_t read(unsigned n) {
        std::uint32_t v = peek(n);
        consume(n);
        return v;
    }

    // Number of real (non-padding) bits that were available from the source.
    std::uint64_t availableBits() const { return availableBits_; }
    std::uint64_t consumedBits() const { return consumedBits_; }
    bool overrun() const { return consumedBits_ > availableBits_ && eof_; }

private:
    void refill() {
        // Fill acc_ up to 56+ bits.
        while (nbits_ <= 56) {
            if (pos_ == len_) {
                if (eof_) {
                    // supply zero padding
                    acc_ <<= 8;
                    nbits_ += 8;
                    continue;
                }
                len_ = src_.read(buf_.data(), buf_.size());
                pos_ = 0;
                if (len_ == 0) { eof_ = true; continue; }
            }
            acc_ = (acc_ << 8) | buf_[pos_++];
            nbits_ += 8;
            availableBits_ += 8;
        }
    }

    ByteSource& src_;
    std::vector<std::uint8_t> buf_;
    std::size_t pos_ = 0, len_ = 0;
    bool eof_ = false;
    std::uint64_t acc_ = 0;
    unsigned nbits_ = 0;
    std::uint64_t availableBits_ = 0;
    std::uint64_t consumedBits_ = 0;
};

} // namespace huff
