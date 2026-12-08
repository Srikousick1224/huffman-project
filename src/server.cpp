// =============================================================================
//  server.cpp — REST API + static file server for the web interface
//
//    GET  /                       web UI (web/index.html)
//    GET  /api/health             liveness + version
//    POST /api/compress?name=F    body = raw file  -> stats, analysis, tree, download id
//    POST /api/decompress?name=F  body = .huf file -> stats, download id
//    GET  /api/download/<id>      result bytes (attachment)
//    GET  /api/benchmarks         experiment results (benchmarks/results/results.json)
//    POST /api/explain            body = short text -> every step of the algorithm
//
//  Usage: huffman_server [--port 8080] [--host 127.0.0.1] [--web DIR]
//                        [--results FILE] [--max-upload-mb 256]
// =============================================================================
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <vector>

#include "explain.hpp"
#include "http.hpp"
#include "huffman.hpp"
#include "json.hpp"
#include "report.hpp"
#include "rle.hpp"

namespace {

constexpr const char* kVersion = "1.0.0";

struct Config {
    std::string host = "127.0.0.1";
    int port = 8080;
    std::string webDir;
    std::string resultsFile;
    std::uint64_t maxUploadMB = 256;
};

bool isDir(const std::string& p) {
    struct stat st {};
    return stat(p.c_str(), &st) == 0 && (st.st_mode & S_IFDIR);
}
bool isFile(const std::string& p) {
    struct stat st {};
    return stat(p.c_str(), &st) == 0 && (st.st_mode & S_IFREG);
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// ---------------------------------------------------------- result store ---
// Compressed / decompressed outputs are kept in memory for download.
// Bounded: oldest entries are evicted beyond 512 MB or 32 entries.
class ResultStore {
public:
    std::string put(std::vector<std::uint8_t>&& data, const std::string& filename, const std::string& type) {
        std::lock_guard<std::mutex> lock(m_);
        std::string id = newId();
        total_ += data.size();
        items_[id] = Item{std::move(data), filename, type};
        order_.push_back(id);
        while ((total_ > (512ull << 20) || order_.size() > 32) && order_.size() > 1) {
            auto it = items_.find(order_.front());
            if (it != items_.end()) { total_ -= it->second.data.size(); items_.erase(it); }
            order_.pop_front();
        }
        return id;
    }
    bool get(const std::string& id, std::vector<std::uint8_t>& data, std::string& filename, std::string& type) {
        std::lock_guard<std::mutex> lock(m_);
        auto it = items_.find(id);
        if (it == items_.end()) return false;
        data = it->second.data;
        filename = it->second.filename;
        type = it->second.type;
        return true;
    }

private:
    struct Item {
        std::vector<std::uint8_t> data;
        std::string filename, type;
    };
    std::string newId() {
        static const char* hex = "0123456789abcdef";
        std::string s(20, '0');
        for (auto& c : s) c = hex[rng_() & 15];
        return s;
    }
    std::mutex m_;
    std::unordered_map<std::string, Item> items_;
    std::deque<std::string> order_;
    std::uint64_t total_ = 0;
    std::mt19937_64 rng_{std::random_device{}()};
};

ResultStore g_store;
Config g_cfg;

std::string sanitizeName(std::string n, const std::string& fallback) {
    std::size_t slash = n.find_last_of("/\\");
    if (slash != std::string::npos) n = n.substr(slash + 1);
    std::string o;
    for (char c : n) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || c == '"' || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '<' || c == '>' || c == '|') continue;
        o += c;
    }
    if (o.empty() || o == "." || o == "..") o = fallback;
    if (o.size() > 200) o = o.substr(o.size() - 200);
    return o;
}

void log(const http::Request& r, const http::Response& res, double ms) {
    std::printf("  %-5s %-28s %3d  %8.2f ms  %s\n", r.method.c_str(), r.path.substr(0, 28).c_str(), res.status, ms,
                report::humanBytes(static_cast<double>(r.body.size())).c_str());
    std::fflush(stdout);
}

