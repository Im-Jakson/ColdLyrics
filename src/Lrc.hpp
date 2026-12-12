#pragma once
// LRC / plain-text lyrics parsing.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cl {

struct LyricLine {
    int64_t ms = 0;
    std::string text;  // empty text = instrumental gap
};

struct Lyrics {
    std::vector<LyricLine> lines;
    bool synced = false;        // true when timestamps came from an LRC file
    bool instrumental = false;  // the track is known to have no lyrics

    bool empty() const { return lines.empty(); }
};

// Parses timestamped LRC text ([mm:ss.xx], several stamps per line, [offset:], <word> tags).
Lyrics parseLrc(std::string_view text);

// Splits plain text into lines and spreads them evenly over durationMs
// (or 4 s per line when the duration is unknown). `synced` stays false.
Lyrics parsePlain(std::string_view text, int64_t durationMs);

// Prefers synced lyrics, falls back to plain lyrics.
Lyrics buildLyrics(std::string_view synced, std::string_view plain, int64_t durationMs);

// Index of the last line whose time is <= posMs, or -1 before the first line.
std::ptrdiff_t findLine(const Lyrics& lyrics, int64_t posMs);

}  // namespace cl
