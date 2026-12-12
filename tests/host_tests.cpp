// Waveline - host-side tests for the portable core (no 3DS hardware needed)
//
// Build & run: tests/run_host_tests.sh   (add --live for network tests)
#include "core/crypto.h"
#include "core/paths.h"
#include "core/util.h"
#include "lyrics/lrclib.h"
#include "networking/http.h"
#include "spotify/api.h"
#include "spotify/auth.h"
#include "spotify/phonelogin.h"
#include "spotify/types.h"

#include <json-c/json.h>

#include "auth/lanreceiver.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

#include <cstdio>
#include <cstring>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (cond) g_pass++;                                                         \
        else { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static void testUtil()
{
    CHECK(util::urlEncode("a b&c/é") == "a%20b%26c%2F%C3%A9");
    CHECK(util::formatDuration(187000) == "3:07");
    CHECK(util::formatDuration(3723000) == "1:02:03");
    uint8_t d[] = {0xfb, 0xff, 0x00, 0x10};
    CHECK(util::base64Encode(d, 4, true, false) == "-_8AEA");
    std::vector<uint8_t> back;
    CHECK(util::base64Decode("-_8AEA", back) && back.size() == 4 && back[0] == 0xfb && back[3] == 0x10);
    CHECK(util::base64Decode("+/8AEA==", back) && back.size() == 4);
    std::string s = "h\xC3\xA9llo";
    CHECK(util::utf8Next(s, 1) == 3);
    CHECK(util::utf8Prev(s, 3) == 1);
    CHECK(util::containsCI("Hello World", "WORLD"));
}

static void testBreaks()
{
    // Odd spaces become plain spaces; invisible characters go.
    CHECK(lyrics::normalizeText("Alpha\xC2\xA0" "beta\xE2\x80\x85" "gamma") == "Alpha beta gamma");
    CHECK(lyrics::normalizeText("\xEF\xBB\xBF" "Del\xE2\x80\x8B" "ta\r") == "Delta");
    CHECK(lyrics::normalizeText("Caf\xC3\xA9") == "Caf\xC3\xA9");

    std::vector<lyrics::Line> lines;
    CHECK(lyrics::parseLrc("[00:06.00]<00:06.00>Alpha <00:07.00>beta <00:08.00>\n"
                           "[00:09.00]<00:09.00>Gamma <00:10.00>\n"
                           "[00:20.00]<00:20.00>Delta <00:21.00>\n"
                           "[00:22.00]\n"
                           "[00:30.00]<00:30.00>Echo <00:31.00>\n", lines));
    lyrics::buildWordTimings(lines, 40000);
    lyrics::Break b;
    CHECK(lyrics::findBreak(lines, 1000, b) && b.after == -1 && b.startMs == 0 && b.endMs == 6000);  // intro
    CHECK(!lyrics::findBreak(lines, 6500, b));                    // singing
    CHECK(!lyrics::findBreak(lines, 8500, b));                    // short pause: no dots
    CHECK(lyrics::findBreak(lines, 12000, b) && b.after == 1 && b.startMs == 10000 && b.endMs == 20000);
    CHECK(!lyrics::findBreak(lines, 9500, b));                    // still singing Gamma
    CHECK(lyrics::findBreak(lines, 25000, b) && b.after == 3 && b.startMs == 22000 && b.endMs == 30000);  // blank line
    CHECK(!lyrics::findBreak(lines, 35000, b));                   // after the last line: no dots
    // Estimated word timings get slack before the dots start.
    CHECK(lyrics::parseLrc("[00:01.00]Foxtrot golf\n[00:20.00]Hotel\n", lines));
    lyrics::buildWordTimings(lines, 30000);
    CHECK(lyrics::findBreak(lines, 10000, b) && b.after == 0 && b.startMs == lines[0].words.back().endMs + 400);
}

static void testLrc()
{
    // Synthetic LRC (placeholder text) covering the syntax variants we accept.
    std::string lrc =
        "[ar:Test]\n[offset:+500]\n"
        "[00:01.00]line one\r\n"
        "[00:05.5][00:20.250]repeated line\n"
        "[00:10:40]colon fraction\n"
        "[01:02]no fraction\n"
        "[xx:yy]bogus\n";
    std::vector<lyrics::Line> lines;
    CHECK(lyrics::parseLrc(lrc, lines));
    CHECK(lines.size() == 5);
    CHECK(lines[0].timeMs == 500 && lines[0].text == "line one");
    CHECK(lines[1].timeMs == 5000 && lines[1].text == "repeated line");
    CHECK(lines[2].timeMs == 9900);
    CHECK(lines[3].timeMs == 19750);
    CHECK(lines[4].timeMs == 61500);

    lyrics::Lyrics l;
    l.status = lyrics::Status::Synced;
    l.lines = lines;
    CHECK(l.lineAt(0) == -1);
    CHECK(l.lineAt(500) == 0);
    CHECK(l.lineAt(9000) == 1);
    CHECK(l.lineAt(100000) == 4);

    auto plain = lyrics::parsePlain("\nfirst\n\nsecond\n\n");
    CHECK(plain.size() == 3 && plain[0].text == "first" && plain[2].text == "second");
    CHECK(lyrics::simplifyTitle("Song - Remastered 2011") == "Song");
    CHECK(lyrics::simplifyTitle("Song (feat. Someone)") == "Song");

    // Word timings: real ones from enhanced LRC (made-up test words, not song lyrics).
    std::vector<lyrics::Line> w;
    CHECK(lyrics::parseLrc("[00:10.00]<00:10.00>Alpha <00:10.50>beta <00:11.20>gamma <00:12.00>\n"
                           "[00:13.00]<00:13.00>Syl<00:13.30>la<00:13.60>ble <00:14.00>end\n"
                           "[00:20.00][00:40.00]<00:20.00>Echo <00:20.40>echo\n"
                           "[00:50.00]plain words here\n", w));
    CHECK(w.size() == 5);
    CHECK(w[0].text == "Alpha beta gamma" && w[0].wordTimed && w[0].words.size() == 3);
    CHECK(w[0].words[1].text == "beta" && w[0].words[1].startMs == 10500 && w[0].words[1].endMs == 11200);
    CHECK(w[0].words[2].endMs == 12000);
    CHECK(w[1].text == "Syllable end" && w[1].words.size() == 2);   // syllables joined into one word
    CHECK(w[1].words[0].text == "Syllable" && w[1].words[0].startMs == 13000 && w[1].words[0].endMs == 14000);
    CHECK(w[2].words[0].startMs == 20000 && w[3].timeMs == 40000 && w[3].words[0].startMs == 40000 &&
          w[3].words[1].startMs == 40400);                          // repeated line shifts its words
    CHECK(!w[4].wordTimed && w[4].words.empty());
    bool mostlyReal = lyrics::buildWordTimings(w, 60000);
    CHECK(mostlyReal);
    CHECK(w[3].words[1].endMs > w[3].words[1].startMs);             // last word without end tag gets one
    // Estimated words: in order, start with the line, end before the next line.
    const auto& est = w[4].words;
    CHECK(est.size() == 3 && est[0].text == "plain" && est[0].startMs == 50000);
    bool ordered = true;
    for (size_t i = 0; i < est.size(); i++) {
        if (est[i].endMs <= est[i].startMs) ordered = false;
        if (i && est[i].startMs != est[i - 1].endMs) ordered = false;
    }
    CHECK(ordered && est.back().endMs <= 60000);
    CHECK(est[2].endMs - est[2].startMs > est[0].endMs - est[0].startMs);   // the last word is held
    // A line followed closely by the next is sung right up to it, the last word held,
    // and words with more syllables take longer.
    std::vector<lyrics::Line> hold;
    CHECK(lyrics::parseLrc("[00:10.00]Tango wonderful oh\n[00:16.00]Uniform\n", hold));
    lyrics::buildWordTimings(hold, 30000);
    const auto& hw = hold[0].words;
    CHECK(hw.size() == 3 && hw[2].endMs == 16000 - 250 && hw[2].endMs - hw[2].startMs > 2000);
    CHECK(hw[1].endMs - hw[1].startMs > hw[0].endMs - hw[0].startMs);       // won-der-ful vs tan-go
    // A short line before a long instrumental break isn't stretched across the break.
    std::vector<lyrics::Line> gap;
    CHECK(lyrics::parseLrc("[00:01.00]short line\n[00:30.00]next\n", gap));
    CHECK(!lyrics::buildWordTimings(gap, 40000));
    CHECK(gap[0].words.back().endMs - 1000 < 3000);
    // Tags in text that aren't timestamps stay as text.
    std::vector<lyrics::Line> lt;
    CHECK(lyrics::parseLrc("[00:01.00]a <b> c\n[00:02.00]d\n", lt) && lt[0].text == "a <b> c" && !lt[0].wordTimed);
}

static void testParsing()
{
    // 2026 playlist schema: "items" replaces "tracks"; entries use "item".
    const char* pl =
        "{\"id\":\"p1\",\"uri\":\"spotify:playlist:p1\",\"name\":\"Mix\",\"owner\":{\"id\":\"u\",\"display_name\":\"U\"},"
        "\"images\":[{\"url\":\"L\",\"width\":640},{\"url\":\"M\",\"width\":300},{\"url\":\"S\",\"width\":60}],"
        "\"items\":{\"total\":42}}";
    util::Json j(util::jparse(pl));
    spotify::Playlist p;
    CHECK(spotify::parsePlaylist(j.get(), p));
    CHECK(p.totalTracks == 42 && p.ownerName == "U");
    CHECK(p.images.large == "L" && p.images.medium == "M" && p.images.small == "M");

    const char* legacy = "{\"id\":\"p2\",\"name\":\"Old\",\"tracks\":{\"total\":7},\"images\":[{\"url\":\"X\",\"width\":null}]}";
    util::Json j2(util::jparse(legacy));
    CHECK(spotify::parsePlaylist(j2.get(), p) && p.totalTracks == 7 && p.images.small == "X");

    const char* pb =
        "{\"device\":{\"id\":\"d\",\"name\":\"Phone\",\"type\":\"Smartphone\",\"is_active\":true,\"volume_percent\":55,"
        "\"supports_volume\":false},\"shuffle_state\":true,\"repeat_state\":\"context\",\"progress_ms\":1000,"
        "\"is_playing\":true,\"currently_playing_type\":\"track\",\"actions\":{\"disallows\":{\"seeking\":true}},"
        "\"item\":{\"id\":\"t\",\"uri\":\"spotify:track:t\",\"name\":\"Song\",\"duration_ms\":200000,"
        "\"artists\":[{\"id\":\"a1\",\"name\":\"A\"},{\"id\":\"a2\",\"name\":\"B\"}],"
        "\"album\":{\"id\":\"al\",\"name\":\"Album\",\"images\":[{\"url\":\"big\",\"width\":640}]}}}";
    util::Json j3(util::jparse(pb));
    spotify::PlaybackState s;
    CHECK(spotify::parsePlayback(j3.get(), s, 1000));
    CHECK(s.hasPlayback && s.isPlaying && s.shuffle && s.repeat == "context");
    CHECK(s.device.volume == 55 && !s.device.supportsVolume);
    CHECK(!s.canSeek && s.canPause);
    CHECK(s.track.artistLine() == "A, B" && s.track.albumName == "Album");
    CHECK(s.progressNow(3000) == 3000);
    CHECK(s.progressNow(999999) == 200000);

    spotify::PlaybackState none;
    CHECK(spotify::parsePlayback(nullptr, none, 5) && !none.hasPlayback);
}

static void testCrypto()
{
    uint8_t key[32], nonce[12];
    CHECK(crypto::randomBytes(key, 32) && crypto::randomBytes(nonce, 12));
    std::vector<uint8_t> ct;
    CHECK(crypto::gcmEncrypt(key, nonce, "aad", "secret payload", ct));
    std::string pt;
    CHECK(crypto::gcmDecrypt(key, nonce, "aad", ct.data(), ct.size(), pt) && pt == "secret payload");
    ct[0] ^= 1;
    CHECK(!crypto::gcmDecrypt(key, nonce, "aad", ct.data(), ct.size(), pt));

    uint8_t h[32];
    crypto::sha256((const uint8_t*)"abc", 3, h);
    CHECK(util::hex(h, 4) == "ba7816bf");
}

static void testAccountStore()
{
    auto& a = spotify::Auth::get();
    std::string err;
    CHECK(!a.importJson("{\"client_id\":\"abc\"}", err));
    CHECK(a.importJson("{\"client_id\":\"0123456789abcdef0123456789abcdef\",\"refresh_token\":\"AQD-test\","
                       "\"display_name\":\"Tester\"}", err));
    CHECK(a.state() == spotify::AuthState::Ready);
    std::string raw;
    CHECK(util::readFile(paths::account(), raw));
    CHECK(raw.find("AQD-test") == std::string::npos);   // never stored in plaintext
    CHECK(raw.compare(0, 4, "S3DA") == 0);
    a.signOut();
    CHECK(a.state() == spotify::AuthState::SignedOut && !util::fileExists(paths::account()));
}

static void testLiveLyrics()
{
    // Reports status and line counts only.
    struct { const char* t; const char* a; const char* al; int ms; } cases[] = {
        {"Bohemian Rhapsody", "Queen", "A Night at the Opera", 354000},
        {"Blinding Lights", "The Weeknd", "After Hours", 200000},
        {"Clair de Lune", "Claude Debussy", "", 300000},
        {"zzqx nonexistent song", "Nobody Atall", "", 123000},
    };
    for (auto& c : cases) {
        lyrics::Query q{"", c.t, c.a, c.al, c.ms};
        uint64_t t0 = util::nowMs();
        lyrics::Lyrics l = lyrics::fetch(q);
        printf("  lrclib %-24s status=%d lines=%zu src=%s (%llums)\n", c.t, (int)l.status, l.lines.size(),
               l.source.c_str(), (unsigned long long)(util::nowMs() - t0));
    }
}

static void testLiveSpotifyUnauth()
{
    // Without credentials the API layer must fail cleanly as SignedOut.
    spotify::PlaybackState s;
    spotify::ApiError e;
    CHECK(!spotify::api::playback(s, e) && e.kind == spotify::ErrKind::SignedOut);
    // And Spotify itself must reject an invalid token with 401 (reachability).
    net::HttpRequest r;
    r.url = "https://api.spotify.com/v1/me";
    r.headers.push_back("Authorization: Bearer invalid");
    auto resp = net::threadClient().perform(r);
    printf("  api.spotify.com /v1/me with bogus token -> HTTP %d\n", resp.status);
    CHECK(resp.status == 401);
    net::HttpRequest t;
    t.method = "POST";
    t.url = "https://accounts.spotify.com/api/token";
    t.headers.push_back("Content-Type: application/x-www-form-urlencoded");
    t.body = "grant_type=refresh_token&refresh_token=bogus&client_id=00000000000000000000000000000000";
    auto tr = net::threadClient().perform(t);
    util::Json tj(util::jparse(tr.body));
    printf("  accounts.spotify.com token refresh with bogus creds -> HTTP %d error=%s\n", tr.status,
           util::jstr(tj.get(), "error").c_str());
    CHECK(tr.status == 400);
}

// ---- phone sign-in ------------------------------------------------------------------
// Minimal HTTP client for the LAN receiver test.
static std::string rawGet(uint16_t port, const std::string& target, bool sendNothing = false)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr*)&a, sizeof a) != 0) { close(fd); return "CONNECT_FAIL"; }
    if (!sendNothing) {
        std::string req = "GET " + target + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
        (void)!send(fd, req.data(), req.size(), 0);
    }
    std::string out;
    char buf[1024];
    ssize_t n;
    while ((n = recv(fd, buf, sizeof buf, 0)) > 0) out.append(buf, (size_t)n);
    close(fd);
    return out;
}

