#include <pl/Mod.hpp>
#include <android/log.h>

namespace {
constexpr char kTag[] = "ColdLyrics";

class ColdLyrics final {
public:
    static ColdLyrics& instance() {
        static ColdLyrics value;
        return value;
    }

    bool load(pl::mod::ModContext& context) {
        __android_log_print(ANDROID_LOG_INFO, kTag,
            "ColdLyrics %s loaded (native ARM64 foundation)", context.info().version.c_str());
        return true;
    }

    bool enable() {
        __android_log_print(ANDROID_LOG_INFO, kTag, "ColdLyrics enabled");
        return true;
    }

    bool disable() {
        __android_log_print(ANDROID_LOG_INFO, kTag, "ColdLyrics disabled");
        return true;
    }

    bool unload() {
        __android_log_print(ANDROID_LOG_INFO, kTag, "ColdLyrics unloaded");
        return true;
    }
};
} // namespace

PL_REGISTER_MOD(ColdLyrics, ColdLyrics::instance());
