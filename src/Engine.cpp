#include "Engine.hpp"

#include <algorithm>
#include <set>
#include <cmath>
#include <cstdlib>

#include "Common.hpp"
#include "Net.hpp"

namespace cl {
namespace {

constexpr const char* kModuleId = "coldlyrics.player";
constexpr int kNetTimeoutMs = 6000;  // connect and read timeout for lyric lookups

constexpr const char* kBtnPlay = "coldlyrics.btn.play";
constexpr const char* kBtnPrev = "coldlyrics.btn.prev";
constexpr const char* kBtnNext = "coldlyrics.btn.next";
constexpr const char* kBtnFav = "coldlyrics.btn.fav";


bool parseBool(std::string_view v) { return v == "true" || v == "1" || v == "on" || v == "yes"; }

double parseNumber(std::string_view v, double fallback) {
    const std::string s(v);
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? fallback : d;
}

int parseInt(std::string_view v, int fallback) {
    return static_cast<int>(std::lround(parseNumber(v, fallback)));
}

std::string boolStr(bool b) { return b ? "true" : "false"; }

std::string numStr(double d) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", d);
    return buf;
}

FetchResult fromCache(const CachedLyrics& c) {
    FetchResult r;
    r.status = FetchResult::Status::Ok;
    r.origin = "cache";
    r.track = c.track;
    r.synced = c.synced;
    r.plain = c.plain;
    r.lyrics = buildLyrics(c.synced, c.plain, c.track.durationMs);
    r.lyrics.instrumental = c.track.instrumental;
    return r;
}

}  // namespace

Engine& Engine::get() {
    static Engine instance;
    return instance;
}

void Engine::init(JavaVM* vm, std::filesystem::path configDir, std::filesystem::path dataDir,
                  std::filesystem::path resourceDir, std::string version) {
    std::lock_guard<std::mutex> lock(mu_);
    vm_ = vm;
    audio_.init(vm);
    version_ = std::move(version);
    store_.init(std::move(configDir), std::move(dataDir), std::move(resourceDir));
    initialized_ = true;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

bool Engine::start() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!initialized_) {
            logError("start() called before init()");
            return true;
        }
        if (running_) return true;
        s_ = store_.loadSettings();
        gDebug.store(s_.debugMode);
        store_.loadLibrary();
        running_ = true;
        lastFrameEmpty_ = false;
        epoch_ = Clock::now();
        statusUntil_ = epoch_;
    }

    int w = 0;
    int h = 0;
    if (getDisplaySize(vm_, w, h)) {
        std::lock_guard<std::mutex> lock(mu_);
        screenW_ = w;
        screenH_ = h;
    } else {
        logWarn("could not read display size; assuming 1920x1080");
    }

    const bool uiOk = registerUi();
    ticker_ = std::thread(&Engine::tickLoop, this);

    {
        std::lock_guard<std::mutex> lock(mu_);
        if (const auto last = store_.lastTrack()) {
            track_ = *last;
            hasTrack_ = true;
            if (s_.autoSearch && !track_.instrumental) {
                startFetchLocked(track_.query(), false);
            } else {
                setStatusLocked("Last song: " + track_.display(), 6);
            }
        } else {
            setStatusLocked("Open the ColdLyrics menu and use Search", 10);
        }
        pokeLocked();
    }
    logInfo("ColdLyrics %s started (ui=%s, screen=%dx%d)", version_.c_str(), uiOk ? "ok" : "FAILED", w, h);
    return true;  // never fail the lifecycle: a failed UI is logged, the mod stays loaded
}

void Engine::stop() {
    Settings toSave;
    bool save = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!running_) return;
        running_ = false;
        ++gen_;  // drop any lookup result that is still in flight
        toSave = s_;
        save = true;
        pokeLocked();
    }
    if (ticker_.joinable()) ticker_.join();

    // Let in-flight lookups finish so no thread runs after the library goes away.
    {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait_for(lock, std::chrono::seconds(3), [&] { return workers_ == 0; });
        if (workers_ != 0) logWarn("stopping with %d lookup(s) still running", workers_);
    }

    audio_.release();
    pl::modmenu::submitDrawCommands(kModuleId, {});
    unregisterUi();
    if (save) store_.saveSettings(toSave);
    logInfo("ColdLyrics stopped");
}

