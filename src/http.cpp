// =============================================================================
//  http.cpp — implementation of the minimal HTTP/1.1 server
// =============================================================================
#include "http.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

#include "json.hpp"

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using socket_t = SOCKET;
  #define CLOSESOCK closesocket
  #define BAD_SOCKET INVALID_SOCKET
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
  #include <signal.h>
  using socket_t = int;
  #define CLOSESOCK ::close
  #define BAD_SOCKET (-1)
#endif

namespace http {

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    std::size_t a = s.find_first_not_of(" \t");
    std::size_t b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool sendAll(socket_t s, const char* data, std::size_t n) {
    while (n > 0) {
        int chunk = static_cast<int>(std::min<std::size_t>(n, 1 << 20));
        int k = ::send(s, data, chunk, 0);
        if (k <= 0) return false;
        data += k;
        n -= static_cast<std::size_t>(k);
    }
    return true;
}

void sendResponse(socket_t s, const Response& r, bool headOnly = false) {
    std::string head = "HTTP/1.1 " + std::to_string(r.status) + " " + statusText(r.status) + "\r\n";
    head += "Content-Type: " + r.contentType + "\r\n";
    head += "Content-Length: " + std::to_string(r.body.size()) + "\r\n";
    head += "Connection: close\r\n";
    head += "X-Content-Type-Options: nosniff\r\n";
    head += "Server: huffman-server/1.0\r\n";
    for (const auto& h : r.headers) head += h.first + ": " + h.second + "\r\n";
    head += "\r\n";
    if (sendAll(s, head.data(), head.size()) && !headOnly) sendAll(s, r.body.data(), r.body.size());
}

void parseQuery(const std::string& q, std::map<std::string, std::string>& out) {
    std::size_t i = 0;
    while (i <= q.size()) {
        std::size_t amp = q.find('&', i);
        if (amp == std::string::npos) amp = q.size();
        std::string part = q.substr(i, amp - i);
        if (!part.empty()) {
            std::size_t eq = part.find('=');
            if (eq == std::string::npos) out[urlDecode(part)] = "";
            else out[urlDecode(part.substr(0, eq))] = urlDecode(part.substr(eq + 1));
        }
        i = amp + 1;
    }
}

} // namespace

void Response::error(int code, const std::string& message) {
    json::Writer w;
    w.beginObject().kv("error", message).kv("status", code).endObject();
    json(w.str(), code);
}

std::string urlDecode(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            o += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else if (s[i] == '+') {
            o += ' ';
        } else {
            o += s[i];
        }
    }
    return o;
}

std::string statusText(int code) {
    switch (code) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 422: return "Unprocessable Entity";
        case 500: return "Internal Server Error";
        default: return "Status";
    }
}

std::string mimeType(const std::string& path) {
    std::string ext;
    std::size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) ext = lower(path.substr(dot + 1));
    if (ext == "html" || ext == "htm") return "text/html; charset=utf-8";
    if (ext == "css") return "text/css; charset=utf-8";
    if (ext == "js") return "text/javascript; charset=utf-8";
    if (ext == "json") return "application/json; charset=utf-8";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "ico") return "image/x-icon";
    if (ext == "txt" || ext == "md" || ext == "csv" || ext == "log") return "text/plain; charset=utf-8";
    if (ext == "woff2") return "font/woff2";
    return "application/octet-stream";
}