// --------------------------------------------------------------- handlers ---
void handleCompress(const http::Request& req, http::Response& res) {
    std::string name = sanitizeName(req.param("name", "file"), "file");
    const auto& data = req.body;

    // Analysis (frequency table, codes, canonical tree) for the visualisations.
    huff::MemorySource src(data);
    huff::Analysis a = huff::analyze(src);

    huff::CompressionStats cs;
    std::vector<std::uint8_t> out = huff::compressBuffer(data, &cs);

    // Verify the round trip on the server before reporting success.
    huff::DecompressionStats ds;
    auto back = huff::decompressBuffer(out, &ds);
    bool lossless = back == data;
    back.clear();
    back.shrink_to_fit();

    // RLE baseline size, for context
    std::size_t rleSize = data.size() <= (64u << 20) ? rle::encode(data).size() : 0;

    std::string downloadName = name + ".huf";
    std::size_t outSize = out.size();
    std::string id = g_store.put(std::move(out), downloadName, "application/octet-stream");

    json::Writer w;
    w.beginObject().kv("ok", true).kv("mode", "compress").kv("id", id).kv("filename", name)
        .kv("downloadName", downloadName).kv("outputSize", static_cast<unsigned long long>(outSize))
        .kv("lossless", lossless).kv("rleSize", static_cast<unsigned long long>(rleSize));
    w.key("compression");
    report::writeCompression(w, cs);
    w.key("verification");
    report::writeDecompression(w, ds);
    w.key("analysis");
    report::writeAnalysis(w, a, true);
    w.endObject();
    res.json(w.str());
}

void handleDecompress(const http::Request& req, http::Response& res) {
    std::string name = sanitizeName(req.param("name", "file.huf"), "file.huf");
    huff::MemorySource probe(req.body);
    huff::Header h;
    try {
        h = huff::readHeader(probe);
    } catch (const huff::HuffmanError& e) {
        res.error(422, e.what());
        return;
    }
    if (h.originalSize > (1ull << 30)) {
        res.error(413, "decompressed size exceeds the 1 GB web-demo limit; use the CLI");
        return;
    }

    huff::DecompressionStats ds;
    std::vector<std::uint8_t> out;
    try {
        out = huff::decompressBuffer(req.body, &ds, req.param("decoder") == "tree" ? huff::DecoderKind::Tree
                                                                                    : huff::DecoderKind::Table);
    } catch (const huff::HuffmanError& e) {
        res.error(422, e.what());
        return;
    }

    // Frequency analysis of the restored data (for the charts)
    huff::MemorySource src(out);
    huff::Analysis a = huff::analyze(src);

    std::string downloadName = name;
    if (downloadName.size() > 4 && downloadName.compare(downloadName.size() - 4, 4, ".huf") == 0)
        downloadName = downloadName.substr(0, downloadName.size() - 4);
    else
        downloadName += ".out";

    std::size_t outSize = out.size();
    std::string id = g_store.put(std::move(out), downloadName, "application/octet-stream");

    json::Writer w;
    w.beginObject().kv("ok", true).kv("mode", "decompress").kv("id", id).kv("filename", name)
        .kv("downloadName", downloadName).kv("outputSize", static_cast<unsigned long long>(outSize))
        .kv("headerSize", static_cast<unsigned long long>(h.headerBytes))
        .kv("maxCodeLen", a.book.maxLen);
    w.key("decompression");
    report::writeDecompression(w, ds);
    w.key("analysis");
    report::writeAnalysis(w, a, true);
    w.endObject();
    res.json(w.str());
}