bool Engine::registerUi() {
    Settings s;
    {
        std::lock_guard<std::mutex> lock(mu_);
        s = s_;
    }
    using pl::modmenu::ConfigType;

    // NOTE: no .modId(): the preloader derives the owning mod id from the install
    // folder name and rejects any module/button that declares a different one.
    // Leaving it empty makes the registration inherit the correct owner.
    pl::modmenu::ModuleBuilder mb(kModuleId, "ColdLyrics");
    mb.description("Pick a song from the library, choose the matching online lyrics, then press Play.")
        .defaultEnabled(true)
        .config("query", "Song (Artist - Title)", ConfigType::Text, "")
        .config("act_search", "Search Lyrics Online", ConfigType::Button, "false")
        .config("act_library", "Open Library", ConfigType::Button, "false")
        .config("library_view", "Library View", ConfigType::Radio, "0", "All,Local Files,Favorites,History")
        .config("act_results", "Show Search Results", ConfigType::Button, "false")
        .config("act_pick1", "Select #1", ConfigType::Button, "false")
        .config("act_pick2", "Select #2", ConfigType::Button, "false")
        .config("act_pick3", "Select #3", ConfigType::Button, "false")
        .config("act_pick4", "Select #4", ConfigType::Button, "false")
        .config("act_pick5", "Select #5", ConfigType::Button, "false")
        .config("act_pick6", "Select #6", ConfigType::Button, "false")
        .config("act_pageprev", "Previous Page", ConfigType::Button, "false")
        .config("act_pagenext", "Next Page", ConfigType::Button, "false")
        .config("act_closelist", "Close List", ConfigType::Button, "false")
        .config("act_play", "Play / Pause", ConfigType::Button, "false")
        .config("act_prev", "Previous Track", ConfigType::Button, "false")
        .config("act_next", "Next Track", ConfigType::Button, "false")
        .config("act_fav", "Add / Remove Favorite", ConfigType::Button, "false")
        .config("act_sync_m1", "Lyrics Earlier (-1 s)", ConfigType::Button, "false")
        .config("act_sync_m025", "Lyrics Earlier (-0.25 s)", ConfigType::Button, "false")
        .config("act_sync_p025", "Lyrics Later (+0.25 s)", ConfigType::Button, "false")
        .config("act_sync_p1", "Lyrics Later (+1 s)", ConfigType::Button, "false")
        .config("act_sync_reset", "Reset Lyric Sync", ConfigType::Button, "false")
        .config("lyrics_hud", "Show Lyrics", ConfigType::Toggle, boolStr(s.lyricsHud))
        .config("show_track_info", "Show Track Info", ConfigType::Toggle, boolStr(s.showTrackInfo))
        .config("lyrics_source", "Lyrics Source", ConfigType::Radio, std::to_string(s.lyricsSource),
                "Online,Local,Both")
        .config("music_source", "Music Source", ConfigType::Radio, std::to_string(s.musicSource),
                "Vanilla,Custom,Both")
        .config("display_mode", "Display Mode", ConfigType::Radio, std::to_string(s.displayMode),
                "HUD,Sky (3D look)")
        .config("animation_style", "Animation Style", ConfigType::Radio, std::to_string(s.animStyle),
                "Fade,Float,Scatter")
        .config("animation_speed", "Animation Speed", ConfigType::SliderFloat, numStr(s.animSpeed), "0.5", "2.0")
        .config("font_scale", "Lyrics Size", ConfigType::SliderFloat, numStr(s.fontScale), "0.7", "1.6")
        .config("background_opacity", "Panel Opacity", ConfigType::SliderFloat, numStr(s.opacity), "0.0", "0.8")
        .config("volume", "Volume (local audio)", ConfigType::SliderFloat, numStr(s.volume), "0.0", "1.0")
        .config("cache_enabled", "Cache Lyrics", ConfigType::Toggle, boolStr(s.cacheEnabled))
        .config("offline_mode", "Offline Mode (cache + local only)", ConfigType::Toggle, boolStr(s.offlineMode))
        .config("auto_search", "Auto Search", ConfigType::Toggle, boolStr(s.autoSearch))
        .config("act_clear", "Clear Lyrics Cache", ConfigType::Button, "false")
        .config("debug_mode", "Debug Mode", ConfigType::Toggle, boolStr(s.debugMode))
        .onConfigChanged([this](std::string_view, std::string_view key, std::string_view value) {
            onConfigChanged(key, value);
        });
    const bool moduleOk = mb.registerModule();
    if (!moduleOk) logError("Mod Menu module registration was rejected (see the preloader log above)");

    auto addButton = [this](const char* id, const char* name, const char* label, float width, bool accent) {
        auto b = pl::modmenu::ButtonBuilder(id, name);
        b.moduleId(kModuleId)
            .label(label)
            .androidKeyCode(0)
            .behavior(pl::modmenu::ButtonBehavior::Click)
            .defaultVisible(false)
            .stylePreset(accent ? pl::modmenu::ButtonStylePreset::Accent : pl::modmenu::ButtonStylePreset::Keycap)
            .sizeScale(width, 1.0f)
            .onEvent([this](std::string_view buttonId, pl::modmenu::ButtonEvent ev, float) {
                if (ev == pl::modmenu::ButtonEvent::Click) onButton(buttonId);
            });
        if (accent) b.textColor(0xFFFFFFFFu);
        const bool ok = b.registerButton();
        if (!ok) logError("button %s was rejected", id);
        return ok;
    };

    // Optional on-screen shortcuts. Hidden by default: the launcher stacks every
    // visible button at the same spot until the user places it in the HUD editor.
    // Everything is also reachable from this module's menu page.
    bool buttonsOk = true;
    buttonsOk &= addButton(kBtnPlay, "ColdLyrics: Play / Pause", "Play", 1.0f, true);
    buttonsOk &= addButton(kBtnPrev, "ColdLyrics: Previous", "Prev", 1.0f, false);
    buttonsOk &= addButton(kBtnNext, "ColdLyrics: Next", "Next", 1.0f, false);
    buttonsOk &= addButton(kBtnFav, "ColdLyrics: Favorite", "Fav", 1.0f, false);
    return moduleOk && buttonsOk;
}