void Server::serveClient(std::intptr_t rawSock, std::string remote) {
    socket_t s = static_cast<socket_t>(rawSock);
    Response res;
    try {
        // ---- read header block
        std::string buf;
        char tmp[16384];
        std::size_t headerEnd = std::string::npos;
        while (headerEnd == std::string::npos) {
            int k = ::recv(s, tmp, sizeof tmp, 0);
            if (k <= 0) { CLOSESOCK(s); return; }
            buf.append(tmp, static_cast<std::size_t>(k));
            headerEnd = buf.find("\r\n\r\n");
            if (buf.size() > 64 * 1024 && headerEnd == std::string::npos) {
                res.error(400, "request header too large");
                sendResponse(s, res);
                CLOSESOCK(s);
                return;
            }
        }

        Request req;
        req.remote = remote;
        std::string head = buf.substr(0, headerEnd);
        std::size_t lineEnd = head.find("\r\n");
        std::string requestLine = head.substr(0, lineEnd);
        {
            std::size_t a = requestLine.find(' ');
            std::size_t b = requestLine.find(' ', a + 1);
            if (a == std::string::npos || b == std::string::npos) throw std::runtime_error("malformed request line");
            req.method = requestLine.substr(0, a);
            std::string target = requestLine.substr(a + 1, b - a - 1);
            std::size_t q = target.find('?');
            req.path = urlDecode(target.substr(0, q));
            if (q != std::string::npos) parseQuery(target.substr(q + 1), req.query);
        }
        std::size_t pos = lineEnd == std::string::npos ? head.size() : lineEnd + 2;
        while (pos < head.size()) {
            std::size_t e = head.find("\r\n", pos);
            if (e == std::string::npos) e = head.size();
            std::string line = head.substr(pos, e - pos);
            std::size_t colon = line.find(':');
            if (colon != std::string::npos) req.headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
            pos = e + 2;
        }

        // ---- read body
        std::uint64_t contentLength = 0;
        std::string cl = req.header("content-length");
        if (!cl.empty()) contentLength = std::stoull(cl);
        if (contentLength > maxBody_) {
            res.error(413, "file too large for the web demo (limit " + std::to_string(maxBody_ >> 20) +
                               " MB) - use the command-line tool instead");
            sendResponse(s, res);
            CLOSESOCK(s);
            return;
        }
        req.body.reserve(static_cast<std::size_t>(contentLength));
        std::size_t already = buf.size() - (headerEnd + 4);
        req.body.insert(req.body.end(), buf.begin() + static_cast<std::ptrdiff_t>(headerEnd + 4), buf.end());
        (void)already;
        std::vector<char> big(1 << 20);
        while (req.body.size() < contentLength) {
            int want = static_cast<int>(std::min<std::uint64_t>(big.size(), contentLength - req.body.size()));
            int k = ::recv(s, big.data(), want, 0);
            if (k <= 0) { CLOSESOCK(s); return; }
            req.body.insert(req.body.end(), big.begin(), big.begin() + k);
        }
        if (req.body.size() > contentLength) req.body.resize(static_cast<std::size_t>(contentLength));

        handler_(req, res);
        sendResponse(s, res, req.method == "HEAD");
    } catch (const std::exception& e) {
        res = Response{};
        res.error(500, e.what());
        sendResponse(s, res);
    }
#if defined(_WIN32)
    ::shutdown(s, SD_SEND);
#else
    ::shutdown(s, SHUT_WR);
#endif
    CLOSESOCK(s);
}

void Server::listen(const std::string& host, int port) {
#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) throw std::runtime_error("WSAStartup failed");
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    socket_t ls = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == BAD_SOCKET) throw std::runtime_error("cannot create socket");
    int yes = 1;
#if defined(_WIN32)
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof yes);
#else
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) throw std::runtime_error("invalid host address: " + host);
    if (::bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0)
        throw std::runtime_error("cannot bind " + host + ":" + std::to_string(port) + " (port already in use?)");
    if (::listen(ls, 64) != 0) throw std::runtime_error("listen failed");

    for (;;) {
        sockaddr_in ca{};
#if defined(_WIN32)
        int len = sizeof ca;
#else
        socklen_t len = sizeof ca;
#endif
        socket_t c = ::accept(ls, reinterpret_cast<sockaddr*>(&ca), &len);
        if (c == BAD_SOCKET) continue;
#if defined(_WIN32)
        DWORD tv = 60000;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
#else
        timeval tv{60, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
#endif
        char ip[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &ca.sin_addr, ip, sizeof ip);
        std::thread(&Server::serveClient, this, static_cast<std::intptr_t>(c), std::string(ip)).detach();
    }
}

} // namespace http
