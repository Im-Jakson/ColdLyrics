#pragma once
// Small shared helpers: logging, UTF-8 and string utilities.

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cl {

inline constexpr const char* kTag = "ColdLyrics";

// Debug logging is only emitted while the "Debug Mode" setting is on.
extern std::atomic<bool> gDebug;

void logInfo(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logWarn(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logError(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logDebug(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

std::string trim(std::string_view s);

// Lower-cased alphanumeric tokens (bytes >= 0x80 are kept so non-Latin titles match).
std::vector<std::string> tokenize(std::string_view s);

// Order-independent key: sorted tokens joined by a space. "Artist - Title" and
// "Title Artist" produce the same key, which makes cache lookups forgiving.
std::string normalizeKey(std::string_view s);

size_t utf8Length(std::string_view s);
std::string utf8Truncate(std::string_view s, size_t maxCodepoints);
void appendUtf8(std::string& out, uint32_t codepoint);
bool popUtf8(std::string& s);

std::string urlEncode(std::string_view s);

// "m:ss"
std::string formatTime(int64_t ms);

// Stable 64-bit FNV-1a hash rendered as 16 hex chars (used for cache file names).
std::string hashHex(std::string_view s);

}  // namespace cl