void Engine::unregisterUi() {
    for (const char* id : {kBtnPlay, kBtnPrev, kBtnNext, kBtnFav}) {
        pl::modmenu::unregisterButton(id);
    }
    pl::modmenu::unregisterModule(kModuleId);
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

void Engine::onConfigChanged(std::string_view key, std::string_view value) {
    if (key.rfind("act_", 0) == 0) {  // menu button: the launcher sends "true" on click
        if (parseBool(value)) onAction(key.substr(4));
        return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    if (key == "query") {
        query_ = utf8Truncate(std::string(value), 80);
        return;
    }
    if (key == "library_view") {
        libView_ = std::clamp(parseInt(value, libView_), 0, 3);
        if (panel_ == Panel::Library) {
            refreshLibraryLocked();
            panelPage_ = 0;
        }
        pokeLocked();
        return;
    }
    if (key == "lyrics_hud") s_.lyricsHud = parseBool(value);
    else if (key == "show_track_info") s_.showTrackInfo = parseBool(value);
    else if (key == "lyrics_source") s_.lyricsSource = std::clamp(parseInt(value, s_.lyricsSource), 0, 2);
    else if (key == "music_source") s_.musicSource = std::clamp(parseInt(value, s_.musicSource), 0, 2);
    else if (key == "display_mode") s_.displayMode = std::clamp(parseInt(value, s_.displayMode), 0, 1);
    else if (key == "animation_style") s_.animStyle = std::clamp(parseInt(value, s_.animStyle), 0, 2);
    else if (key == "animation_speed")
        s_.animSpeed = std::clamp(static_cast<float>(parseNumber(value, s_.animSpeed)), 0.5f, 2.0f);
    else if (key == "font_scale")
        s_.fontScale = std::clamp(static_cast<float>(parseNumber(value, s_.fontScale)), 0.7f, 1.6f);
    else if (key == "background_opacity")
        s_.opacity = std::clamp(static_cast<float>(parseNumber(value, s_.opacity)), 0.0f, 0.8f);
    else if (key == "volume") {
        s_.volume = std::clamp(static_cast<float>(parseNumber(value, s_.volume)), 0.0f, 1.0f);
        audio_.setVolume(s_.volume);
    } else if (key == "cache_enabled") s_.cacheEnabled = parseBool(value);
    else if (key == "offline_mode") s_.offlineMode = parseBool(value);
    else if (key == "auto_search") s_.autoSearch = parseBool(value);
    else if (key == "debug_mode") {
        s_.debugMode = parseBool(value);
        gDebug.store(s_.debugMode);
    } else {
        logDebug("ignoring unknown config key '%.*s'", static_cast<int>(key.size()), key.data());
        return;
    }
    logDebug("config %.*s = %.*s", static_cast<int>(key.size()), key.data(), static_cast<int>(value.size()),
             value.data());
    settingsDirty_ = true;  // written by the overlay thread once the value stops changing
    settingsChangedAt_ = Clock::now();
    pokeLocked();
}

void Engine::onButton(std::string_view id) {
    const auto dot = id.rfind('.');
    onAction(dot == std::string_view::npos ? id : id.substr(dot + 1));
}

void Engine::onAction(std::string_view a) {
    if (a == "play") togglePlay();
    else if (a == "prev") stepTrack(-1);
    else if (a == "next") stepTrack(+1);
    else if (a == "fav") toggleFavorite();
    else if (a == "clear") clearCache();
    else if (a == "search") submitSearch();
    else if (a == "library") openLibrary();
    else if (a == "results") openResults();
    else if (a == "pageprev") pageStep(-1);
    else if (a == "pagenext") pageStep(+1);
    else if (a == "closelist") closePanel();
    else if (a.size() == 5 && a.substr(0, 4) == "pick" && a[4] >= '1' && a[4] <= '6') pickItem(static_cast<size_t>(a[4] - '1'));
    else if (a == "sync_m1") adjustSync(-1000, false);
    else if (a == "sync_m025") adjustSync(-250, false);
    else if (a == "sync_p025") adjustSync(+250, false);
    else if (a == "sync_p1") adjustSync(+1000, false);
    else if (a == "sync_reset") adjustSync(0, true);
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

void Engine::togglePlay() {
    std::lock_guard<std::mutex> lock(mu_);
    const auto now = Clock::now();
    if (!hasTrack_ || (lyrics_.empty() && !lyrics_.instrumental && !audioReady_)) {
        setStatusLocked(loading_ ? "Still searching..." : "No song loaded. Use Search first.", 3);
        pokeLocked();
        return;
    }
    if (playing_) {
        baseMs_ = positionLocked(now);
        if (audioReady_) {
            audio_.pause();
            const int64_t p = audio_.positionMs();
            if (p >= 0) baseMs_ = p;
        }
        playing_ = false;
        setStatusLocked("Paused", 2);
    } else {
        const int64_t end = endMsLocked();
        if (end > 0 && baseMs_ >= end) {
            baseMs_ = 0;
            if (audioReady_) audio_.seek(0);
        }
        anchor_ = now;
        playing_ = true;
        lastAudioSync_ = now;
        if (audioReady_) audio_.play();
        setStatusLocked(audioReady_ ? "Playing" : "Playing - start your song now", 3);
    }
    pokeLocked();
}

void Engine::stepTrack(int direction) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto now = Clock::now();
    if (direction < 0 && hasTrack_ && positionLocked(now) > 3000) {
        setPositionLocked(0, now);  // like a normal player: Prev restarts the song first
        if (audioReady_) audio_.seek(0);
        setStatusLocked("Restarted", 2);
        pokeLocked();
        return;
    }
    const auto list = buildPlaylistLocked();
    if (list.empty()) {
        setStatusLocked("Library is empty. Search a song first.", 4);
        pokeLocked();
        return;
    }
    const std::string current = hasTrack_ ? track_.key() : std::string();
    long index = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].key() == current) {
            index = static_cast<long>(i);
            break;
        }
    }
    const long n = static_cast<long>(list.size());
    long target;
    if (index < 0) target = direction > 0 ? 0 : n - 1;
    else target = (index + direction + n) % n;
    selectEntryLocked(list[static_cast<size_t>(target)]);
    pokeLocked();
}