static void testLanReceiver()
{
    using namespace spotify;
    phone::Session s;
    CHECK(phone::begin("https://example.github.io/s3ds/", "", s));
    auth::LanReceiver lan;
    std::string host;
    CHECK(lan.start(htonl(INADDR_LOOPBACK), host));
    CHECK(host.size() == 12 && host.compare(0, 8, "7f000001") == 0);
    CHECK(strtol(host.substr(8).c_str(), nullptr, 16) == lan.port());
    s.lanHost = host;
    CHECK(phone::startUrl(s).find("&h=" + host) != std::string::npos);

    std::string cidOk = "0123456789abcdef0123456789abcdef", code = "AQ" + std::string(300, 'x');
    auto validate = [&](const std::string& r, std::string& err) {
        std::string cid, c;
        return phone::parseReply(r, s, cid, c, err);
    };
    // Runs one request in a thread while "the UI" polls, like the 3DS frame loop.
    auto roundTrip = [&](const std::string& target, bool idle, std::string& reply) {
        std::string resp;
        std::thread t([&] { resp = rawGet(lan.port(), target, idle); });
        bool got = false;
        for (int i = 0; i < 200 && !got; i++) {
            got = lan.poll(validate, reply);
            usleep(5000);
            if (!got && !resp.empty()) break;
        }
        t.join();
        return std::make_pair(got, resp);
    };
    std::string reply;
    auto r = roundTrip("/", false, reply);   // no landing set yet
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 404") == 0);
    lan.setLanding(phone::startUrl(s));
    r = roundTrip("/", false, reply);         // typed into a browser
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 302") == 0 &&
          r.second.find("\r\nLocation: " + phone::startUrl(s) + "\r\n") != std::string::npos);
    r = roundTrip("/favicon.ico", false, reply);
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 404") == 0);
    r = roundTrip("/", true, reply);   // idle "preconnect" socket: closed without an answer
    CHECK(!r.first && r.second.empty());
    r = roundTrip("/c?s=wrongstatewrongstate&id=" + cidOk + "&code=" + code, false, reply);
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 400") == 0 && r.second.find("different sign-in") != std::string::npos);
    r = roundTrip("/c?s=" + s.state + "&id=" + cidOk + "&code=<script>", false, reply);
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 400") == 0 && r.second.find("<script>") == std::string::npos);
    r = roundTrip("/c?s=" + s.state + "&id=" + cidOk + "&code=" + code, false, reply);
    CHECK(r.first && r.second.compare(0, 12, "HTTP/1.1 200") == 0 && r.second.find("Sent to your 3DS") != std::string::npos);
    CHECK(reply == "S3DSP1;" + s.state + ";" + cidOk + ";" + code);
    CHECK(r.second.find("</html>") != std::string::npos);   // whole page arrived before the close
    // The browser repeats the request (e.g. after a dropped connection) once the 3DS has
    // already taken the login and wiped the session: same "Sent" page, not re-run.
    std::string accepted = "/c?s=" + s.state + "&id=" + cidOk + "&code=" + code;
    s.wipe();
    reply.clear();
    r = roundTrip(accepted, false, reply);
    CHECK(!r.first && reply.empty() && r.second.compare(0, 12, "HTTP/1.1 200") == 0 &&
          r.second.find("Sent to your 3DS") != std::string::npos);
    r = roundTrip("/c?s=otherstateotherstate&id=" + cidOk + "&code=" + code, false, reply);
    CHECK(!r.first && r.second.compare(0, 12, "HTTP/1.1 400") == 0);
    lan.stop();
    CHECK(!lan.listening() && rawGet(lan.port() ? lan.port() : 47850, "/") == "CONNECT_FAIL");
    // No address (e.g. no Wi-Fi): not started.
    CHECK(!lan.start(0, host));
}

