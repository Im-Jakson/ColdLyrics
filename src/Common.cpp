#include "Common.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace cl {

std::atomic<bool> gDebug{false};

namespace {

constexpr int kPrioDebug = 3;
constexpr int kPrioInfo = 4;
constexpr int kPrioWarn = 5;
constexpr int kPrioError = 6;

void vlog(int prio, const char* fmt, va_list ap) {
#ifdef __ANDROID__
    __android_log_vprint(prio, kTag, fmt, ap);
#else
    std::fprintf(stderr, "[%s/%d] ", kTag, prio);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
#endif
}

}  // namespace

void logInfo(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(kPrioInfo, fmt, ap);
    va_end(ap);
}

void logWarn(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(kPrioWarn, fmt, ap);
    va_end(ap);
}

void logError(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(kPrioError, fmt, ap);
    va_end(ap);
}

void logDebug(const char* fmt, ...) {
    if (!gDebug.load(std::memory_order_relaxed)) return;
    va_list ap;
    va_start(ap, fmt);
    vlog(kPrioDebug, fmt, ap);
    va_end(ap);
}

std::string trim(std::string_view s) {
    size_t b = 0;
    size_t e = s.size();
    auto isSpace = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (b < e && isSpace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && isSpace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

std::vector<std::string> tokenize(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (unsigned char c : s) {
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (alnum || c >= 0x80) {
            cur.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? c + 32 : c));
        } else if (!cur.empty()) {
            out.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

std::string normalizeKey(std::string_view s) {
    auto tokens = tokenize(s);
    std::sort(tokens.begin(), tokens.end());
    std::string key;
    for (const auto& t : tokens) {
        if (!key.empty()) key.push_back(' ');
        key += t;
    }
    return key;
}

size_t utf8Length(std::string_view s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

std::string utf8Truncate(std::string_view s, size_t maxCodepoints) {
    size_t count = 0;
    size_t i = 0;
    for (; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (count == maxCodepoints) break;
            ++count;
        }
    }
    std::string out(s.substr(0, i));
    if (i < s.size()) out += "...";
    return out;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x110000) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool popUtf8(std::string& s) {
    if (s.empty()) return false;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    s.erase(i);
    return true;
}

std::string urlEncode(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        const bool unreserved = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                                (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

std::string formatTime(int64_t ms) {
    if (ms < 0) ms = 0;
    const int64_t total = ms / 1000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld:%02lld", static_cast<long long>(total / 60),
                  static_cast<long long>(total % 60));
    return buf;
}

std::string hashHex(std::string_view s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

}  // namespace cl
