#pragma once
// Lyrics lookup: local .lrc files and the LRCLIB online service.

#include <jni.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Lrc.hpp"
#include "Store.hpp"

namespace cl {

struct FetchResult {
    enum class Status { Ok, NotFound, Timeout, NetError, Offline };
    Status status = Status::NotFound;
    TrackInfo track;
    Lyrics lyrics;
    std::string synced;  // raw text, kept so it can be written to the cache
    std::string plain;
    std::string origin;  // "cache", "local", "online"
    std::string message;
};

// Searches *.lrc / *.txt files whose file name matches the query tokens.
FetchResult lookupLocal(const std::string& query, const std::vector<std::filesystem::path>& dirs);

// Picks the best result from an LRCLIB /api/search response body.
FetchResult parseOnlineResponse(const std::string& body, const std::string& query);

// LRCLIB search (https://lrclib.net). Blocking.
FetchResult lookupOnline(JavaVM* vm, const std::string& query, int timeoutMs);

// Lists user supplied tracks (file names like "Artist - Title.lrc").
std::vector<TrackInfo> listLocalTracks(const std::vector<std::filesystem::path>& dirs);

// Splits "Artist - Title" (artist first). Falls back to title only.
TrackInfo parseTrackName(const std::string& text);

// Built-in list of instrumental Minecraft tracks for the "Vanilla" music source.
std::vector<TrackInfo> vanillaTracks();

}  // namespace cl