// Stateless download endpoints let serverless hosts return the file in the
// same request that creates it, without relying on per-instance result storage.
void handleCompressDownload(const http::Request& req, http::Response& res) {
    std::string name = sanitizeName(req.param("name", "file"), "file");
    std::vector<std::uint8_t> out = huff::compressBuffer(req.body);
    res.binary(std::move(out), "application/octet-stream");
    res.headers.push_back({"Content-Disposition", "attachment; filename=\"" + name + ".huf\""});
    res.headers.push_back({"Cache-Control", "no-store"});
}

void handleDecompressDownload(const http::Request& req, http::Response& res) {
    std::string name = sanitizeName(req.param("name", "file.huf"), "file.huf");
    huff::MemorySource probe(req.body);
    huff::Header h;
    try {
        h = huff::readHeader(probe);
    } catch (const huff::HuffmanError& e) {
        res.error(422, e.what());
        return;
    }
    if (h.originalSize > (1ull << 30)) {
        res.error(413, "decompressed size exceeds the 1 GB web-demo limit; use the CLI");
        return;
    }

    std::vector<std::uint8_t> out;
    try {
        out = huff::decompressBuffer(req.body);
    } catch (const huff::HuffmanError& e) {
        res.error(422, e.what());
        return;
    }

    std::string downloadName = name;
    if (downloadName.size() > 4 && downloadName.compare(downloadName.size() - 4, 4, ".huf") == 0)
        downloadName = downloadName.substr(0, downloadName.size() - 4);
    else
        downloadName += ".out";
    res.binary(std::move(out), "application/octet-stream");
    res.headers.push_back({"Content-Disposition", "attachment; filename=\"" + downloadName + "\""});
    res.headers.push_back({"Cache-Control", "no-store"});
}

void handleExplain(const http::Request& req, http::Response& res) {
    if (req.body.empty()) { res.error(400, "type some text first"); return; }
    if (req.body.size() > 20000) { res.error(413, "step-by-step mode is for short texts (max 20 000 characters)"); return; }
    explain::Walkthrough w = explain::run(req.body);
    json::Writer j;
    explain::writeJson(j, w);
    res.json(j.str());
}

void handleDownload(const http::Request& req, http::Response& res) {
    std::string id = req.path.substr(std::string("/api/download/").size());
    std::vector<std::uint8_t> data;
    std::string filename, type;
    if (!g_store.get(id, data, filename, type)) {
        res.error(404, "result expired or not found - please run the operation again");
        return;
    }
    res.binary(std::move(data), type);
    res.headers.push_back({"Content-Disposition", "attachment; filename=\"" + filename + "\""});
    res.headers.push_back({"Cache-Control", "no-store"});
}

void handleStatic(const http::Request& req, http::Response& res) {
    std::string path = req.path;
    if (path.empty() || path == "/") path = "/index.html";
    if (path.find("..") != std::string::npos || path.find('\\') != std::string::npos || path.find(':') != std::string::npos) {
        res.error(400, "invalid path");
        return;
    }
    std::string full = g_cfg.webDir + path;
    if (isDir(full)) full += "/index.html";
    std::string body;
    if (!isFile(full) || !readFile(full, body)) {
        res.error(404, "not found: " + path);
        return;
    }
    res.status = 200;
    res.contentType = http::mimeType(full);
    res.body = std::move(body);
    res.headers.push_back({"Cache-Control", "no-cache"});
}

