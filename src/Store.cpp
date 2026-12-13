#include "Store.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "Common.hpp"

namespace fs = std::filesystem;
using nlohmann::json;

namespace cl {
namespace {

constexpr size_t kMaxHistory = 50;
constexpr size_t kMaxFavorites = 200;
constexpr size_t kMaxOffsets = 300;
constexpr size_t kMaxCacheFiles = 80;
constexpr uintmax_t kMaxJsonBytes = 4 * 1024 * 1024;

bool readFile(const fs::path& path, std::string& out) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > kMaxJsonBytes) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// Write to a temp file then rename, so a crash never leaves a half-written file.
bool writeFileAtomic(const fs::path& path, const std::string& data) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << data;
        if (!out.good()) return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        ec.clear();
        fs::rename(tmp, path, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

template <typename T>
T getOr(const json& j, const char* key, T fallback) {
    try {
        auto it = j.find(key);
        if (it == j.end() || it->is_null()) return fallback;
        return it->get<T>();
    } catch (...) {
        return fallback;
    }
}

json trackToJson(const TrackInfo& t) {
    return json{{"title", t.title},
                {"artist", t.artist},
                {"durationMs", t.durationMs},
                {"instrumental", t.instrumental}};
}

TrackInfo trackFromJson(const json& j) {
    TrackInfo t;
    if (!j.is_object()) return t;
    t.title = getOr<std::string>(j, "title", "");
    t.artist = getOr<std::string>(j, "artist", "");
    t.durationMs = getOr<int64_t>(j, "durationMs", 0);
    t.instrumental = getOr<bool>(j, "instrumental", false);
    return t;
}

void putUnique(std::vector<TrackInfo>& list, const TrackInfo& t, bool front, size_t cap) {
    const std::string key = t.key();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const TrackInfo& e) { return e.key() == key; }),
               list.end());
    if (front) {
        list.insert(list.begin(), t);
        if (list.size() > cap) list.resize(cap);
    } else if (list.size() < cap) {
        list.push_back(t);
    }
}

}  // namespace

std::string TrackInfo::key() const { return normalizeKey(artist + " " + title); }

void Store::init(fs::path configDir, fs::path dataDir, fs::path resourceDir) {
    std::lock_guard<std::mutex> lock(mu_);
    configDir_ = std::move(configDir);
    dataDir_ = std::move(dataDir);
    resourceDir_ = std::move(resourceDir);
    std::error_code ec;
    fs::create_directories(configDir_, ec);
    fs::create_directories(dataDir_ / "cache", ec);
    fs::create_directories(dataDir_ / "lyrics", ec);
}

Settings Store::loadSettings() {
    Settings s;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!readFile(configDir_ / "settings.json", text)) return s;
    }
    try {
        const json j = json::parse(text);
        if (!j.is_object()) return s;
        s.lyricsHud = getOr(j, "lyricsHud", s.lyricsHud);
        s.showTrackInfo = getOr(j, "showTrackInfo", s.showTrackInfo);
        s.lyricsSource = std::clamp(getOr(j, "lyricsSource", s.lyricsSource), 0, 2);
        s.musicSource = std::clamp(getOr(j, "musicSource", s.musicSource), 0, 2);
        s.displayMode = std::clamp(getOr(j, "displayMode", s.displayMode), 0, 1);
        s.animStyle = std::clamp(getOr(j, "animStyle", s.animStyle), 0, 2);
        s.animSpeed = std::clamp(getOr(j, "animSpeed", s.animSpeed), 0.5f, 2.0f);
        s.fontScale = std::clamp(getOr(j, "fontScale", s.fontScale), 0.7f, 1.6f);
        s.opacity = std::clamp(getOr(j, "opacity", s.opacity), 0.0f, 0.8f);
        s.cacheEnabled = getOr(j, "cacheEnabled", s.cacheEnabled);
        s.offlineMode = getOr(j, "offlineMode", s.offlineMode);
        s.autoSearch = getOr(j, "autoSearch", s.autoSearch);
        s.debugMode = getOr(j, "debugMode", s.debugMode);
        s.volume = std::clamp(getOr(j, "volume", s.volume), 0.0f, 1.0f);
    } catch (const std::exception& e) {
        logWarn("settings.json is invalid (%s); using defaults", e.what());
    }
    return s;
}

