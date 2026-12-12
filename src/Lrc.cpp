#include "Lrc.hpp"

#include <algorithm>
#include <cstdlib>

#include "Common.hpp"

namespace cl {
namespace {

constexpr size_t kMaxLines = 3000;

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// mm:ss, mm:ss.xx, mm:ss:xx (minutes 1-3 digits, seconds 1-2 digits, fraction 1-3 digits)
bool parseTimestamp(std::string_view tag, int64_t& ms) {
    size_t i = 0;
    int64_t minutes = 0;
    size_t digits = 0;
    while (i < tag.size() && isDigit(tag[i]) && digits < 3) {
        minutes = minutes * 10 + (tag[i] - '0');
        ++i;
        ++digits;
    }
    if (digits == 0 || i >= tag.size() || tag[i] != ':') return false;
    ++i;

    int64_t seconds = 0;
    digits = 0;
    while (i < tag.size() && isDigit(tag[i]) && digits < 2) {
        seconds = seconds * 10 + (tag[i] - '0');
        ++i;
        ++digits;
    }
    if (digits == 0) return false;

    int64_t fraction = 0;
    if (i < tag.size()) {
        if (tag[i] != '.' && tag[i] != ':') return false;
        ++i;
        int64_t scale = 100;
        digits = 0;
        while (i < tag.size() && isDigit(tag[i]) && digits < 3) {
            fraction += (tag[i] - '0') * scale;
            scale /= 10;
            ++i;
            ++digits;
        }
        if (digits == 0 || i != tag.size()) return false;
    }
    ms = (minutes * 60 + seconds) * 1000 + fraction;
    return true;
}

// Removes enhanced-LRC word tags such as <00:12.50>.
std::string stripWordTags(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '<') {
            const size_t close = text.find('>', i);
            int64_t ignored = 0;
            if (close != std::string_view::npos &&
                parseTimestamp(text.substr(i + 1, close - i - 1), ignored)) {
                i = close + 1;
                continue;
            }
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

}  // namespace

Lyrics parseLrc(std::string_view text) {
    Lyrics result;
    int64_t offsetMs = 0;

    size_t pos = 0;
    while (pos <= text.size() && result.lines.size() < kMaxLines) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol + 1;

        // Skip a UTF-8 BOM on the first line.
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
            line.remove_prefix(3);
        }

        std::vector<int64_t> stamps;
        size_t p = 0;
        while (p < line.size() && line[p] == '[') {
            const size_t close = line.find(']', p);
            if (close == std::string_view::npos) break;
            const std::string_view tag = line.substr(p + 1, close - p - 1);
            int64_t ms = 0;
            if (parseTimestamp(tag, ms)) {
                stamps.push_back(ms);
            } else if (tag.size() > 7 && tag.substr(0, 7) == "offset:") {
                const std::string value = trim(tag.substr(7));
                offsetMs = std::strtoll(value.c_str(), nullptr, 10);
            } else if (stamps.empty()) {
                // Metadata tag ([ar:..], [ti:..]) or something that is not a time stamp.
                p = close + 1;
                continue;
            } else {
                break;
            }
            p = close + 1;
        }
        if (stamps.empty()) continue;

        const std::string content = trim(stripWordTags(line.substr(p)));
        for (int64_t ms : stamps) {
            LyricLine l;
            l.ms = ms;
            l.text = content;
            result.lines.push_back(std::move(l));
            if (result.lines.size() >= kMaxLines) break;
        }
    }

    if (offsetMs != 0) {
        for (auto& l : result.lines) l.ms = std::max<int64_t>(0, l.ms - offsetMs);
    }
    std::stable_sort(result.lines.begin(), result.lines.end(),
                     [](const LyricLine& a, const LyricLine& b) { return a.ms < b.ms; });
    result.synced = !result.lines.empty();
    return result;
}

Lyrics parsePlain(std::string_view text, int64_t durationMs) {
    Lyrics result;
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= text.size() && lines.size() < kMaxLines) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string line = trim(text.substr(pos, eol - pos));
        pos = eol + 1;
        if (!line.empty()) lines.push_back(std::move(line));
    }
    const int64_t n = static_cast<int64_t>(lines.size());
    for (int64_t i = 0; i < n; ++i) {
        LyricLine l;
        l.ms = durationMs > 0 ? (durationMs * i) / n : i * 4000;
        l.text = std::move(lines[static_cast<size_t>(i)]);
        result.lines.push_back(std::move(l));
    }
    result.synced = false;
    return result;
}

Lyrics buildLyrics(std::string_view synced, std::string_view plain, int64_t durationMs) {
    if (!trim(synced).empty()) {
        Lyrics l = parseLrc(synced);
        if (!l.empty()) return l;
    }
    if (!trim(plain).empty()) return parsePlain(plain, durationMs);
    return {};
}

std::ptrdiff_t findLine(const Lyrics& lyrics, int64_t posMs) {
    const auto it = std::upper_bound(lyrics.lines.begin(), lyrics.lines.end(), posMs,
                                     [](int64_t value, const LyricLine& l) { return value < l.ms; });
    return static_cast<std::ptrdiff_t>(it - lyrics.lines.begin()) - 1;
}

}  // namespace cl
