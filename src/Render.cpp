// Overlay drawing: builds the list of draw commands for one frame.
//
// Layout is written in screen fractions (0..1, text size = fraction of screen
// height) and converted by the Painter to what the launcher's overlay expects:
// view PIXELS, ARGB colours, baseline-anchored text. Centered text uses the
// launcher's special x = -20000 + offset / w = -2 encoding, and the text
// background box is requested through x3 (ARGB bit-cast into a float). The
// launcher already draws a soft shadow under text, so none is added here.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Common.hpp"
#include "Engine.hpp"

namespace cl {
namespace {

using pl::modmenu::DrawCommand;
using pl::modmenu::DrawCommandType;

constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kBlack = 0x000000;
constexpr uint32_t kLavender = 0xEBE3FF;
constexpr uint32_t kAccent = 0xB9A6FF;

float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float easeOut(float t) {
    const float u = 1.0f - clamp01(t);
    return 1.0f - u * u * u;
}

uint32_t argb(float alpha, uint32_t rgb) {
    const auto a = static_cast<uint32_t>(clamp01(alpha) * 255.0f + 0.5f);
    return (a << 24) | (rgb & 0xFFFFFF);
}

// Deterministic pseudo random value in [0, 1).
float hash01(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFFFF) / 16777216.0f;
}

struct Painter {
    std::vector<DrawCommand> out;
    float W = 1920;
    float H = 1080;
    float bgOpacity = 0.0f;  // text background alpha (HUD mode), 0 = none

    float aspect() const { return W / H; }

    void rect(float x, float y, float w, float h, uint32_t color, float radiusPx = 0.0f) {
        DrawCommand d;
        d.type = DrawCommandType::RectFilled;
        d.x = x * W;
        d.y = y * H;
        d.w = w * W;
        d.h = h * H;
        d.x3 = radiusPx;
        d.color = color;
        out.push_back(std::move(d));
    }

    static float bitcast(uint32_t v) {
        float f;
        std::memcpy(&f, &v, sizeof f);
        return f;
    }

    // Left-aligned text at a fractional position. `bg` is an ARGB box colour or 0.
    void text(float x, float y, float size, uint32_t color, const std::string& s, uint32_t bg = 0) {
        DrawCommand d;
        d.type = DrawCommandType::Text;
        d.x = x * W;
        d.y = y * H;
        d.w = 0;
        d.size = size * H;
        d.color = color;
        d.text = s;
        if (bg != 0) d.x3 = bitcast(bg);
        out.push_back(std::move(d));
    }

    // Horizontally centered text around cx (fraction). Offset is clamped so the
    // launcher keeps reading it as "center + offset".
    void textCenter(float cx, float y, float size, uint32_t color, const std::string& s, uint32_t bg = 0) {
        DrawCommand d;
        d.type = DrawCommandType::Text;
        d.x = -20000.0f + std::min(900.0f, std::max(-900.0f, (cx - 0.5f) * W));
        d.y = y * H;
        d.w = -2;
        d.size = size * H;
        d.color = color;
        d.text = s;
        if (bg != 0) d.x3 = bitcast(bg);
        out.push_back(std::move(d));
    }

    // Approximate text width as a fraction of screen width (no measuring call in
    // the overlay API). Narrow for Latin, a full em for CJK.
    float width(std::string_view s, float size) const {
        float em = 0.0f;
        for (unsigned char c : s) {
            if ((c & 0xC0) == 0x80) continue;
            if (c < 0x80) em += 0.52f;
            else if (c < 0xE3) em += 0.6f;
            else em += 1.0f;
        }
        return em * size / aspect();
    }

    uint32_t bgFor(float alpha) const { return bgOpacity > 0.01f ? argb(bgOpacity * alpha, kBlack) : 0; }
};

struct WordFx {
    bool scatter = false;
    float elapsed = 0.0f;  // seconds since the line appeared
    float dur = 0.45f;     // animation length in seconds
    float wave = 0.0f;     // vertical wave amplitude (3D mode)
    float time = 0.0f;     // global time for waves
    uint32_t seed = 0;
};

std::vector<std::string> splitWords(const std::string& text) {
    std::vector<std::string> words;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        // Text without spaces (CJK) is chunked so it can still animate per piece.
        if (utf8Length(cur) > 12) {
            std::string chunk;
            size_t count = 0;
            for (size_t i = 0; i < cur.size(); ++i) {
                const bool lead = (static_cast<unsigned char>(cur[i]) & 0xC0) != 0x80;
                if (lead && count == 6) {
                    words.push_back(chunk);
                    chunk.clear();
                    count = 0;
                }
                if (lead) ++count;
                chunk.push_back(cur[i]);
            }
            if (!chunk.empty()) words.push_back(chunk);
        } else {
            words.push_back(cur);
        }
        cur.clear();
    };
    for (char c : text) {
        if (c == ' ') flush();
        else cur.push_back(c);
    }
    flush();
    return words;
}

