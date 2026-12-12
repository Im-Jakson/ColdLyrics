# ColdLyrics

**Your Music. Your Lyrics. Your Atmosphere.**

A lightweight lyrics overlay for Minecraft Bedrock on **LeviLauncher Android** (native C++, `arm64-v8a`, no Java/Kotlin code, no bundled audio). Search a song, get timed lyrics on your HUD, and keep them in sync with the song you play.

## Install

1. Download `ColdLyrics-v<version>-arm64-v8a.levipack` from the **[Releases](../../releases)** page (no GitHub login needed).
2. Import it in LeviLauncher (mods) and enable it.
3. In game, open the Mod Menu: you get the **ColdLyrics** module and on-screen buttons.

> **Indonesia:** unduh file `.levipack` dari halaman Releases, impor di LeviLauncher, aktifkan, lalu buka Mod Menu di dalam game.

## How to use

| Button | What it does |
|---|---|
| **Find** | Opens the search box (soft keyboard). Type `Artist - Title`, press Enter. Press Find again to submit. Empty search reloads the current song. |
| **Play** | Starts / pauses the lyric clock. Press it when your song starts. |
| **Prev / Next** | Previous / next song from your library. Prev restarts the song first if it is past 3 seconds. |
| **Fav** | Add or remove the current song from favorites. |
| **Lyrics** | Show or hide the overlay. |
| **Clear** | Clears the offline lyrics cache. |

Lyrics come from the free [LRCLIB](https://lrclib.net) service (timed LRC when available, otherwise plain lyrics with estimated timing), or from your own `.lrc` / `.txt` files in `resources/lyrics` (name them `Artist - Title.lrc`). Every lookup is cached on disk, so a song you searched once works offline later.

## Settings (Mod Menu → ColdLyrics)

| Setting | Values |
|---|---|
| Lyrics Source | 0 Online, 1 Local files, 2 Both |
| Music Source | 0 Vanilla (built-in instrumental list), 1 Custom (favorites, history, local files), 2 Both |
| Display Mode | 0 HUD, 1 3D (experimental: large floating text with a gentle sway; it is still a 2D overlay) |
| Animation Style | 0 Fade, 1 Float, 2 Scatter |
| Animation Speed | 0.5 – 2.0 |
| Lyrics Size / Panel Opacity | appearance |
| Cache Lyrics | keep looked-up lyrics on disk |
| Offline Mode | cache and local files only, never touches the network |
| Auto Search | fetch lyrics automatically when a song is selected (and on start for the last song) |
| Debug Mode | diagnostic text on screen and verbose logcat (`ColdLyrics` tag) |
| HUD Units | 0 screen fractions (default), 1 pixels. Switch this if text is invisible or mis-sized. |

## Limits (what this mod does *not* do)

- It does **not play audio** and cannot read what another app is playing: Android only gives that to apps with notification access. The lyric clock is driven by the **Play / Pause** buttons, so press Play when your song starts.
- Vanilla Minecraft music has no lyrics; the Vanilla source only lists the track names.
- Text uses the launcher's built-in font; some non-Latin scripts may show as boxes.
- Network lookups use a 6 second timeout; failures show a message instead of freezing the game.

## Light on resources

No audio buffers, no bundled TLS/HTTP library (requests go through Android's own `HttpURLConnection`), only the current song's lyrics in memory, a cache capped at 80 songs, and an overlay thread that sleeps until the next lyric line is due.

## Build

GitHub Actions (`.github/workflows/build.yml`) runs the unit tests, builds with NDK 28 for `arm64-v8a`, and uploads the `.levipack` as an artifact. Pushing a tag such as `v1.1.0` also publishes it as a public release.

Host-side unit tests (parser, cache, lookup) can be run without Android; see the header of `tests/unit_tests.cpp`.

## Troubleshooting

- **No menu or buttons:** check logcat for `ColdLyrics` / the preloader: a rejected registration is logged with the reason.
- **Text not visible or the wrong size:** Mod Menu → ColdLyrics → *HUD Units* → 1.
- **Nothing happens on Find:** turn on *Debug Mode* and watch whether key events arrive; some keyboards do not deliver characters to the game.
