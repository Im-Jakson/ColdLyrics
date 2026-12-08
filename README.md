# ColdLyrics v1.0.0 — LeviLauncher Android Native Foundation

ColdLyrics is a lightweight Minecraft Bedrock native mod foundation for LeviLauncher Android.
Target ABI: `arm64-v8a`; SDK: LiteLDev Preloader Android.

## Build status

This source package is **not itself an installable `.levipack`**. It contains the C++ lifecycle foundation and a GitHub Actions workflow that compiles `libcoldlyrics.so` and packages the `.levipack` artifact.

The current native code only registers lifecycle callbacks and writes status messages to Android logcat. Music search, provider integration, automatic lyrics retrieval, HUD rendering, playback controls, and animations are not implemented in this foundation build.

## Build with GitHub Actions

1. Upload the contents of this project to a GitHub repository (the `.github/workflows/build.yml` file must remain at that exact path).
2. Open the repository's **Actions** tab.
3. Run **Build ColdLyrics Android Native Mod**.
4. Download the artifact named `ColdLyrics-v1.0.0-arm64-v8a`.
5. The artifact contains `ColdLyrics-v1.0.0-arm64-v8a.levipack`, ready to import after a successful build.

The workflow installs Android NDK `28.2.13676358`, CMake `3.31.6`, and builds only `arm64-v8a`.

## Package layout

```text
ColdLyrics-v1.0.0-arm64-v8a.levipack
└── coldlyrics/
    ├── manifest.json
    ├── libcoldlyrics.so
    ├── config/
    └── resources/
```

## Planned features (not yet implemented)

- Vanilla Minecraft music + user-provided custom tracks
- Hybrid lookup with automatic metadata lookup where supported and manual fallback
- Online timestamped lyrics lookup; optional local `.lrc` fallback
- HUD overlay; experimental 3D/world-space display only after a supported render path is verified
- Fade, Floating, and Scatter animation choices
- Search history, favorites, cache, and compact settings
- Lightweight behavior: no continuous audio recording and no bundled large music library
