// Host-side unit tests for the platform independent parts (no Android needed).
//   clang++ -std=c++20 -I src -I <nlohmann-json>/include -I <jdk>/include -I <jdk>/include/linux \
//       tests/unit_tests.cpp src/Common.cpp src/Lrc.cpp src/Store.cpp src/Provider.cpp src/Net.cpp -o unit_tests
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "Common.hpp"
#include "Lrc.hpp"
#include "Provider.hpp"
#include "Store.hpp"

namespace fs = std::filesystem;
static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

using namespace cl;

static void testLrc() {
    const std::string lrc =
        "\xEF\xBB\xBF[ti:Song]\r\n[ar:Someone]\r\n[offset:+500]\r\n"
        "[00:10.00]Hello world\r\n"
        "[00:20.50][01:00.00]Chorus <00:20.60>line\r\n"
        "[00:05.5]Early\r\n"
        "[02:00]\r\n"
        "garbage line\r\n";
    Lyrics l = parseLrc(lrc);
    CHECK(l.synced);
    CHECK(l.lines.size() == 5);
    CHECK(l.lines[0].text == "Early");
    CHECK(l.lines[0].ms == 5000);            // 5500 - 500 offset
    CHECK(l.lines[1].ms == 9500);            // 10000 - 500
    CHECK(l.lines[1].text == "Hello world");
    CHECK(l.lines[2].text == "Chorus line"); // word tag stripped
    CHECK(l.lines[2].ms == 20000);
    CHECK(l.lines[3].ms == 59500);           // second stamp of same line
    CHECK(l.lines[4].text.empty());          // instrumental gap kept

    CHECK(findLine(l, 0) == -1);
    CHECK(findLine(l, 5000) == 0);
    CHECK(findLine(l, 9499) == 0);
    CHECK(findLine(l, 9500) == 1);
    CHECK(findLine(l, 10'000'000) == 4);

    Lyrics empty = parseLrc("no stamps here\njust text");
    CHECK(empty.empty());

    Lyrics plain = parsePlain("one\n\n two \nthree\n", 9000);
    CHECK(!plain.synced);
    CHECK(plain.lines.size() == 3);
    CHECK(plain.lines[1].text == "two");
    CHECK(plain.lines[1].ms == 3000);
    Lyrics plain2 = parsePlain("a\nb", 0);
    CHECK(plain2.lines[1].ms == 4000);

    CHECK(buildLyrics("", "x\ny", 2000).synced == false);
    CHECK(buildLyrics("[00:01.00]x", "x\ny", 2000).synced == true);
    CHECK(buildLyrics("junk", "x\ny", 2000).lines.size() == 2);  // bad synced falls back to plain
    CHECK(buildLyrics("", "", 0).empty());

    // Time stamp edge cases
    CHECK(parseLrc("[1:2.3]a").lines[0].ms == 62300);
    CHECK(parseLrc("[00:01:50]a").lines[0].ms == 1500);
    CHECK(parseLrc("[00:01.123]a").lines[0].ms == 1123);
    CHECK(parseLrc("[ar:x]").empty());
}