void Store::saveSettings(const Settings& s) {
    const json j{{"lyricsHud", s.lyricsHud},     {"showTrackInfo", s.showTrackInfo},
                 {"lyricsSource", s.lyricsSource}, {"musicSource", s.musicSource},
                 {"displayMode", s.displayMode},   {"animStyle", s.animStyle},
                 {"animSpeed", s.animSpeed},       {"fontScale", s.fontScale},
                 {"opacity", s.opacity},           {"cacheEnabled", s.cacheEnabled},
                 {"offlineMode", s.offlineMode},   {"autoSearch", s.autoSearch},
                 {"debugMode", s.debugMode}, {"volume", s.volume}};
    std::lock_guard<std::mutex> lock(mu_);
    if (!writeFileAtomic(configDir_ / "settings.json", j.dump(2))) {
        logWarn("could not write settings.json");
    }
}

void Store::loadLibrary() {
    std::string text;
    std::lock_guard<std::mutex> lock(mu_);
    favorites_.clear();
    history_.clear();
    offsets_.clear();
    last_.reset();
    if (!readFile(dataDir_ / "library.json", text)) return;
    try {
        const json j = json::parse(text);
        if (!j.is_object()) return;
        if (j.contains("favorites") && j["favorites"].is_array()) {
            for (const auto& e : j["favorites"]) {
                TrackInfo t = trackFromJson(e);
                if (t.valid()) putUnique(favorites_, t, false, kMaxFavorites);
            }
        }
        if (j.contains("history") && j["history"].is_array()) {
            for (const auto& e : j["history"]) {
                TrackInfo t = trackFromJson(e);
                if (t.valid()) putUnique(history_, t, false, kMaxHistory);
            }
        }
        if (j.contains("offsets") && j["offsets"].is_object()) {
            for (auto it = j["offsets"].begin(); it != j["offsets"].end(); ++it) {
                if (it.value().is_number_integer() && offsets_.size() < kMaxOffsets) {
                    offsets_[it.key()] = std::clamp<int64_t>(it.value().get<int64_t>(), -30000, 30000);
                }
            }
        }
        if (j.contains("last")) {
            TrackInfo t = trackFromJson(j["last"]);
            if (t.valid()) last_ = t;
        }
    } catch (const std::exception& e) {
        logWarn("library.json is invalid (%s); starting empty", e.what());
    }
}

void Store::saveLibraryLocked() {
    json fav = json::array();
    for (const auto& t : favorites_) fav.push_back(trackToJson(t));
    json hist = json::array();
    for (const auto& t : history_) hist.push_back(trackToJson(t));
    json offs = json::object();
    for (const auto& kv : offsets_) offs[kv.first] = kv.second;
    json j{{"favorites", fav}, {"history", hist}, {"offsets", offs}};
    if (last_) j["last"] = trackToJson(*last_);
    if (!writeFileAtomic(dataDir_ / "library.json", j.dump(1))) logWarn("could not write library.json");
}

bool Store::isFavorite(const TrackInfo& t) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = t.key();
    return std::any_of(favorites_.begin(), favorites_.end(),
                       [&](const TrackInfo& e) { return e.key() == key; });
}

bool Store::toggleFavorite(const TrackInfo& t) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = t.key();
    const auto it = std::find_if(favorites_.begin(), favorites_.end(),
                                 [&](const TrackInfo& e) { return e.key() == key; });
    bool nowFavorite;
    if (it != favorites_.end()) {
        favorites_.erase(it);
        nowFavorite = false;
    } else {
        putUnique(favorites_, t, true, kMaxFavorites);
        nowFavorite = true;
    }
    saveLibraryLocked();
    return nowFavorite;
}