void Engine::toggleFavorite() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!hasTrack_) {
        setStatusLocked("Nothing to favorite yet", 3);
    } else {
        const bool now = store_.toggleFavorite(track_);
        setStatusLocked(now ? "Added to favorites" : "Removed from favorites", 3);
    }
    pokeLocked();
}

void Engine::clearCache() {
    const size_t removed = store_.clearCache();
    std::lock_guard<std::mutex> lock(mu_);
    setStatusLocked("Cache cleared (" + std::to_string(removed) + " songs)", 3);
    pokeLocked();
}

void Engine::submitSearch() {
    std::lock_guard<std::mutex> lock(mu_);
    const std::string text = trim(query_);
    if (!text.empty()) {
        startFetchLocked(text, true);
    } else if (hasTrack_ && !track_.instrumental) {
        startFetchLocked(track_.query(), true);
    } else {
        setStatusLocked("Type Artist - Title in the Song box, or pick a song from the Library", 5);
    }
    pokeLocked();
}

// ---------------------------------------------------------------------------
// State helpers (mu_ held)
// ---------------------------------------------------------------------------

void Engine::pokeLocked() {
    wake_ = true;
    cv_.notify_all();
}

void Engine::setStatusLocked(std::string text, int seconds) {
    status_ = std::move(text);
    statusUntil_ = Clock::now() + std::chrono::seconds(seconds);
}

