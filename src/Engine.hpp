#pragma once
// ColdLyrics runtime: owns settings, the current track, the playback clock,
// the lyric fetch jobs, and the overlay renderer.

#include <jni.h>
#include <pl/ModMenu.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Audio.hpp"
#include "Lrc.hpp"
#include "Provider.hpp"
#include "Settings.hpp"
#include "Store.hpp"

namespace cl {

// What the on-screen picker list is showing.
enum class Panel { None, Results, Library };

struct LibItem {
    TrackInfo track;
    bool audio = false;  // a local audio file exists for it
    bool fav = false;
};

class Engine {
public:
    using Clock = std::chrono::steady_clock;

    static Engine& get();

    void init(JavaVM* vm, std::filesystem::path configDir, std::filesystem::path dataDir,
              std::filesystem::path resourceDir, std::string version);

    bool start();  // registers the menu, buttons and starts the overlay thread
    void stop();

    // Event entry points (called by the launcher on its own threads).
    void onConfigChanged(std::string_view key, std::string_view value);
    void onButton(std::string_view buttonId);

private:
    Engine() = default;

    // --- UI registration -------------------------------------------------
    bool registerUi();
    void unregisterUi();

    // --- Actions (all take the lock themselves) ---------------------------
    void togglePlay();
    void stepTrack(int direction);
    void toggleFavorite();
    void clearCache();
    void onAction(std::string_view action);
    void submitSearch();
    void prepareAudioLocked();
    void openResults();
    void openLibrary();
    void pickItem(size_t slot);
    void pageStep(int delta);
    void closePanel();
    void adjustSync(int64_t deltaMs, bool reset);

    // --- State changes (caller holds mu_) --------------------------------
    void setStatusLocked(std::string text, int seconds = 5);
    int64_t positionLocked(Clock::time_point now) const;
    int64_t endMsLocked() const;
    void pokeLocked();
    void setPositionLocked(int64_t ms, Clock::time_point now);
    void applyTrackLocked(const TrackInfo& t, Lyrics lyrics);
    void selectEntryLocked(const TrackInfo& t, bool forceSearch = false);
    void applyAltLocked(size_t idx);
    void refreshLibraryLocked();
    void startFetchLocked(const std::string& query, bool fromUser);
    std::vector<TrackInfo> buildPlaylistLocked();

    void fetchWorker(uint64_t gen, std::string query, Settings settings, bool wantList);
    void finishFetch(uint64_t gen, const std::string& query, FetchResult result);

    // --- Overlay thread ---------------------------------------------------
    void tickLoop();
    std::vector<pl::modmenu::DrawCommand> buildFrameLocked(Clock::time_point now,
                                                           std::chrono::milliseconds& wait);

    // --- Data -------------------------------------------------------------
    std::mutex mu_;
    std::condition_variable cv_;
    std::thread ticker_;
    bool running_ = false;
    bool initialized_ = false;
    bool lastFrameEmpty_ = false;
    bool wake_ = false;  // set to interrupt the overlay thread's sleep
    int workers_ = 0;    // in-flight fetch threads (waited for in stop())
    bool settingsDirty_ = false;
    Clock::time_point settingsChangedAt_{};
    Clock::time_point epoch_{};

    JavaVM* vm_ = nullptr;
    std::string version_;
    Store store_;
    Settings s_;

    // Local audio + search alternatives
    Audio audio_;
    bool audioReady_ = false;
    uint64_t audioToken_ = 0;
    std::string lastQuery_;
    std::vector<Alt> alts_;
    size_t altIdx_ = 0;
    Clock::time_point lastAudioSync_{};
    std::string audioPath_;
    bool audioLoading_ = false;

    // Picker list (search results / library) and lyric timing correction
    static constexpr size_t kPageSize = 6;
    Panel panel_ = Panel::None;
    size_t panelPage_ = 0;
    int libView_ = 0;  // 0 All, 1 Local, 2 Favorites, 3 History
    std::vector<LibItem> libItems_;
    Clock::time_point panelUntil_{};
    bool listWanted_ = false;
    int64_t offsetMs_ = 0;

    // Current track
    bool hasTrack_ = false;
    TrackInfo track_;
    Lyrics lyrics_;
    std::string origin_;
    bool loading_ = false;
    uint64_t gen_ = 0;

    // Status line
    std::string status_;
    Clock::time_point statusUntil_{};

    // Playback clock
    bool playing_ = false;
    int64_t baseMs_ = 0;
    Clock::time_point anchor_{};

    // Line animation
    std::ptrdiff_t lineIdx_ = -2;
    Clock::time_point lineChangedAt_{};

    // Search box
    std::string query_;

    // Screen
    int screenW_ = 1920;
    int screenH_ = 1080;

    // Debug
    std::string lastNetNote_;
    uint64_t frames_ = 0;
};

}  // namespace cl
