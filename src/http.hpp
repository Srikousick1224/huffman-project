// =============================================================================
//  http.hpp — a small, dependency-free HTTP/1.1 server (Winsock / POSIX)
//
//  Deliberately minimal: one thread per connection, "Connection: close",
//  Content-Length bodies only. That is all a local single-page app needs,
//  and it keeps the project free of third-party code.
// =============================================================================
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace http {

struct Request {
    std::string method;
    std::string path;    // decoded path without query string
    std::map<std::string, std::string> query;
    std::map<std::string, std::string> headers;  // keys lower-case
    std::vector<std::uint8_t> body;
    std::string remote;

    std::string header(const std::string& k, const std::string& def = "") const {
        auto it = headers.find(k);
        return it == headers.end() ? def : it->second;
    }
    std::string param(const std::string& k, const std::string& def = "") const {
        auto it = query.find(k);
        return it == query.end() ? def : it->second;
    }
};

struct Response {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;

    void json(const std::string& j, int code = 200) {
        status = code;
        contentType = "application/json; charset=utf-8";
        body = j;
    }
    void error(int code, const std::string& message);
    void binary(std::vector<std::uint8_t>&& data, const std::string& type) {
        contentType = type;
        body.assign(data.begin(), data.end());
    }
};

using Handler = std::function<void(const Request&, Response&)>;

class Server {
public:
    explicit Server(Handler h) : handler_(std::move(h)) {}
    void setMaxBodyBytes(std::uint64_t n) { maxBody_ = n; }
    // Blocks forever (until the process exits). Throws on bind failure.
    void listen(const std::string& host, int port);

private:
    void serveClient(std::intptr_t sock, std::string remote);

    Handler handler_;
    std::uint64_t maxBody_ = 256ull << 20;
};

std::string urlDecode(const std::string& s);
std::string statusText(int code);
std::string mimeType(const std::string& path);

} // namespace http