// Draws one centered line. Fits it to the screen and optionally animates words.
void drawLine(Painter& P, const std::string& text, float cx, float y, float size, float alpha,
              const WordFx* fx) {
    if (text.empty() || alpha < 0.02f) return;
    float w = P.width(text, size);
    const float maxW = 0.88f;
    if (w > maxW) {
        size *= maxW / w;
        w = maxW;
    }
    const bool perWord = fx && (fx->scatter || fx->wave > 0.0f);
    if (!perWord) {
        P.textCenter(cx, y, size, argb(alpha, kWhite), text, P.bgFor(alpha));
        return;
    }

    const auto words = splitWords(text);
    const float space = P.width(" ", size);
    float x = cx - w / 2;
    for (size_t i = 0; i < words.size(); ++i) {
        const float ww = P.width(words[i], size);
        float dx = 0.0f;
        float dy = 0.0f;
        float a = alpha;
        if (fx->scatter) {
            const float delay = static_cast<float>(i) * 0.045f;
            const float e = easeOut((fx->elapsed - delay) / fx->dur);
            const float off = 1.0f - e;
            dx = (hash01(fx->seed, static_cast<uint32_t>(i), 1) - 0.5f) * 0.20f * off;
            dy = (hash01(fx->seed, static_cast<uint32_t>(i), 2) - 0.5f) * 0.14f * off;
            a = alpha * e;
        }
        if (fx->wave > 0.0f) dy += fx->wave * std::sin(fx->time * 2.2f + static_cast<float>(i) * 0.8f);
        if (a >= 0.02f) P.text(x + dx, y + dy, size, argb(a, kWhite), words[i]);
        x += ww + space;
    }
}

// "Sky" mode: big words that appear one by one along a gentle arc, like text
// floating above the horizon. It is a 2D overlay (the launcher offers no
// world-space drawing), but the arc, depth scaling and drift give the 3D look.
void drawSky(Painter& P, const std::string& cur, const std::string& prev, float sinceChangeSec, float revealMs,
             float spanMs, bool progressive, float t, float size, float speed, int style, uint32_t seed) {
    constexpr float kBaseY = 0.30f;
    if (!prev.empty()) {  // previous line lifts away and fades
        const float a = 1.0f - clamp01(sinceChangeSec / (0.45f / speed));
        if (a > 0.03f) P.textCenter(0.5f, kBaseY - 0.06f - 0.05f * (1.0f - a), size * 0.55f, argb(a * 0.5f, kLavender), prev);
    }
    if (cur.empty()) return;

    const auto words = splitWords(cur);
    const float space = P.width(" ", size);
    float total = 0.0f;
    for (const auto& w : words) total += P.width(w, size) + space;
    total -= space;
    if (total > 0.86f) {
        size *= 0.86f / total;
        total = 0.86f;
    }
    const float sp = P.width(" ", size);
    float x = 0.5f - total / 2 + 0.010f * std::sin(t * 0.5f);
    const float n = static_cast<float>(words.size());
    for (size_t i = 0; i < words.size(); ++i) {
        const float ww = P.width(words[i], size);
        const float u = clamp01(std::fabs((x + ww / 2 - 0.5f) / 0.5f));  // 0 center .. 1 edge
        const float appearAt = progressive ? (static_cast<float>(i) / std::max(1.0f, n)) * spanMs : static_cast<float>(i) * 70.0f;
        const float local = (revealMs - appearAt) / (260.0f / speed);
        if (local > 0.0f) {
            const float e = easeOut(local);
            float dx = 0.0f;
            float dy = 0.0f;
            if (style == 1) dy = (1.0f - e) * 0.045f;
            else if (style == 2) {
                dx = (hash01(seed, static_cast<uint32_t>(i), 1) - 0.5f) * 0.12f * (1.0f - e);
                dy = (hash01(seed, static_cast<uint32_t>(i), 2) - 0.5f) * 0.10f * (1.0f - e);
            }
            const float ws = size * (0.78f + 0.22f * e) * (1.0f - 0.14f * u * u);
            const float y = kBaseY + 0.055f * u * u + 0.006f * std::sin(t * 1.1f + static_cast<float>(i) * 0.7f) + dy;
            P.text(x + dx, y, ws, argb(e, kLavender), words[i]);
        }
        x += ww + sp;
    }
}