static void testPhoneLogin()
{
    using namespace spotify;
    phone::Session s;
    CHECK(phone::begin("https://example.github.io/s3ds/", "", s));
    CHECK(s.verifier.size() == 64 && s.state.size() == 22 && s.challenge.size() == 43);
    uint8_t h[32];
    crypto::sha256((const uint8_t*)s.verifier.data(), s.verifier.size(), h);
    CHECK(util::base64Encode(h, 32, true, false) == s.challenge);   // S256
    std::string url = phone::startUrl(s);
    CHECK(url == "https://example.github.io/s3ds/#v=1&c=" + s.challenge + "&s=" + s.state);
    CHECK(url.find(s.verifier) == std::string::npos);                // verifier never leaves the console

    phone::Session k;
    phone::begin("https://example.github.io/s3ds/", "0123456789abcdef0123456789ABCDEF", k);
    CHECK(phone::startUrl(k).find("&id=0123456789abcdef0123456789ABCDEF") != std::string::npos);
    phone::Session bad;
    phone::begin("https://x/", "not-a-client-id", bad);
    CHECK(bad.clientId.empty());

    std::string cid, code, err;
    std::string cidOk = "0123456789abcdef0123456789abcdef", codeOk = std::string(240, 'A') + "-_x";
    CHECK(phone::isReply("S3DSP1;a;b;c") && !phone::isReply("S3DS1;1.2.3.4:5;x;y"));
    CHECK(phone::parseReply("S3DSP1;" + s.state + ";" + cidOk + ";" + codeOk, s, cid, code, err) && cid == cidOk &&
          code == codeOk);
    CHECK(!phone::parseReply("S3DSP1;wrongstatewrongstate1;" + cidOk + ";" + codeOk, s, cid, code, err));
    CHECK(!phone::parseReply("S3DSP1;" + s.state + ";nothex;" + codeOk, s, cid, code, err));
    CHECK(!phone::parseReply("S3DSP1;" + s.state + ";" + cidOk + ";bad code with spaces", s, cid, code, err));
    CHECK(!phone::parseReply("S3DSP1;" + s.state + ";" + cidOk, s, cid, code, err));
    CHECK(!phone::parseReply("S3DSP1;" + k.state + ";" + cidOk + ";" + codeOk, k, cid, code, err));   // id mismatch
    phone::Session none;
    CHECK(!phone::parseReply("S3DSP1;" + s.state + ";" + cidOk + ";" + codeOk, none, cid, code, err));
    s.wipe();
    CHECK(!s.active() && s.verifier.empty());
}