int64_t Engine::positionLocked(Clock::time_point now) const {
    if (!playing_) return baseMs_;
    return baseMs_ + std::chrono::duration_cast<std::chrono::milliseconds>(now - anchor_).count();
}

int64_t Engine::endMsLocked() const {
    if (track_.durationMs > 0) return track_.durationMs;
    if (!lyrics_.lines.empty()) return lyrics_.lines.back().ms + 8000;
    return 0;
}

void Engine::setPositionLocked(int64_t ms, Clock::time_point now) {
    baseMs_ = std::max<int64_t>(0, ms);
    anchor_ = now;
    lineIdx_ = -2;
}

void Engine::applyTrackLocked(const TrackInfo& t, Lyrics lyrics) {
    track_ = t;
    hasTrack_ = true;
    lyrics_ = std::move(lyrics);
    playing_ = false;
    baseMs_ = 0;
    anchor_ = Clock::now();
    lineIdx_ = -2;
    offsetMs_ = store_.syncOffset(track_);
    prepareAudioLocked();
}

void Engine::prepareAudioLocked() {
    const std::filesystem::path p =
        track_.valid() ? findAudioFile(store_.localMusicDirs(), track_, lastQuery_) : std::filesystem::path();
    if (!p.empty() && p.string() == audioPath_ && (audioReady_ || audioLoading_)) {
        if (audioReady_) {  // same song, different lyric version: just rewind
            audio_.pause();
            audio_.seek(0);
        }
        return;
    }
    audioReady_ = false;
    audioLoading_ = false;
    audioPath_.clear();
    const uint64_t token = ++audioToken_;
    audio_.expect(token);  // also drops the previous player
    if (p.empty()) return;
    audioPath_ = p.string();
    audioLoading_ = true;
    ++workers_;
    auto job = [this, token, path = p.string()] {
        int64_t dur = 0;
        std::string err;
        const bool ok = audio_.load(token, path, dur, err);
        std::lock_guard<std::mutex> lock(mu_);
        --workers_;
        cv_.notify_all();
        if (!running_ || token != audioToken_) return;
        audioLoading_ = false;
        if (ok) {
            audioReady_ = true;
            if (dur > 0) track_.durationMs = dur;
            setStatusLocked("Audio loaded. Press Play.", 4);
        } else if (err != "superseded") {
            audioPath_.clear();
            setStatusLocked("Audio could not be loaded: " + err, 6);
            lastNetNote_ = "audio: " + err;
        }
        pokeLocked();
    };
    try {
        std::thread(std::move(job)).detach();
    } catch (const std::exception& e) {
        --workers_;
        logError("audio thread failed: %s", e.what());
    }
}

void Engine::applyAltLocked(size_t idx) {
    if (idx >= alts_.size()) return;
    altIdx_ = idx;
    const Alt& a = alts_[idx];
    Lyrics ly = buildLyrics(a.synced, a.plain, a.track.durationMs);
    ly.instrumental = a.track.instrumental;
    const TrackInfo t = a.track;
    applyTrackLocked(t, std::move(ly));
    store_.pushHistory(t);
}

