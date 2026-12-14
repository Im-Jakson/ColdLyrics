# ColdLyrics

> ## ⚠️ Project status: unfinished, no longer developed
>
> ColdLyrics (v1.3.0) is an **unfinished beta**. Development has stopped. It builds and loads in LeviLauncher, and the menu, online lyric search, library, lyric list and Sky display mode were written, but several parts were **never fully tested on a device** (local audio playback, library, lyric sync) and some things are missing (no in-world 3D text, no streaming, no automatic detection of music from other apps).
>
> It is **open source under the MIT license**: anyone may fork, modify, remake or reuse it, no permission needed. If you continue it, please check the *Limits* section below first.
>
> **Indonesia:** proyek ini belum selesai dan tidak dilanjutkan. Kode bersifat open source (MIT), siapa pun boleh fork, ubah, atau remake.

**Your Music. Your Lyrics. Your Atmosphere.**

A lightweight lyrics overlay for Minecraft Bedrock on **LeviLauncher Android** (native C++, `arm64-v8a`, no Java/Kotlin code, no bundled audio). Search a song, get timed lyrics on your HUD, and keep them in sync with the song you play.

## Install

1. Download `ColdLyrics-v<version>-arm64-v8a.levipack` from the **[Releases](../../releases)** page (no GitHub login needed).
2. Import it in LeviLauncher (mods) and enable it.
3. In game, open the Mod Menu → **ColdLyrics**. Everything is on that one page.

> **Indonesia:** unduh file `.levipack` dari halaman Releases, impor di LeviLauncher, aktifkan, lalu buka Mod Menu → ColdLyrics.

## How to use

The flow is: **pick a song → find its lyrics online → choose the matching version → Play.**

1. **Pick a song.** Menu → **Open Library**, then press **Select #1 … #6** (use **Next Page** / **Previous Page**). *Library View* switches between All, Local Files, Favorites and History. No file yet? Type `Artist - Title` in the **Song** box instead.
2. **Search lyrics online.** Picking a song from the library searches automatically; with the Song box, press **Search Lyrics Online**.
3. **Choose the matching version.** A list appears on screen with every version found: title, length, `[Synced]` or `[Plain]`, and the first lyric line so you can recognise the right one. Press **Select #n** to use it. **Show Search Results** reopens the list.
4. **Press Play / Pause.** If the song has an audio file in `resources/music` it plays for real and the lyrics follow it. Otherwise only the lyric clock runs, so press Play when your own player starts.
5. **Lyrics early or late?** Use **Lyrics Earlier / Later** (−1 s, −0.25 s, +0.25 s, +1 s). The correction is remembered for that song; **Reset Lyric Sync** clears it.

Your own audio: put `Artist - Title.mp3` (mp3, m4a, aac, ogg, opus, wav, flac) in the mod's `resources/music` folder.

| Menu button | What it does |
|---|---|
| **Open Library / Library View** | Lists your songs (local files, favorites, history). |
| **Search Lyrics Online** | Looks up the Song box (empty = the current song) and shows all versions found. |
| **Show Search Results** | Reopens the version list. |
| **Select #1–#6, Next/Previous Page, Close List** | Operate whichever list is open. |
| **Play / Pause** | Plays/pauses local audio (if found) and the lyric clock. |
| **Previous / Next Track** | Move through your library. Previous restarts the song first if it is past 3 seconds. |
| **Add / Remove Favorite** | Toggles the current song in Favorites. |
| **Lyrics Earlier / Later, Reset Lyric Sync** | Corrects the lyric timing for this song. |
| **Clear Lyrics Cache** | Clears the offline lyrics cache. |

**Volume** (menu slider) only affects local audio.

Optional on-screen shortcut buttons (Play, Prev, Next, Fav) exist but are hidden by default so they do not pile up in the middle of the screen. Show and place them in the launcher's HUD editor if you want them.

Lyrics come from the free [LRCLIB](https://lrclib.net) service (timed LRC when available, otherwise plain lyrics with estimated timing), or from your own `.lrc` / `.txt` files in `resources/lyrics` (name them `Artist - Title.lrc`). Every lookup is cached on disk, so a song you searched once works offline later.

## Settings (Mod Menu → ColdLyrics)

| Setting | Values |
|---|---|
| Lyrics Source | 0 Online, 1 Local files, 2 Both |
| Music Source | 0 Vanilla (built-in instrumental list), 1 Custom (favorites, history, local files), 2 Both |
| Display Mode | HUD (lines near the bottom) or **Sky (3D look)**: big words appear one by one along a gentle arc near the top of the screen. It is a 2D overlay, not text inside the world. |
| Animation Style | 0 Fade, 1 Float, 2 Scatter |
| Animation Speed | 0.5 – 2.0 |
| Lyrics Size / Panel Opacity | appearance |
| Cache Lyrics | keep looked-up lyrics on disk |
| Offline Mode | cache and local files only, never touches the network |
| Auto Search | fetch lyrics automatically when a song is selected (and on start for the last song) |
| Debug Mode | diagnostic text on screen and verbose logcat (`ColdLyrics` tag) |

## Limits (what this mod does *not* do)

- It only plays audio files **you put in `resources/music`** (mp3, m4a, ogg, wav, flac). It does not stream music and cannot read what another app is playing: Android only gives that to apps with notification access. Without a local file the lyric clock is driven by the **Play / Pause** button.
- **Sky** mode is a 2D overlay with a floating look. Text anchored inside the Minecraft world would need a hook into the game's renderer, which the launcher's overlay API does not offer.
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
- **Text not visible:** turn on *Debug Mode*; the overlay then prints the HUD size and state.
- **Nothing happens on Search:** make sure the Song box is filled, then check the status line under the lyrics (Debug Mode shows more).
