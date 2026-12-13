#include "Provider.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "Common.hpp"
#include "Net.hpp"

namespace fs = std::filesystem;
using nlohmann::json;

namespace cl {
namespace {

constexpr uintmax_t kMaxLyricFileBytes = 512 * 1024;
constexpr size_t kMaxResponseBytes = 2 * 1024 * 1024;

std::string lowerExt(const fs::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(),
                   [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return e;
}

bool readSmallFile(const fs::path& path, std::string& out) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > kMaxLyricFileBytes) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

std::string jsonString(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return {};
    return it->get<std::string>();
}

// How well does a search result match what the user typed? Higher is better.
int scoreCandidate(const json& item, const std::set<std::string>& queryTokens) {
    int score = 0;
    if (!jsonString(item, "syncedLyrics").empty()) score += 100;
    else if (!jsonString(item, "plainLyrics").empty()) score += 40;
    if (item.value("instrumental", false)) score += 10;

    const auto title = tokenize(jsonString(item, "trackName"));
    const auto artist = tokenize(jsonString(item, "artistName"));
    int hits = 0;
    int total = 0;
    for (const auto& t : title) {
        ++total;
        if (queryTokens.count(t)) ++hits;
    }
    for (const auto& t : artist) {
        ++total;
        if (queryTokens.count(t)) ++hits;
    }
    if (total > 0) score += (hits * 60) / total;
    // Reward results that explain every word the user typed.
    int covered = 0;
    std::set<std::string> resultTokens(title.begin(), title.end());
    resultTokens.insert(artist.begin(), artist.end());
    for (const auto& q : queryTokens) {
        if (resultTokens.count(q)) ++covered;
    }
    if (!queryTokens.empty()) score += (covered * 60) / static_cast<int>(queryTokens.size());
    return score;
}

}  // namespace

TrackInfo parseTrackName(const std::string& text) {
    TrackInfo t;
    const std::string s = trim(text);
    const size_t dash = s.find(" - ");
    if (dash != std::string::npos) {
        t.artist = trim(s.substr(0, dash));
        t.title = trim(s.substr(dash + 3));
    } else {
        t.title = s;
    }
    return t;
}

FetchResult lookupLocal(const std::string& query, const std::vector<fs::path>& dirs) {
    FetchResult res;
    res.origin = "local";
    const auto qTokens = tokenize(query);
    if (qTokens.empty()) return res;
    const std::set<std::string> qSet(qTokens.begin(), qTokens.end());

    int bestScore = 0;
    fs::path bestPath;
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string ext = lowerExt(it->path());
            if (ext != ".lrc" && ext != ".txt") continue;
            const auto sTokens = tokenize(it->path().stem().string());
            if (sTokens.empty()) continue;
            const std::set<std::string> sSet(sTokens.begin(), sTokens.end());
            int overlap = 0;
            for (const auto& t : sSet) overlap += qSet.count(t) ? 1 : 0;
            // File name must be fully explained by the query, or explain the whole query.
            const bool fileInQuery = overlap == static_cast<int>(sSet.size());
            const bool queryInFile = overlap == static_cast<int>(qSet.size());
            if (!fileInQuery && !queryInFile) continue;
            const int score = overlap * 10 - std::abs(static_cast<int>(sSet.size()) - static_cast<int>(qSet.size()));
            if (score > bestScore) {
                bestScore = score;
                bestPath = it->path();
            }
        }
    }
    if (bestPath.empty()) return res;

    std::string text;
    if (!readSmallFile(bestPath, text)) {
        res.message = "could not read " + bestPath.filename().string();
        return res;
    }
    const bool lrc = lowerExt(bestPath) == ".lrc";
    res.track = parseTrackName(bestPath.stem().string());
    if (lrc) {
        res.synced = text;
        res.lyrics = buildLyrics(text, "", 0);
        if (res.lyrics.empty()) {
            res.plain = text;
            res.lyrics = buildLyrics("", text, 0);
        }
    } else {
        res.plain = text;
        res.lyrics = buildLyrics("", text, 0);
    }
    if (res.lyrics.empty()) {
        res.message = "file has no readable lyrics";
        return res;
    }
    res.status = FetchResult::Status::Ok;
    return res;
}

FetchResult lookupOnline(JavaVM* vm, const std::string& query, int timeoutMs) {
    FetchResult res;
    res.origin = "online";
    const std::string url = "https://lrclib.net/api/search?q=" + urlEncode(query);
    const HttpResponse http = httpGet(vm, url, timeoutMs, kMaxResponseBytes);

    if (!http.ok) {
        res.status = http.timeout ? FetchResult::Status::Timeout : FetchResult::Status::NetError;
        res.message = http.error.empty() ? "request failed" : http.error;
        return res;
    }
    if (http.status == 429) {
        res.status = FetchResult::Status::NetError;
        res.message = "rate limited, try again in a moment";
        return res;
    }
    if (http.status != 200) {
        res.status = FetchResult::Status::NetError;
        res.message = "server returned HTTP " + std::to_string(http.status);
        return res;
    }

    return parseOnlineResponse(http.body, query);
}