void Engine::refreshLibraryLocked() {
    libItems_.clear();
    std::vector<std::string> seen;
    std::set<std::string> audioKeys;
    const auto audio = listLocalAudio(store_.localMusicDirs());
    for (const auto& a : audio) audioKeys.insert(a.track.key());
    auto add = [&](const TrackInfo& t) {
        if (!t.valid()) return;
        const std::string key = t.key();
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
        seen.push_back(key);
        LibItem it;
        it.track = t;
        it.audio = audioKeys.count(key) > 0;
        it.fav = store_.isFavorite(t);
        libItems_.push_back(std::move(it));
    };
    if (libView_ == 0 || libView_ == 2) for (const auto& t : store_.favorites()) add(t);
    if (libView_ <= 1) {
        for (const auto& a : audio) add(a.track);
        for (const auto& t : listLocalTracks(store_.localLyricDirs())) add(t);
    }
    if (libView_ == 0 || libView_ == 3) for (const auto& t : store_.history()) add(t);
}

void Engine::openLibrary() {
    std::lock_guard<std::mutex> lock(mu_);
    refreshLibraryLocked();
    panel_ = Panel::Library;
    panelPage_ = 0;
    panelUntil_ = Clock::now() + std::chrono::seconds(150);
    if (libItems_.empty()) {
        setStatusLocked("Library is empty. Add audio files to resources/music (see README), or search a song.", 8);
    }
    pokeLocked();
}

void Engine::openResults() {
    std::lock_guard<std::mutex> lock(mu_);
    if (alts_.empty()) {
        setStatusLocked("No search results yet. Choose a song, then use Search Lyrics Online.", 6);
    } else {
        panel_ = Panel::Results;
        panelPage_ = altIdx_ / kPageSize;
        panelUntil_ = Clock::now() + std::chrono::seconds(150);
    }
    pokeLocked();
}

void Engine::closePanel() {
    std::lock_guard<std::mutex> lock(mu_);
    panel_ = Panel::None;
    pokeLocked();
}

void Engine::pageStep(int delta) {
    std::lock_guard<std::mutex> lock(mu_);
    if (panel_ == Panel::None) return;
    const size_t total = panel_ == Panel::Results ? alts_.size() : libItems_.size();
    const size_t pages = std::max<size_t>(1, (total + kPageSize - 1) / kPageSize);
    const long next = static_cast<long>(panelPage_) + delta;
    panelPage_ = static_cast<size_t>(std::clamp<long>(next, 0, static_cast<long>(pages) - 1));
    panelUntil_ = Clock::now() + std::chrono::seconds(150);
    pokeLocked();
}

void Engine::pickItem(size_t slot) {
    std::lock_guard<std::mutex> lock(mu_);
    const size_t idx = panelPage_ * kPageSize + slot;
    if (panel_ == Panel::Results) {
        if (idx >= alts_.size()) {
            setStatusLocked("There is no result #" + std::to_string(slot + 1) + " on this page", 4);
        } else {
            applyAltLocked(idx);
            panel_ = Panel::None;
            setStatusLocked("Selected: " + utf8Truncate(track_.display(), 50) + ". Press Play when the song starts.", 8);
        }
    } else if (panel_ == Panel::Library) {
        if (idx >= libItems_.size()) {
            setStatusLocked("There is no song #" + std::to_string(slot + 1) + " on this page", 4);
        } else {
            const TrackInfo t = libItems_[idx].track;
            panel_ = Panel::None;
            selectEntryLocked(t, true);  // loads the audio, then searches lyrics online
        }
    } else {
        setStatusLocked("Open the Library or Search Results first", 4);
    }
    pokeLocked();
}

void Engine::adjustSync(int64_t deltaMs, bool reset) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!hasTrack_) {
        setStatusLocked("Load a song before adjusting lyric sync", 4);
        pokeLocked();
        return;
    }
    offsetMs_ = reset ? 0 : std::clamp<int64_t>(offsetMs_ + deltaMs, -30000, 30000);
    store_.setSyncOffset(track_, offsetMs_);
    lineIdx_ = -2;
    char buf[64];
    if (offsetMs_ == 0) {
        std::snprintf(buf, sizeof buf, "Lyric sync reset");
    } else {
        std::snprintf(buf, sizeof buf, "Lyric sync: %+.2f s (%s)", static_cast<double>(offsetMs_) / 1000.0,
                      offsetMs_ > 0 ? "lyrics appear later" : "lyrics appear earlier");
    }
    setStatusLocked(buf, 4);
    pokeLocked();
}