// End-to-end driver used by tests/phone_e2e.js:
//   prints the start URL, then reads commands ("lan", "exchange") from stdin.
static int phoneE2E(const std::string& pageUrl, bool live)
{
    spotify::phone::Session s;
    if (!spotify::phone::begin(pageUrl, "", s)) return 1;
    // Listen like the 3DS does, on loopback; the page opens it after the Spotify login.
    auth::LanReceiver lan;
    std::string lanHost;
    if (lan.start(htonl(INADDR_LOOPBACK), lanHost)) s.lanHost = lanHost;
    lan.setLanding(spotify::phone::startUrl(s));
    std::mutex lanMu;
    std::string lanResult = "LAN NONE", lanCid, lanCode;
    std::atomic<bool> lanQuit{false};
    std::thread lanThread([&] {
        while (!lanQuit) {
            std::string reply, lastErr;
            bool got = lan.poll(
                [&](const std::string& r, std::string& err) {
                    std::string cid, code;
                    bool ok = spotify::phone::parseReply(r, s, cid, code, err);
                    std::lock_guard<std::mutex> g(lanMu);
                    lanResult = ok ? "LAN OK cid=" + cid + " codelen=" + std::to_string(code.size())
                                   : "LAN REJECTED err=" + err;
                    if (ok) { lanCid = cid; lanCode = code; }
                    return ok;
                },
                reply);
            (void)got;
            usleep(10000);
        }
    });
    printf("START %s\n", spotify::phone::startUrl(s).c_str());
    printf("STATE %s\n", s.state.c_str());
    fflush(stdout);
    std::string line, lastCid, lastCode;
    while (std::getline(std::cin, line)) {
        if (line == "lan") {   // what the LAN receiver got since the last "lan" command
            std::lock_guard<std::mutex> g(lanMu);
            printf("%s\n", lanResult.c_str());
            lanResult = "LAN NONE";
            fflush(stdout);
            continue;
        }
        if (line == "exchange") {
            // A made-up code must be refused by Spotify with a friendly message.
            std::string err;
            {
                std::lock_guard<std::mutex> g(lanMu);
                if (lastCode.empty()) { lastCid = lanCid; lastCode = lanCode; }
            }
            bool done = live && !lastCode.empty() && spotify::phone::complete(s, lastCid, lastCode, err);
            printf("EXCHANGE %s err=%s\n", done ? "UNEXPECTED_SUCCESS" : "refused", err.c_str());
            fflush(stdout);
            continue;
        }
    }
    lanQuit = true;
    lanThread.join();
    return 0;
}

int main(int argc, char** argv)
{
    if (argc > 2 && strcmp(argv[1], "--phone-e2e") == 0) {
        paths::ensureDirs();
        net::httpGlobalInit();
        return phoneE2E(argv[2], argc > 3 && strcmp(argv[3], "--live") == 0);
    }
    bool live = argc > 1 && strcmp(argv[1], "--live") == 0;
    paths::ensureDirs();
    net::httpGlobalInit();
    testUtil();
    testLrc();
    testBreaks();
    testParsing();
    testCrypto();
    testAccountStore();
    testPhoneLogin();
    testLanReceiver();
    if (live) {
        testLiveSpotifyUnauth();
        testLiveLyrics();
    }
    net::releaseThreadClient();
    printf("host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