FetchResult parseOnlineResponse(const std::string& body, const std::string& query) {
    FetchResult res;
    res.origin = "online";
    json arr;
    try {
        arr = json::parse(body);
    } catch (const std::exception& e) {
        res.status = FetchResult::Status::NetError;
        res.message = std::string("bad response: ") + e.what();
        return res;
    }
    if (!arr.is_array() || arr.empty()) {
        res.status = FetchResult::Status::NotFound;
        return res;
    }

    const auto qTokens = tokenize(query);
    const std::set<std::string> qSet(qTokens.begin(), qTokens.end());
    int bestScore = -1;
    const json* best = nullptr;
    std::vector<std::pair<int, const json*>> ranked;
    for (const auto& item : arr) {
        if (!item.is_object()) continue;
        const int score = scoreCandidate(item, qSet);
        if (!jsonString(item, "syncedLyrics").empty() || !jsonString(item, "plainLyrics").empty()) {
            ranked.emplace_back(score, &item);
        }
        if (score > bestScore) {
            bestScore = score;
            best = &item;
        }
    }
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& r : ranked) {
        if (res.alts.size() >= 6) break;
        Alt alt;
        alt.track.title = jsonString(*r.second, "trackName");
        alt.track.artist = jsonString(*r.second, "artistName");
        if (r.second->contains("duration") && (*r.second)["duration"].is_number()) {
            alt.track.durationMs = static_cast<int64_t>((*r.second)["duration"].get<double>() * 1000.0);
        }
        alt.track.instrumental = r.second->value("instrumental", false);
        alt.synced = jsonString(*r.second, "syncedLyrics");
        alt.plain = jsonString(*r.second, "plainLyrics");
        alt.hasSync = !alt.synced.empty();
        {
            const Lyrics ly = buildLyrics(alt.synced, alt.plain, alt.track.durationMs);
            for (const auto& line : ly.lines) {
                if (!line.text.empty()) {
                    alt.preview = utf8Truncate(line.text, 56);
                    break;
                }
            }
        }
        if (alt.track.valid()) res.alts.push_back(std::move(alt));
    }
    if (!best) {
        res.status = FetchResult::Status::NotFound;
        return res;
    }

    res.track.title = jsonString(*best, "trackName");
    res.track.artist = jsonString(*best, "artistName");
    if (best->contains("duration") && (*best)["duration"].is_number()) {
        res.track.durationMs = static_cast<int64_t>((*best)["duration"].get<double>() * 1000.0);
    }
    res.track.instrumental = best->value("instrumental", false);
    res.synced = jsonString(*best, "syncedLyrics");
    res.plain = jsonString(*best, "plainLyrics");
    res.lyrics = buildLyrics(res.synced, res.plain, res.track.durationMs);
    res.lyrics.instrumental = res.track.instrumental;

    if (res.track.title.empty()) {
        res.status = FetchResult::Status::NotFound;
        return res;
    }
    if (res.lyrics.empty() && !res.track.instrumental) {
        res.status = FetchResult::Status::NotFound;
        res.message = "found the song but it has no lyrics";
        return res;
    }
    res.status = FetchResult::Status::Ok;
    return res;
}

std::vector<TrackInfo> listLocalTracks(const std::vector<fs::path>& dirs) {
    std::vector<TrackInfo> out;
    std::set<std::string> seen;
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string ext = lowerExt(it->path());
            if (ext != ".lrc" && ext != ".txt") continue;
            TrackInfo t = parseTrackName(it->path().stem().string());
            if (!t.valid() || !seen.insert(t.key()).second) continue;
            out.push_back(std::move(t));
            if (out.size() >= 200) return out;
        }
    }
    std::sort(out.begin(), out.end(), [](const TrackInfo& a, const TrackInfo& b) { return a.key() < b.key(); });
    return out;
}

namespace {
bool isAudioExt(const std::string& e) {
    return e == ".mp3" || e == ".m4a" || e == ".aac" || e == ".ogg" || e == ".opus" || e == ".wav" || e == ".flac";
}
}  // namespace

std::vector<LocalAudio> listLocalAudio(const std::vector<fs::path>& dirs) {
    std::vector<LocalAudio> out;
    std::set<std::string> seen;
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!isAudioExt(lowerExt(it->path()))) continue;
            TrackInfo t = parseTrackName(it->path().stem().string());
            if (!t.valid() || !seen.insert(t.key()).second) continue;
            out.push_back({std::move(t), it->path()});
            if (out.size() >= 200) return out;
        }
    }
    std::sort(out.begin(), out.end(), [](const LocalAudio& a, const LocalAudio& b) { return a.track.key() < b.track.key(); });
    return out;
}

fs::path findAudioFile(const std::vector<fs::path>& dirs, const TrackInfo& track, const std::string& alsoTry) {
    const std::string k1 = track.key();
    const std::string k2 = normalizeKey(track.artist + " " + track.title);
    const std::string k3 = alsoTry.empty() ? std::string() : normalizeKey(alsoTry);
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!isAudioExt(lowerExt(it->path()))) continue;
            const std::string stem = it->path().stem().string();
            const std::string ks = normalizeKey(stem);
            if (ks == k1 || ks == k2 || (!k3.empty() && ks == k3) || parseTrackName(stem).key() == k1) {
                return it->path();
            }
        }
    }
    return {};
}

std::vector<TrackInfo> vanillaTracks() {
    static const char* const kTitles[] = {"Minecraft",   "Sweden",    "Subwoofer Lullaby", "Living Mice",
                                          "Haggstrom",   "Danny",     "Wet Hands",         "Mice on Venus",
                                          "Dry Hands",   "Aria Math", "Moog City",         "Clark"};
    std::vector<TrackInfo> out;
    for (const char* title : kTitles) {
        TrackInfo t;
        t.title = title;
        t.artist = "C418";
        t.instrumental = true;
        out.push_back(std::move(t));
    }
    return out;
}

}  // namespace cl
