#pragma once

namespace cl {

// Every user-facing option. Choice options are stored as small integers so they
// map directly onto Mod Menu integer sliders.
struct Settings {
    bool lyricsHud = true;     // show the lyrics overlay
    bool showTrackInfo = true; // title / artist / progress at the top

    int lyricsSource = 2;      // 0 online, 1 local .lrc files, 2 both
    int musicSource = 2;       // 0 vanilla, 1 custom, 2 both
    int displayMode = 0;       // 0 HUD, 1 3D (experimental)
    int animStyle = 0;         // 0 fade, 1 float, 2 scatter
    float animSpeed = 1.0f;    // 0.5 .. 2.0
    float fontScale = 1.0f;    // 0.7 .. 1.6
    float opacity = 0.35f;     // panel background, 0 .. 0.8

    bool cacheEnabled = true;
    bool offlineMode = false;  // cache + local files only, never touch the network
    bool autoSearch = true;    // fetch lyrics automatically when a track is selected
    bool debugMode = false;

    int hudUnits = 0;          // 0 = screen fractions (0..1), 1 = pixels
};

}  // namespace cl