struct PanelRow {
    std::string main;
    std::string sub;
    bool current = false;
};

// Picker list (search results or library) on the left side of the screen.
void drawPanel(Painter& P, const std::string& title, const std::vector<PanelRow>& rows, const std::string& footer) {
    const uint32_t bg = argb(0.62f, kBlack);
    const float x = 0.03f;
    float y = 0.13f;
    P.text(x, y, 0.034f, argb(1.0f, kAccent), title, bg);
    y += 0.058f;
    if (rows.empty()) {
        P.text(x, y, 0.028f, argb(0.9f, kWhite), "Nothing to show here yet.", bg);
        y += 0.06f;
    }
    int n = 1;
    for (const auto& r : rows) {
        const uint32_t color = r.current ? argb(1.0f, kAccent) : argb(1.0f, kWhite);
        P.text(x, y, 0.029f, color, std::to_string(n) + "   " + r.main, bg);
        if (!r.sub.empty()) P.text(x + 0.03f, y + 0.034f, 0.023f, argb(0.78f, kLavender), r.sub, bg);
        y += 0.081f;
        ++n;
    }
    if (!footer.empty()) P.text(x, y + 0.005f, 0.024f, argb(0.9f, kWhite), footer, bg);
}

}  // namespace

std::vector<DrawCommand> Engine::buildFrameLocked(Clock::time_point now, std::chrono::milliseconds& wait) {
    using namespace std::chrono_literals;
    wait = 250ms;
    ++frames_;

    if (panel_ != Panel::None && now > panelUntil_) panel_ = Panel::None;
    const bool panelOpen = panel_ != Panel::None;
    const bool showLyrics = s_.lyricsHud;
    if (!showLyrics && !s_.debugMode && !panelOpen) {
        wait = 500ms;
        return {};
    }

    Painter P;
    P.W = static_cast<float>(screenW_);
    P.H = static_cast<float>(screenH_);
    {
        const auto hud = pl::modmenu::getHudSurfaceSize();
        if (hud.width > 16.0f && hud.height > 16.0f) {
            P.W = hud.width;
            P.H = hud.height;
        }
    }
    P.bgOpacity = s_.displayMode == 0 ? s_.opacity : 0.0f;

    const bool mode3d = s_.displayMode == 1;
    const float t = std::chrono::duration<float>(now - epoch_).count();

    // --- playback position & current line ------------------------------------
    if (playing_ && audioReady_ && now - lastAudioSync_ > 400ms) {
        lastAudioSync_ = now;
        const int64_t ap = audio_.positionMs();
        if (ap >= 0) {  // follow the real player so lyrics never drift
            baseMs_ = ap;
            anchor_ = now;
        }
        if (!audio_.playing()) {  // reached the end (or was stopped elsewhere)
            playing_ = false;
            if (ap >= 0) baseMs_ = ap;
            setStatusLocked("Finished. Press Next, or Play to restart.", 4);
        }
    }
    int64_t end = endMsLocked();
    int64_t pos = positionLocked(now);
    if (playing_ && end > 0 && pos >= end) {
        playing_ = false;
        baseMs_ = end;
        pos = end;
        setStatusLocked("Finished. Press Next, or Play to restart.", 4);
    }
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(lyrics_.lines.size());
    const int64_t lyricPos = pos - offsetMs_;
    const std::ptrdiff_t idx = n > 0 ? findLine(lyrics_, lyricPos) : -1;
    if (idx != lineIdx_) {
        lineIdx_ = idx;
        lineChangedAt_ = now;
    }

    // --- lyrics block ---------------------------------------------------------
    if (showLyrics && !panelOpen) {
        const float speed = s_.animSpeed;
        const bool scatterStyle = s_.animStyle == 2;
        const float dur = (scatterStyle ? 0.75f : 0.45f) / speed;
        const float elapsed = std::chrono::duration<float>(now - lineChangedAt_).count();
        const float p = clamp01(elapsed / dur);
        const float e = easeOut(p);
        const bool animating = p < 1.0f;

        const float size = (mode3d ? 0.072f : 0.043f) * s_.fontScale;
        const float side = size * 0.70f;
        const float gap = size * 1.55f;
        const float baseY = mode3d ? 0.40f : 0.70f;
        const float cx = 0.5f;
        const float cy = baseY;
        const float prevY = cy - gap * 0.85f;
        const float nextY = cy + gap * 0.85f;
        const float prevA = 0.55f;
        const float nextA = 0.60f;

        auto textOf = [&](std::ptrdiff_t i) -> std::string {
            if (i < 0 || i >= n) return {};
            const std::string& s = lyrics_.lines[static_cast<size_t>(i)].text;
            return s.empty() ? std::string("...") : utf8Truncate(s, 80);
        };

        std::string prev;
        std::string cur;
        std::string next;
        const bool haveLyrics = n > 0;
        if (haveLyrics) {
            prev = textOf(idx - 1);
            cur = idx >= 0 ? textOf(idx) : (hasTrack_ ? track_.display() : std::string("..."));
            next = textOf(idx + 1);
        } else if (lyrics_.instrumental || (hasTrack_ && track_.instrumental)) {
            cur = hasTrack_ ? track_.display() : "Instrumental";
            next = "(instrumental)";
        } else if (loading_) {
            cur = "Searching...";
        } else if (hasTrack_) {
            cur = utf8Truncate(track_.display(), 60);
        } else {
            cur = "ColdLyrics";
            next = "Open the menu and use Search";
        }

        WordFx fx;
        fx.scatter = scatterStyle && haveLyrics;
        fx.elapsed = elapsed;
        fx.dur = dur;
        fx.wave = 0.0f;
        fx.time = t;
        fx.seed = static_cast<uint32_t>(idx + 7);

        const bool animate = haveLyrics && animating && (idx >= 0);
        if (mode3d) {
            const bool synced = haveLyrics && idx >= 0;
            float revealMs = elapsed * 1000.0f;
            float spanMs = 0.0f;
            if (synced) {
                const int64_t start = lyrics_.lines[static_cast<size_t>(idx)].ms;
                const int64_t lineDur = idx + 1 < n ? lyrics_.lines[static_cast<size_t>(idx + 1)].ms - start : 4000;
                revealMs = static_cast<float>(lyricPos - start);
                spanMs = std::min(3200.0f, std::max(500.0f, static_cast<float>(lineDur) * 0.7f));
            }
            drawSky(P, cur, haveLyrics ? prev : std::string(), elapsed, revealMs, spanMs, synced, t, size, speed,
                    s_.animStyle, static_cast<uint32_t>(idx + 7));
        } else switch (s_.animStyle) {
            default:
            case 0: {  // Fade
                drawLine(P, prev, cx, prevY, side, animate ? 0.0f + prevA : prevA, nullptr);
                drawLine(P, cur, cx, cy, size, animate ? e : 1.0f, &fx);
                drawLine(P, next, cx, nextY, side, nextA, nullptr);
                break;
            }
            case 1: {  // Float: lines glide up one slot
                const float off = animate ? (1.0f - e) * gap * 0.85f : 0.0f;
                drawLine(P, prev, cx, prevY - off, side, animate ? lerp(1.0f, prevA, e) * 1.0f : prevA, nullptr);
                drawLine(P, cur, cx, cy + off, size, animate ? lerp(nextA, 1.0f, e) : 1.0f, &fx);
                drawLine(P, next, cx, nextY + off, side, animate ? nextA * e : nextA, nullptr);
                break;
            }
            case 2: {  // Scatter: words fly in from random offsets
                drawLine(P, prev, cx, prevY, side, animate ? lerp(1.0f, prevA, e) : prevA, nullptr);
                drawLine(P, cur, cx, cy, size, 1.0f, animate || !haveLyrics ? &fx : nullptr);
                drawLine(P, next, cx, nextY, side, animate ? nextA * e : nextA, nullptr);
                break;
            }
        }

        // Status line below the block.
        if (!status_.empty() && now < statusUntil_) {
            const float sy = mode3d ? 0.52f : (next.empty() ? cy : nextY) + side * 1.5f;
            const float ssize = 0.026f * s_.fontScale;
            drawLine(P, status_, 0.5f, sy, ssize, 0.95f, nullptr);
        }

        // Track info + progress at the top.
        if (s_.showTrackInfo && hasTrack_) {
            drawLine(P, utf8Truncate(track_.display(), 60) + (store_.isFavorite(track_) ? "  [fav]" : ""), 0.5f,
                     0.105f, 0.026f, 0.9f, nullptr);
            if (end > 0) {
                const float bw = 0.20f;
                const float frac = clamp01(static_cast<float>(pos) / static_cast<float>(end));
                P.rect(0.5f - bw / 2, 0.142f, bw, 0.004f, argb(0.30f, kWhite));
                P.rect(0.5f - bw / 2, 0.142f, bw * frac, 0.004f, argb(0.95f, kWhite));
            }
            std::string line = formatTime(pos);
            if (end > 0) line += " / " + formatTime(end);
            line += playing_ ? "" : "  (paused)";
            if (haveLyrics && !lyrics_.synced) line += "  ~estimated timing";
            if (offsetMs_ != 0) {
                char sb[32];
                std::snprintf(sb, sizeof sb, "  sync %+.2f s", static_cast<double>(offsetMs_) / 1000.0);
                line += sb;
            }
            drawLine(P, line, 0.5f, 0.152f, 0.020f, 0.8f, nullptr);
        }

        // --- wait time -----------------------------------------------------------
        if (animating && haveLyrics) wait = 33ms;
        else if (mode3d && playing_) wait = 33ms;
        if (playing_ && haveLyrics && idx + 1 < n) {
            const int64_t untilNext = lyrics_.lines[static_cast<size_t>(idx + 1)].ms - pos;
            wait = std::min<std::chrono::milliseconds>(wait, std::chrono::milliseconds(std::max<int64_t>(15, untilNext)));
        }
    }

    // --- picker list ------------------------------------------------------------
    if (panelOpen) {
        wait = std::min<std::chrono::milliseconds>(wait, 200ms);
        std::vector<PanelRow> rows;
        std::string title;
        std::string footer;
        const size_t first = panelPage_ * kPageSize;
        char buf[160];
        if (panel_ == Panel::Results) {
            const size_t pages = std::max<size_t>(1, (alts_.size() + kPageSize - 1) / kPageSize);
            std::snprintf(buf, sizeof buf, "Lyric versions found (%zu)   page %zu/%zu", alts_.size(), panelPage_ + 1, pages);
            title = buf;
            for (size_t i = first; i < alts_.size() && i < first + kPageSize; ++i) {
                const Alt& a = alts_[i];
                PanelRow r;
                std::string dur = a.track.durationMs > 0 ? "  " + formatTime(a.track.durationMs) : "";
                r.main = utf8Truncate(a.track.display(), 46) + dur + (a.hasSync ? "   [Synced]" : "   [Plain]");
                r.sub = a.preview.empty() ? "(no preview)" : "\"" + a.preview + "\"";
                r.current = i == altIdx_;
                rows.push_back(std::move(r));
            }
            footer = "Menu: Select #1-#6 to use a version | Next Page | Close List";
        } else {
            static const char* kViews[] = {"All", "Local Files", "Favorites", "History"};
            const size_t pages = std::max<size_t>(1, (libItems_.size() + kPageSize - 1) / kPageSize);
            std::snprintf(buf, sizeof buf, "Library - %s (%zu)   page %zu/%zu", kViews[libView_], libItems_.size(),
                          panelPage_ + 1, pages);
            title = buf;
            for (size_t i = first; i < libItems_.size() && i < first + kPageSize; ++i) {
                const LibItem& it = libItems_[i];
                PanelRow r;
                r.main = utf8Truncate(it.track.display(), 48);
                r.sub = std::string(it.audio ? "Audio file" : "No audio file") + (it.fav ? "  |  Favorite" : "");
                r.current = hasTrack_ && it.track.key() == track_.key();
                rows.push_back(std::move(r));
            }
            footer = "Menu: Select #1-#6 to load a song | Next Page | Library View | Close List";
        }
        drawPanel(P, title, rows, footer);
        if (!status_.empty() && now < statusUntil_) {
            P.text(0.03f, 0.87f, 0.026f, argb(1.0f, kWhite), utf8Truncate(status_, 100), argb(0.62f, kBlack));
        }
    }

    // --- debug overlay --------------------------------------------------------
    if (s_.debugMode) {
        char buf[200];
        std::snprintf(buf, sizeof(buf), "pos=%lld idx=%d/%d play=%d load=%d origin=%s", static_cast<long long>(pos),
                      static_cast<int>(idx), static_cast<int>(n), playing_ ? 1 : 0, loading_ ? 1 : 0,
                      origin_.empty() ? "-" : origin_.c_str());
        P.text(0.01f, 0.22f, 0.022f, argb(1.0f, kWhite), buf);
        std::snprintf(buf, sizeof(buf), "units=%s hud=%.0fx%.0f frames=%llu mode=%s style=%d", "px",
                      P.W, P.H, static_cast<unsigned long long>(frames_), mode3d ? "3d" : "hud",
                      s_.animStyle);
        P.text(0.01f, 0.25f, 0.022f, argb(1.0f, kWhite), buf);
        if (!lastNetNote_.empty()) P.text(0.01f, 0.28f, 0.022f, argb(1.0f, kWhite), "net: " + utf8Truncate(lastNetNote_, 90));
        if (P.out.empty()) wait = 500ms;
    }

    return std::move(P.out);
}

}  // namespace cl
