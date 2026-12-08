// =============================================================================
//  json.hpp — tiny streaming JSON writer (no dependencies)
//  Used by the CLI (--json) and by the web server's REST API.
// =============================================================================
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace json {

class Writer {
public:
    Writer& beginObject() { sep(); out_ += '{'; first_.push_back(true); return *this; }
    Writer& endObject()   { out_ += '}'; first_.pop_back(); return *this; }
    Writer& beginArray()  { sep(); out_ += '['; first_.push_back(true); return *this; }
    Writer& endArray()    { out_ += ']'; first_.pop_back(); return *this; }

    Writer& key(const std::string& k) {
        sep();
        str(k);
        out_ += ':';
        afterKey_ = true;
        return *this;
    }

    Writer& value(const std::string& s) { sep(); str(s); return *this; }
    Writer& value(const char* s) { return value(std::string(s)); }
    Writer& value(bool b) { sep(); out_ += b ? "true" : "false"; return *this; }
    Writer& value(int v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(unsigned v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(long v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(unsigned long v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(long long v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(unsigned long long v) { sep(); out_ += std::to_string(v); return *this; }
    Writer& value(double d) {
        sep();
        if (!std::isfinite(d)) { out_ += "null"; return *this; }
        char buf[40];
        std::snprintf(buf, sizeof buf, "%.6g", d);
        out_ += buf;
        return *this;
    }
    Writer& null() { sep(); out_ += "null"; return *this; }
    Writer& raw(const std::string& r) { sep(); out_ += r; return *this; }

    template <class T>
    Writer& kv(const std::string& k, const T& v) { key(k); return value(v); }

    const std::string& str() const { return out_; }

private:
    void sep() {
        if (afterKey_) { afterKey_ = false; return; }
        if (!first_.empty()) {
            if (!first_.back()) out_ += ',';
            first_.back() = false;
        }
    }
    void str(const std::string& s) {
        out_ += '"';
        for (unsigned char c : s) {
            switch (c) {
                case '"': out_ += "\\\""; break;
                case '\\': out_ += "\\\\"; break;
                case '\n': out_ += "\\n"; break;
                case '\r': out_ += "\\r"; break;
                case '\t': out_ += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char b[8];
                        std::snprintf(b, sizeof b, "\\u%04x", c);
                        out_ += b;
                    } else {
                        out_ += static_cast<char>(c);
                    }
            }
        }
        out_ += '"';
    }

    std::string out_;
    std::vector<bool> first_;
    bool afterKey_ = false;
};

} // namespace json