void Engine::selectEntryLocked(const TrackInfo& t, bool forceSearch) {
    ++gen_;  // a newer selection supersedes any lookup that is still running
    loading_ = false;
    alts_.clear();
    lastQuery_.clear();
    Lyrics empty;
    empty.instrumental = t.instrumental;
    applyTrackLocked(t, std::move(empty));
    origin_.clear();
    if (t.instrumental) {
        setStatusLocked("Instrumental - no lyrics", 4);
    } else if (forceSearch || s_.autoSearch) {
        startFetchLocked(t.query(), forceSearch);
    } else {
        setStatusLocked("Use Search Lyrics Online for " + t.display(), 6);
    }
}

std::vector<TrackInfo> Engine::buildPlaylistLocked() {
    std::vector<TrackInfo> list;
    std::vector<std::string> seen;
    auto add = [&](const TrackInfo& t) {
        if (!t.valid()) return;
        const std::string key = t.key();
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
        seen.push_back(key);
        list.push_back(t);
    };
    if (s_.musicSource != 0) {  // custom: favorites, local .lrc files, history
        for (const auto& t : store_.favorites()) add(t);
        for (const auto& a : listLocalAudio(store_.localMusicDirs())) add(a.track);
        for (const auto& t : listLocalTracks(store_.localLyricDirs())) add(t);
        for (const auto& t : store_.history()) add(t);
    }
    if (s_.musicSource != 1) {  // vanilla
        for (const auto& t : vanillaTracks()) add(t);
    }
    return list;
}

// ---------------------------------------------------------------------------
// Lyric lookup
// ---------------------------------------------------------------------------

void Engine::startFetchLocked(const std::string& query, bool fromUser) {
    const std::string q = trim(query);
    if (q.empty()) return;
    const uint64_t gen = ++gen_;
    loading_ = true;
    listWanted_ = fromUser;
    lastQuery_ = q;
    setStatusLocked("Searching lyrics: " + utf8Truncate(q, 50), 30);
    ++workers_;
    const Settings snapshot = s_;
    logDebug("lookup #%llu '%s' (user=%d)", static_cast<unsigned long long>(gen), q.c_str(), fromUser ? 1 : 0);
    try {
        std::thread(&Engine::fetchWorker, this, gen, q, snapshot, fromUser).detach();
    } catch (const std::exception& e) {
        --workers_;
        loading_ = false;
        setStatusLocked("Could not start lookup", 4);
        logError("thread start failed: %s", e.what());
    }
}

void Engine::fetchWorker(uint64_t gen, std::string query, Settings settings, bool wantList) {
    FetchResult result;
    try {
        const std::string qkey = normalizeKey(query);
        bool done = false;

        auto tryCache = [&] {
            if (!settings.cacheEnabled) return;
            if (const auto cached = store_.readCache(qkey)) {
                result = fromCache(*cached);
                done = result.status == FetchResult::Status::Ok && (!result.lyrics.empty() || result.track.instrumental);
            }
        };
        auto tryLocal = [&] {
            if (settings.lyricsSource == 0) return;
            FetchResult local = lookupLocal(query, store_.localLyricDirs());
            if (local.status == FetchResult::Status::Ok) {
                result = std::move(local);
                done = true;
            }
        };
        const bool onlineAllowed = !settings.offlineMode && settings.lyricsSource != 1;
        auto tryOnline = [&] {
            result = lookupOnline(vm_, query, kNetTimeoutMs);
            if (result.status == FetchResult::Status::Ok) {
                done = true;
                if (settings.cacheEnabled) {
                    CachedLyrics c;
                    c.track = result.track;
                    c.synced = result.synced;
                    c.plain = result.plain;
                    store_.writeCache(qkey, c);
                    store_.writeCache(normalizeKey(result.track.artist + " " + result.track.title), c);
                }
            }
        };

        if (wantList && onlineAllowed) {
            // An explicit search asks the server again so the user gets the list of
            // versions to choose from; cache and local files are only the fallback.
            tryLocal();
            if (!done) tryOnline();
            if (!done) {
                const FetchResult onlineFailure = result;
                tryCache();
                if (!done) result = onlineFailure;
            }
        } else {
            tryCache();
            if (!done) tryLocal();
            if (!done) {
                if (settings.offlineMode) {
                    result = FetchResult{};
                    result.status = FetchResult::Status::Offline;
                    result.message = "Offline mode: nothing cached or local for this song";
                } else if (settings.lyricsSource == 1) {
                    result = FetchResult{};
                    result.status = FetchResult::Status::NotFound;
                    result.message = "No matching .lrc file in the lyrics folder";
                } else {
                    tryOnline();
                }
            }
        }
    } catch (const std::exception& e) {
        result = FetchResult{};
        result.status = FetchResult::Status::NetError;
        result.message = std::string("internal error: ") + e.what();
        logError("lookup crashed: %s", e.what());
    } catch (...) {
        result = FetchResult{};
        result.status = FetchResult::Status::NetError;
        result.message = "internal error";
    }
    finishFetch(gen, query, std::move(result));
}

