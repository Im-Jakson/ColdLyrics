#pragma once
// Local audio playback through android.media.MediaPlayer (via JNI).
// No decoder is bundled: the platform plays mp3/m4a/ogg/wav/flac files the user
// put in the music folder, so the mod stays tiny.

#include <jni.h>

#include <cstdint>
#include <mutex>
#include <string>

namespace cl {

class Audio {
public:
    void init(JavaVM* vm) { vm_ = vm; }

    // Drops the current player and announces that `token` is the load that may
    // still install a new one (older, slower loads are discarded).
    void expect(uint64_t token);

    // Blocking (decodes the header). Worker thread only. Returns false on failure
    // or when `token` is no longer the expected one.
    bool load(uint64_t token, const std::string& path, int64_t& durationMs, std::string& error);

    bool ready();
    void play();
    void pause();
    void seek(int64_t ms);
    int64_t positionMs();  // -1 when unavailable
    bool playing();
    void setVolume(float v);
    void release();

private:
    JavaVM* vm_ = nullptr;
    std::mutex mu_;
    jobject player_ = nullptr;  // global ref
    uint64_t expected_ = 0;
    float volume_ = 0.8f;
};

}  // namespace cl
