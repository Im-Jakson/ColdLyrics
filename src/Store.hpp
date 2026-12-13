#pragma once
// Persistence: settings, favorites / history, and the offline lyrics cache.
// Everything lives in small JSON files so memory use stays minimal; only the
// track that is currently shown is kept in RAM.

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "Settings.hpp"

namespace cl {

struct TrackInfo {
    std::string title;
    std::string artist;
    int64_t durationMs = 0;
    bool instrumental = false;

    bool valid() const { return !title.empty(); }
    std::string display() const { return artist.empty() ? title : title + " - " + artist; }
    std::string query() const { return artist.empty() ? title : artist + " " + title; }
    std::string key() const;
};

struct CachedLyrics {
    TrackInfo track;
    std::string synced;
    std::string plain;
};

class Store {
public:
    void init(std::filesystem::path configDir, std::filesystem::path dataDir,
              std::filesystem::path resourceDir);

    Settings loadSettings();
    void saveSettings(const Settings& s);

    // Library (favorites, history, last played)
    void loadLibrary();
    bool isFavorite(const TrackInfo& t);
    bool toggleFavorite(const TrackInfo& t);  // returns new favorite state
    void pushHistory(const TrackInfo& t);
    std::vector<TrackInfo> favorites();
    std::vector<TrackInfo> history();
    std::optional<TrackInfo> lastTrack();

    // Per-song lyric timing correction in ms (positive = lyrics appear later).
    int64_t syncOffset(const TrackInfo& t);
    void setSyncOffset(const TrackInfo& t, int64_t ms);

    // Lyrics cache
    std::optional<CachedLyrics> readCache(const std::string& queryKey);
    void writeCache(const std::string& queryKey, const CachedLyrics& value);
    size_t cacheCount();
    size_t clearCache();

    // Directories that may contain user supplied .lrc files.
    std::vector<std::filesystem::path> localLyricDirs() const;
    std::vector<std::filesystem::path> localMusicDirs() const;

private:
    void saveLibraryLocked();
    void trimCacheLocked();

    mutable std::mutex mu_;
    std::filesystem::path configDir_;
    std::filesystem::path dataDir_;
    std::filesystem::path resourceDir_;
    std::vector<TrackInfo> favorites_;
    std::vector<TrackInfo> history_;
    std::optional<TrackInfo> last_;
    std::map<std::string, int64_t> offsets_;
};

}  // namespace cl