void Engine::finishFetch(uint64_t gen, const std::string& query, FetchResult result) {
    std::lock_guard<std::mutex> lock(mu_);
    // Always release the worker slot, even if the result is stale.
    struct Release {
        Engine& e;
        ~Release() {
            --e.workers_;
            e.cv_.notify_all();
        }
    } release{*this};

    if (gen != gen_ || !running_) return;  // superseded by a newer request
    loading_ = false;

    using S = FetchResult::Status;
    switch (result.status) {
        case S::Ok: {
            origin_ = result.origin;
            const TrackInfo t = result.track;
            applyTrackLocked(t, std::move(result.lyrics));
            alts_ = std::move(result.alts);
            altIdx_ = 0;
            store_.pushHistory(t);
            if (listWanted_ && alts_.size() > 1) {
                panel_ = Panel::Results;
                panelPage_ = 0;
                panelUntil_ = Clock::now() + std::chrono::seconds(150);
                setStatusLocked(std::to_string(alts_.size()) + " lyric versions found. Pick the best match with Select #1-#" +
                                    std::to_string(std::min(alts_.size(), kPageSize)) + ", then press Play.",
                                12);
            } else {
                setStatusLocked("Lyrics loaded: " + utf8Truncate(t.display(), 50) + " (" + origin_ + "). Press Play.", 9);
            }
            lastNetNote_ = origin_ + " ok";
            break;
        }
        case S::NotFound:
            setStatusLocked(result.message.empty() ? "No lyrics found for \"" + utf8Truncate(query, 40) + "\". Try Artist - Title." : result.message, 6);
            lastNetNote_ = "not found";
            break;
        case S::Timeout:
            setStatusLocked("Connection timed out. Try again, or enable Offline Mode.", 6);
            lastNetNote_ = "timeout: " + result.message;
            break;
        case S::NetError:
            setStatusLocked("Network error: " + utf8Truncate(result.message, 60) + ". Check your connection.", 7);
            lastNetNote_ = "error: " + result.message;
            break;
        case S::Offline:
            setStatusLocked(result.message, 6);
            lastNetNote_ = "offline";
            break;
    }
    logInfo("lookup '%s' -> status=%d origin=%s", query.c_str(), static_cast<int>(result.status), result.origin.c_str());
    pokeLocked();
}

// ---------------------------------------------------------------------------
// Overlay thread
// ---------------------------------------------------------------------------

void Engine::tickLoop() {
    logInfo("overlay thread started");
    std::unique_lock<std::mutex> lk(mu_);
    while (running_) {
        const auto now = Clock::now();
        std::chrono::milliseconds wait{250};
        std::vector<pl::modmenu::DrawCommand> frame;
        try {
            frame = buildFrameLocked(now, wait);
        } catch (const std::exception& e) {
            logError("frame build failed: %s", e.what());
            frame.clear();
            wait = std::chrono::milliseconds(1000);
        }
        const bool empty = frame.empty();
        const bool submit = !empty || !lastFrameEmpty_;
        lastFrameEmpty_ = empty;

        Settings toSave;
        bool save = false;
        if (settingsDirty_ && now - settingsChangedAt_ > std::chrono::seconds(1)) {
            settingsDirty_ = false;
            toSave = s_;
            save = true;
        }

        lk.unlock();
        if (submit) pl::modmenu::submitDrawCommands(kModuleId, frame);
        if (save) store_.saveSettings(toSave);
        lk.lock();

        wake_ = false;
        cv_.wait_for(lk, wait, [&] { return !running_ || wake_; });
    }
    logInfo("overlay thread stopped");
}

}  // namespace cl
