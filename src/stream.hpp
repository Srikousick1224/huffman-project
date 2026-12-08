// =============================================================================
//  stream.hpp — minimal byte source / sink abstractions
//
//  The engine never assumes the whole input fits in memory. It reads through
//  ByteSource (with rewind, because compression is two-pass) and writes
//  through ByteSink. File-backed versions use fixed 1 MiB buffers, so memory
//  use stays constant however large the file is.
// =============================================================================
#pragma once

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <stdexcept>
#include <algorithm>

namespace huff {

class HuffmanError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct ByteSource {
    virtual ~ByteSource() = default;
    // Read up to n bytes; returns 0 only at end of stream.
    virtual std::size_t read(std::uint8_t* dst, std::size_t n) = 0;
    // Restart from the beginning (needed for two-pass compression).
    virtual void rewind() = 0;
};

struct ByteSink {
    virtual ~ByteSink() = default;
    virtual void write(const std::uint8_t* src, std::size_t n) = 0;
};

// ---------------------------------------------------------------- memory ----
class MemorySource final : public ByteSource {
public:
    MemorySource(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}
    explicit MemorySource(const std::vector<std::uint8_t>& v) : data_(v.data()), size_(v.size()) {}

    std::size_t read(std::uint8_t* dst, std::size_t n) override {
        std::size_t k = std::min(n, size_ - pos_);
        if (k) std::memcpy(dst, data_ + pos_, k);
        pos_ += k;
        return k;
    }
    void rewind() override { pos_ = 0; }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_ = 0;
};

class MemorySink final : public ByteSink {
public:
    void write(const std::uint8_t* src, std::size_t n) override { buf.insert(buf.end(), src, src + n); }
    std::vector<std::uint8_t> buf;
};

// Counts bytes but stores nothing (used for "dry-run" size estimates).
class NullSink final : public ByteSink {
public:
    void write(const std::uint8_t*, std::size_t n) override { count += n; }
    std::uint64_t count = 0;
};

// ------------------------------------------------------------------ file ----
class FileSource final : public ByteSource {
public:
    explicit FileSource(const std::string& path) : path_(path) {
        f_ = std::fopen(path.c_str(), "rb");
        if (!f_) throw HuffmanError("cannot open input file: " + path);
    }
    ~FileSource() override { if (f_) std::fclose(f_); }
    FileSource(const FileSource&) = delete;
    FileSource& operator=(const FileSource&) = delete;

    std::size_t read(std::uint8_t* dst, std::size_t n) override {
        std::size_t k = std::fread(dst, 1, n, f_);
        if (k == 0 && std::ferror(f_)) throw HuffmanError("read error: " + path_);
        return k;
    }
    void rewind() override {
        std::clearerr(f_);
        if (std::fseek(f_, 0, SEEK_SET) != 0) throw HuffmanError("cannot rewind: " + path_);
    }

private:
    std::string path_;
    std::FILE* f_ = nullptr;
};

class FileSink final : public ByteSink {
public:
    explicit FileSink(const std::string& path) : path_(path) {
        f_ = std::fopen(path.c_str(), "wb");
        if (!f_) throw HuffmanError("cannot open output file: " + path);
        std::setvbuf(f_, nullptr, _IOFBF, 1 << 20);
    }
    ~FileSink() override { if (f_) std::fclose(f_); }
    FileSink(const FileSink&) = delete;
    FileSink& operator=(const FileSink&) = delete;

    void write(const std::uint8_t* src, std::size_t n) override {
        if (n && std::fwrite(src, 1, n, f_) != n) throw HuffmanError("write error: " + path_);
    }
    void close() {
        if (f_) {
            if (std::fclose(f_) != 0) { f_ = nullptr; throw HuffmanError("close error: " + path_); }
            f_ = nullptr;
        }
    }

private:
    std::string path_;
    std::FILE* f_ = nullptr;
};

} // namespace huff