void route(const http::Request& req, http::Response& res) {
    auto t0 = std::chrono::steady_clock::now();
    try {
        const std::string& p = req.path;
        if (p == "/api/health") {
            json::Writer w;
            w.beginObject().kv("status", "ok").kv("version", kVersion).kv("engine", "canonical-huffman")
                .kv("maxUploadMB", static_cast<unsigned long long>(g_cfg.maxUploadMB)).endObject();
            res.json(w.str());
        } else if (p == "/api/compress") {
            if (req.method != "POST") res.error(405, "use POST");
            else handleCompress(req, res);
        } else if (p == "/api/decompress") {
            if (req.method != "POST") res.error(405, "use POST");
            else handleDecompress(req, res);
        } else if (p == "/api/compress/download") {
            if (req.method != "POST") res.error(405, "use POST");
            else handleCompressDownload(req, res);
        } else if (p == "/api/decompress/download") {
            if (req.method != "POST") res.error(405, "use POST");
            else handleDecompressDownload(req, res);
        } else if (p == "/api/explain") {
            if (req.method != "POST") res.error(405, "use POST");
            else handleExplain(req, res);
        } else if (p.rfind("/api/download/", 0) == 0) {
            handleDownload(req, res);
        } else if (p == "/api/benchmarks") {
            std::string body;
            if (!g_cfg.resultsFile.empty() && readFile(g_cfg.resultsFile, body)) res.json(body);
            else res.error(404, "no benchmark results yet - run: python benchmarks/run_benchmarks.py");
        } else if (p.rfind("/api/", 0) == 0) {
            res.error(404, "unknown endpoint");
        } else if (req.method == "GET" || req.method == "HEAD") {
            handleStatic(req, res);
        } else {
            res.error(405, "method not allowed");
        }
    } catch (const huff::HuffmanError& e) {
        res.error(422, e.what());
    } catch (const std::bad_alloc&) {
        res.error(413, "not enough memory for this file");
    } catch (const std::exception& e) {
        res.error(500, e.what());
    }
    log(req, res, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

std::string exeDir(const char* argv0) {
    std::string s = argv0;
    std::size_t slash = s.find_last_of("/\\");
    return slash == std::string::npos ? "." : s.substr(0, slash);
}

std::string firstExisting(const std::vector<std::string>& candidates, bool dir) {
    for (const auto& c : candidates)
        if (dir ? isDir(c) : isFile(c)) return c;
    return "";
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--port") g_cfg.port = std::stoi(next());
        else if (a == "--host") g_cfg.host = next();
        else if (a == "--web") g_cfg.webDir = next();
        else if (a == "--results") g_cfg.resultsFile = next();
        else if (a == "--max-upload-mb") g_cfg.maxUploadMB = std::stoull(next());
        else if (a == "-h" || a == "--help") {
            std::printf("usage: huffman_server [--port 8080] [--host 127.0.0.1] [--web DIR] [--results FILE] [--max-upload-mb 256]\n");
            return 0;
        }
    }
    const std::string ed = exeDir(argv[0]);
    if (g_cfg.webDir.empty())
        g_cfg.webDir = firstExisting({"web", "../web", ed + "/../web", ed + "/web", ed + "/../../web"}, true);
    if (g_cfg.webDir.empty()) {
        std::fprintf(stderr, "error: cannot find the web/ directory - pass --web <dir>\n");
        return 1;
    }
    if (g_cfg.resultsFile.empty())
        g_cfg.resultsFile = firstExisting({"benchmarks/results/results.json", "../benchmarks/results/results.json",
                                           ed + "/../benchmarks/results/results.json",
                                           ed + "/../../benchmarks/results/results.json"}, false);

    std::printf("\n  Huffman Compression Server v%s\n", kVersion);
    std::printf("  -------------------------------------------\n");
    std::printf("  Web UI     : http://%s:%d\n", g_cfg.host == "0.0.0.0" ? "localhost" : g_cfg.host.c_str(), g_cfg.port);
    std::printf("  Static dir : %s\n", g_cfg.webDir.c_str());
    std::printf("  Results    : %s\n", g_cfg.resultsFile.empty() ? "(none yet)" : g_cfg.resultsFile.c_str());
    std::printf("  Max upload : %llu MB\n", static_cast<unsigned long long>(g_cfg.maxUploadMB));
    std::printf("  Press Ctrl+C to stop.\n\n");
    std::fflush(stdout);

    try {
        http::Server server(route);
        server.setMaxBodyBytes(g_cfg.maxUploadMB << 20);
        server.listen(g_cfg.host, g_cfg.port);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
