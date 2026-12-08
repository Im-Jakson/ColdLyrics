#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <android/log.h>

#include <string_view>

namespace {
constexpr char kTag[] = "ColdLyrics";
constexpr char kModId[] = "coldlyrics";
constexpr char kModuleId[] = "coldlyrics.player";
constexpr char kButtonId[] = "coldlyrics.music_button";

void onConfigChanged(std::string_view moduleId, std::string_view key,
                     std::string_view value) {
    (void)moduleId;
    __android_log_print(ANDROID_LOG_INFO, kTag, "Setting changed: %.*s=%.*s",
                        static_cast<int>(key.size()), key.data(),
                        static_cast<int>(value.size()), value.data());
}

void onMusicButton(std::string_view buttonId,
                   pl::modmenu::ButtonEvent event, float value) {
    (void)buttonId;
    (void)value;
    if (event == pl::modmenu::ButtonEvent::Click) {
        // Open LeviLauncher's native mod menu, where the ColdLyrics player
        // module and its settings are listed.
        pl::modmenu::requestOpenMenu();
    }
}

class ColdLyrics final {
public:
    static ColdLyrics& instance() {
        static ColdLyrics value;
        return value;
    }

    bool load(pl::mod::ModContext& context) {
        __android_log_print(ANDROID_LOG_INFO, kTag,
            "ColdLyrics %s loaded", context.info().version.c_str());
        return true;
    }

    bool enable() {
        const bool moduleOk =
            pl::modmenu::ModuleBuilder(kModuleId, "ColdLyrics Music")
                .modId(kModId)
                .description("Open the ColdLyrics music panel and configure its HUD.")
                .defaultEnabled(true)
                .config("lyrics_hud", "Lyrics HUD", pl::modmenu::ConfigType::Toggle, "true")
                .config("show_track_info", "Show track information", pl::modmenu::ConfigType::Toggle, "true")
                .config("font_scale", "Lyrics size", pl::modmenu::ConfigType::SliderFloat, "1.0", "0.7", "1.6")
                .config("background_opacity", "Panel opacity", pl::modmenu::ConfigType::SliderFloat, "0.28", "0.0", "0.8")
                .onConfigChanged(onConfigChanged)
                .registerModule();

        const bool buttonOk =
            pl::modmenu::ButtonBuilder(kButtonId, "ColdLyrics Music")
                .modId(kModId)
                .moduleId(kModuleId)
                .label("♫")
                .androidKeyCode(0)
                .behavior(pl::modmenu::ButtonBehavior::Click)
                .defaultVisible(true)
                .stylePreset(pl::modmenu::ButtonStylePreset::Accent)
                .styleColors(0xFF6B45C1, 0xFF8A63E6)
                .textColor(0xFFFFFFFF)
                .sizeScale(1.0f, 1.0f)
                .onEvent(onMusicButton)
                .registerButton();

        __android_log_print(ANDROID_LOG_INFO, kTag,
            "ColdLyrics UI registration: module=%d button=%d",
            moduleOk ? 1 : 0, buttonOk ? 1 : 0);
        return moduleOk && buttonOk;
    }

    bool disable() {
        pl::modmenu::unregisterButton(kButtonId);
        pl::modmenu::unregisterModule(kModuleId);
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