static void testCommon() {
    CHECK(normalizeKey("Artist - Title") == normalizeKey("title ARTIST"));
    CHECK(normalizeKey("A, B!") == "a b");
    CHECK(utf8Length("h\xC3\xA9llo") == 5);
    CHECK(utf8Truncate("abcdef", 3) == "abc...");
    CHECK(utf8Truncate("abc", 3) == "abc");
    std::string s = "a\xE3\x81\x82";
    CHECK(popUtf8(s) && s == "a");
    std::string u;
    appendUtf8(u, 0x3042);
    CHECK(u == "\xE3\x81\x82");
    CHECK(urlEncode("a b&c/\xC3\xA9") == "a%20b%26c%2F%C3%A9");
    CHECK(formatTime(65'000) == "1:05");
    CHECK(formatTime(-5) == "0:00");
    CHECK(hashHex("x").size() == 16 && hashHex("x") == hashHex("x") && hashHex("x") != hashHex("y"));
    CHECK(trim("  a b \r\n") == "a b");
}

static void testStore(const fs::path& root) {
    Store st;
    st.init(root / "config", root / "data", root / "res");

    {
        TrackInfo t;
        t.artist = "Coldplay";
        t.title = "Yellow";
        CHECK(st.syncOffset(t) == 0);
        st.setSyncOffset(t, 1250);
        CHECK(st.syncOffset(t) == 1250);
        Store again;
        again.init(root / "config", root / "data", root / "res");
        again.loadLibrary();
        CHECK(again.syncOffset(t) == 1250);  // persisted
        st.setSyncOffset(t, 0);
        CHECK(st.syncOffset(t) == 0);
    }

    Settings def = st.loadSettings();
    CHECK(def.animSpeed == 1.0f && def.cacheEnabled);

    Settings s;
    s.animStyle = 2;
    s.animSpeed = 1.5f;
    s.offlineMode = true;
    st.saveSettings(s);
    Settings back = st.loadSettings();
    CHECK(back.animStyle == 2 && back.animSpeed == 1.5f && back.offlineMode);

    // out-of-range values are clamped, corrupt file falls back to defaults
    {
        std::ofstream(root / "config" / "settings.json") << R"({"animStyle": 99, "animSpeed": 50})";
        Settings c = st.loadSettings();
        CHECK(c.animStyle == 2 && c.animSpeed == 2.0f);
        std::ofstream(root / "config" / "settings.json") << "{not json";
        CHECK(st.loadSettings().animStyle == 0);
    }

    TrackInfo a;
    a.title = "Song A";
    a.artist = "Band";
    TrackInfo b;
    b.title = "Song B";
    st.loadLibrary();
    st.pushHistory(a);
    st.pushHistory(b);
    st.pushHistory(a);  // moves to front, no duplicate
    CHECK(st.history().size() == 2 && st.history()[0].title == "Song A");
    CHECK(st.toggleFavorite(a) == true && st.isFavorite(a));
    CHECK(st.toggleFavorite(a) == false && !st.isFavorite(a));
    st.toggleFavorite(b);

    Store st2;  // reload from disk
    st2.init(root / "config", root / "data", root / "res");
    st2.loadLibrary();
    CHECK(st2.history().size() == 2);
    CHECK(st2.favorites().size() == 1 && st2.favorites()[0].title == "Song B");
    CHECK(st2.lastTrack() && st2.lastTrack()->title == "Song A");

    CachedLyrics c;
    c.track = a;
    c.synced = "[00:01.00]hi";
    c.plain = "hi";
    st.writeCache("key one", c);
    auto got = st.readCache("key one");
    CHECK(got && got->track.title == "Song A" && got->synced == "[00:01.00]hi");
    CHECK(!st.readCache("missing"));
    CHECK(st.cacheCount() == 1);
    for (int i = 0; i < 100; ++i) st.writeCache("k" + std::to_string(i), c);
    CHECK(st.cacheCount() <= 80);  // capped
    CHECK(st.clearCache() > 0 && st.cacheCount() == 0);
}

static void testProvider(const fs::path& root) {
    fs::create_directories(root / "lyr");
    std::ofstream(root / "lyr" / "Daft Punk - Get Lucky.lrc") << "[00:01.00]We've come too far\n[00:05.00]To give up who we are\n";
    std::ofstream(root / "lyr" / "Plain Song.txt") << "line one\nline two\n";
    std::ofstream(root / "lyr" / "ignore.png") << "x";

    auto r = lookupLocal("get lucky daft punk", {root / "lyr"});
    CHECK(r.status == FetchResult::Status::Ok && r.lyrics.synced && r.lyrics.lines.size() == 2);
    CHECK(r.track.artist == "Daft Punk" && r.track.title == "Get Lucky");
    CHECK(lookupLocal("Get Lucky", {root / "lyr"}).status == FetchResult::Status::Ok);
    CHECK(lookupLocal("plain song", {root / "lyr"}).status == FetchResult::Status::Ok);
    CHECK(lookupLocal("totally different", {root / "lyr"}).status == FetchResult::Status::NotFound);
    CHECK(lookupLocal("", {root / "lyr"}).status == FetchResult::Status::NotFound);
    CHECK(lookupLocal("get lucky", {root / "does-not-exist"}).status == FetchResult::Status::NotFound);

    auto tracks = listLocalTracks({root / "lyr"});
    CHECK(tracks.size() == 2);

    auto t = parseTrackName("Artist Name - The Title - Live");
    CHECK(t.artist == "Artist Name" && t.title == "The Title - Live");
    CHECK(parseTrackName("Just A Title").artist.empty());
    CHECK(vanillaTracks().size() >= 10 && vanillaTracks()[0].instrumental);

    const std::string body = R"json([
      {"trackName":"Get Lucky (Radio Edit)","artistName":"Cover Band","duration":200,"instrumental":false,"plainLyrics":"plain only","syncedLyrics":null},
      {"trackName":"Get Lucky","artistName":"Daft Punk","duration":248.5,"instrumental":false,"plainLyrics":"p","syncedLyrics":"[00:01.00]We've come too far\n[00:05.00]To give up"},
      {"trackName":"Get Lucky","artistName":"Daft Punk","duration":248,"instrumental":false,"plainLyrics":null,"syncedLyrics":null}
    ])json";
    auto online = parseOnlineResponse(body, "daft punk get lucky");
    CHECK(online.status == FetchResult::Status::Ok);
    CHECK(online.track.artist == "Daft Punk" && online.track.durationMs == 248500);
    CHECK(online.lyrics.synced && online.lyrics.lines.size() == 2);
    CHECK(parseOnlineResponse("[]", "x").status == FetchResult::Status::NotFound);
    CHECK(parseOnlineResponse("not json", "x").status == FetchResult::Status::NetError);
    CHECK(parseOnlineResponse(R"json([{"trackName":"X","artistName":"Y","plainLyrics":null,"syncedLyrics":null,"instrumental":false}])json", "x")
              .status == FetchResult::Status::NotFound);
    auto inst = parseOnlineResponse(R"json([{"trackName":"X","artistName":"Y","instrumental":true,"duration":10}])json", "x");
    CHECK(inst.status == FetchResult::Status::Ok && inst.lyrics.instrumental);
    CHECK(online.alts.size() >= 1 && online.alts[0].track.artist == "Daft Punk");

    // Alternatives are ranked and only include entries that have lyrics.
    auto multi = parseOnlineResponse(R"json([
      {"trackName":"Yellow","artistName":"Cover Band","duration":200,"syncedLyrics":"[00:01.00]a","plainLyrics":"a","instrumental":false},
      {"trackName":"Yellow","artistName":"Coldplay","duration":267,"syncedLyrics":"[00:01.00]b","plainLyrics":"b","instrumental":false},
      {"trackName":"Yellow","artistName":"Nobody","duration":1,"syncedLyrics":null,"plainLyrics":null,"instrumental":false}
    ])json", "coldplay yellow");
    CHECK(multi.status == FetchResult::Status::Ok && multi.track.artist == "Coldplay");
    CHECK(multi.alts.size() == 2 && multi.alts[0].hasSync && multi.alts[0].preview == "b");
    CHECK(multi.alts.size() == 2 && multi.alts[0].track.artist == "Coldplay" && multi.alts[1].track.artist == "Cover Band");
}

static void testAudioLookup(const fs::path& root) {
    const fs::path dir = root / "music";
    fs::create_directories(dir);
    { std::ofstream(dir / "Coldplay - Yellow.mp3") << "x"; }
    { std::ofstream(dir / "notes.txt") << "x"; }
    auto list = listLocalAudio({dir});
    CHECK(list.size() == 1 && list[0].track.artist == "Coldplay" && list[0].track.title == "Yellow");
    TrackInfo t;
    t.artist = "Coldplay";
    t.title = "Yellow";
    CHECK(findAudioFile({dir}, t, "").filename() == "Coldplay - Yellow.mp3");
    TrackInfo other;
    other.artist = "Someone";
    other.title = "Else";
    CHECK(findAudioFile({dir}, other, "").empty());
    CHECK(findAudioFile({dir}, other, "yellow coldplay").filename() == "Coldplay - Yellow.mp3");
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("coldlyrics_test_" + std::to_string(std::rand()));
    fs::create_directories(root);
    testCommon();
    testLrc();
    testStore(root);
    testProvider(root);
    testAudioLookup(root);
    fs::remove_all(root);
    std::printf(failures ? "%d FAILURE(S)\n" : "ALL TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