void Store::pushHistory(const TrackInfo& t) {
    std::lock_guard<std::mutex> lock(mu_);
    putUnique(history_, t, true, kMaxHistory);
    last_ = t;
    saveLibraryLocked();
}

std::vector<TrackInfo> Store::favorites() {
    std::lock_guard<std::mutex> lock(mu_);
    return favorites_;
}

std::vector<TrackInfo> Store::history() {
    std::lock_guard<std::mutex> lock(mu_);
    return history_;
}

int64_t Store::syncOffset(const TrackInfo& t) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = offsets_.find(t.key());
    return it == offsets_.end() ? 0 : it->second;
}

void Store::setSyncOffset(const TrackInfo& t, int64_t ms) {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string key = t.key();
    if (ms == 0) {
        offsets_.erase(key);
    } else {
        if (offsets_.size() >= kMaxOffsets && offsets_.find(key) == offsets_.end()) {
            offsets_.erase(offsets_.begin());
        }
        offsets_[key] = ms;
    }
    saveLibraryLocked();
}

std::optional<TrackInfo> Store::lastTrack() {
    std::lock_guard<std::mutex> lock(mu_);
    return last_;
}

std::optional<CachedLyrics> Store::readCache(const std::string& queryKey) {
    if (queryKey.empty()) return std::nullopt;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!readFile(dataDir_ / "cache" / (hashHex(queryKey) + ".json"), text)) return std::nullopt;
    }
    try {
        const json j = json::parse(text);
        if (!j.is_object()) return std::nullopt;
        CachedLyrics c;
        c.track = trackFromJson(j.value("track", json::object()));
        c.synced = getOr<std::string>(j, "synced", "");
        c.plain = getOr<std::string>(j, "plain", "");
        if (!c.track.valid()) return std::nullopt;
        return c;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void Store::writeCache(const std::string& queryKey, const CachedLyrics& value) {
    if (queryKey.empty()) return;
    const json j{{"track", trackToJson(value.track)}, {"synced", value.synced}, {"plain", value.plain}};
    std::lock_guard<std::mutex> lock(mu_);
    if (!writeFileAtomic(dataDir_ / "cache" / (hashHex(queryKey) + ".json"), j.dump())) {
        logWarn("could not write cache entry");
        return;
    }
    trimCacheLocked();
}

void Store::trimCacheLocked() {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (fs::directory_iterator it(dataDir_ / "cache", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json") continue;
        std::error_code tec;
        files.emplace_back(fs::last_write_time(it->path(), tec), it->path());
    }
    if (files.size() <= kMaxCacheFiles) return;
    std::sort(files.begin(), files.end());  // oldest first
    for (size_t i = 0; i + kMaxCacheFiles < files.size(); ++i) {
        std::error_code rec;
        fs::remove(files[i].second, rec);
    }
}

size_t Store::cacheCount() {
    std::lock_guard<std::mutex> lock(mu_);
    std::error_code ec;
    size_t n = 0;
    for (fs::directory_iterator it(dataDir_ / "cache", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == ".json") ++n;
    }
    return n;
}

size_t Store::clearCache() {
    std::lock_guard<std::mutex> lock(mu_);
    std::error_code ec;
    size_t removed = 0;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(dataDir_ / "cache", ec), end; !ec && it != end; it.increment(ec)) {
        files.push_back(it->path());
    }
    for (const auto& f : files) {
        std::error_code rec;
        if (fs::remove(f, rec)) ++removed;
    }
    return removed;
}

std::vector<fs::path> Store::localLyricDirs() const {
    std::lock_guard<std::mutex> lock(mu_);
    return {dataDir_ / "lyrics", resourceDir_ / "lyrics"};
}

std::vector<fs::path> Store::localMusicDirs() const {
    std::lock_guard<std::mutex> lock(mu_);
    return {dataDir_ / "music", resourceDir_ / "music"};
}

}  // namespace cl
