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
#include "auth/qrdecode.h"

extern "C" {
#include "qrcodegen.h"
#include "quirc.h"
}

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

static void testHandoff()
{
    uint8_t key[32];
    crypto::randomBytes(key, 32);
    std::string sid = "AbCdEfGhIjKlMnOpQrStUv";
    std::string qr = "S3DS1;192.168.1.20:41234;" + sid + ";" + util::base64Encode(key, 32, true, false);
    std::string url, gotSid;
    uint8_t gotKey[32];
    CHECK(spotify::Auth::parseHandoffQr(qr, url, gotSid, gotKey));
    CHECK(url == "http://192.168.1.20:41234/handoff/" + sid);
    CHECK(memcmp(key, gotKey, 32) == 0);
    CHECK(!spotify::Auth::parseHandoffQr("S3DS1;evil.example.com:80;" + sid + ";AAAA", url, gotSid, gotKey));
    CHECK(!spotify::Auth::parseHandoffQr("hello", url, gotSid, gotKey));

    // Build a body exactly like the Windows utility does and decrypt it.
    uint8_t nonce[12];
    crypto::randomBytes(nonce, 12);
    std::vector<uint8_t> ct;
    std::string plain = "{\"client_id\":\"abc\",\"refresh_token\":\"rt\"}";
    crypto::gcmEncrypt(key, nonce, "S3DS-handoff-v1|" + sid, plain, ct);
    std::string body = "{\"v\":1,\"nonce\":\"" + util::base64Encode(nonce, 12) + "\",\"data\":\"" +
                       util::base64Encode(ct.data(), ct.size()) + "\"}";
    std::string out;
    CHECK(spotify::Auth::decryptHandoff(body, sid, key, out) && out == plain);
    CHECK(!spotify::Auth::decryptHandoff(body, "WrongSessionIdWrongSess", key, out));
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

// Cross-implementation check: fetch a handoff served by the Windows setup tool
// (Waveline-Setup.exe --handoff-test) and decrypt it with the 3DS code path.
static int handoffClient(const std::string& qr)
{
    std::string url, sid, plain;
    uint8_t key[32];
    if (!spotify::Auth::parseHandoffQr(qr, url, sid, key)) { printf("handoff: bad QR\n"); return 1; }
    net::HttpRequest req;
    req.url = url;
    req.timeoutMs = 10000;
    auto resp = net::threadClient().perform(req);
    bool ok = resp.status == 200 && spotify::Auth::decryptHandoff(resp.body, sid, key, plain);
    util::Json j(util::jparse(plain));
    bool fields = j && util::jstr(j.get(), "refresh_token") == "AQD-handoff-test-token" &&
                  util::jstr(j.get(), "client_id") == "0123456789abcdef0123456789abcdef";
    auto again = net::threadClient().perform(req);
    printf("handoff: first GET HTTP %d, decrypt %s, fields %s; second GET HTTP %d (expect 410 or 0=closed)\n", resp.status,
           ok ? "ok" : "FAILED", fields ? "ok" : "FAILED", again.status);
    // tampering: flip the key and confirm authentication fails
    key[0] ^= 1;
    std::string junk;
    bool tamper = !spotify::Auth::decryptHandoff(resp.body, sid, key, junk);
    printf("handoff: wrong key rejected: %s\n", tamper ? "yes" : "NO");
    net::releaseThreadClient();
    return ok && fields && (again.status == 410 || again.status == 0) && tamper ? 0 : 1;
}

// ---- phone sign-in ------------------------------------------------------------------
// Decodes like the 3DS scanner: auth::QrDecoder at half, then full resolution.
static bool decodeGray(const std::vector<uint8_t>& gray, int w, int h, std::string& out)
{
    auth::QrDecoder d;
    if (!d.init(w & ~1, h & ~1)) return false;
    std::vector<uint8_t> img;
    const uint8_t* p = gray.data();
    if ((w | h) & 1) {   // crop to even size like the camera's 640x480
        for (int y = 0; y < (h & ~1); y++) img.insert(img.end(), gray.begin() + y * w, gray.begin() + y * w + (w & ~1));
        p = img.data();
    }
    return d.decode(p, true, out) || d.decode(p, false, out);
}

// Renders text the way the 3DS does (qrcodegen, ECC M) and decodes it with quirc.
static bool roundTripQr(const std::string& text, int cell, std::string& out)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(text.c_str(), tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                              qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return false;
    int n = qrcodegen_getSize(qr), size = (n + 8) * cell;
    std::vector<uint8_t> img((size_t)size * size, 255);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int mx = x / cell - 4, my = y / cell - 4;
            if (mx >= 0 && my >= 0 && mx < n && my < n && qrcodegen_getModule(qr, mx, my)) img[(size_t)y * size + x] = 0;
        }
    return decodeGray(img, size, size, out);
}

// The 3DS decodes straight from the camera's RGB565 frames: check that path at both resolutions.
static void testRgb565Decode()
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    const char* text = "S3D21aWXYZ0123456789abcdefghijklmnopqrstuvwxyzABC";
    CHECK(qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_LOW, 1, 40, qrcodegen_Mask_AUTO, true));
    int n = qrcodegen_getSize(qr), cell = 7, W = 640, H = 480;
    int ox = (W - n * cell) / 2, oy = (H - n * cell) / 2;
    std::vector<uint16_t> px(W * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int mx = (x - ox) / cell, my = (y - oy) / cell;
            bool dark = x >= ox && y >= oy && mx < n && my < n && qrcodegen_getModule(qr, mx, my);
            // Dark modules: dim bluish; light: warm white (the camera's colour cast).
            px[y * W + x] = dark ? (uint16_t)((3 << 11) | (6 << 5) | 8) : (uint16_t)((30 << 11) | (58 << 5) | 25);
        }
    auth::QrDecoder d;
    CHECK(d.init(W, H));
    std::string out;
    CHECK(d.decodeRgb565(px.data(), true, out) && out == text);
    out.clear();
    CHECK(d.decodeRgb565(px.data(), false, out) && out == text);
    CHECK(d.stats().frames == 2 && d.stats().seen == 2 && d.stats().unreadable == 0);
}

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
    r = roundTrip("/", false, reply);         // typed into the phone's browser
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
    lan.stop();
    CHECK(!lan.listening() && rawGet(lan.port() ? lan.port() : 47850, "/") == "CONNECT_FAIL");
    // No address (e.g. no Wi-Fi): not started, and the QR code has no h=.
    CHECK(!lan.start(0, host));
}

static void testReplyAssembler()
{
    using namespace spotify;
    phone::Session s;
    CHECK(phone::begin("https://example.github.io/s3ds/", "", s));
    std::string code(330, 'A');
    for (size_t i = 0; i < code.size(); i++) code[i] = "AQBx-_9z"[i % 8];
    std::string reply = "S3DSP1;" + s.state + ";0123456789abcdef0123456789abcdef;" + code;
    // Split like the page does: n parts of near-equal size.
    int n = 5;
    size_t per = (reply.size() + n - 1) / n;
    std::vector<std::string> qrs;
    for (int i = 0; i < n; i++)
        qrs.push_back(std::string("S3D2") + char('0' + i + 1) + char('0' + n) + s.state.substr(0, 4) +
                      reply.substr(i * per, per));
    phone::ReplyAssembler as;
    std::string full, err;
    CHECK(phone::ReplyAssembler::isPart(qrs[0]) && !phone::ReplyAssembler::isPart(reply));
    // Out of order with repeats.
    int order[] = {2, 0, 2, 4, 0, 1};
    for (int k : order) CHECK(as.add(qrs[k], s, full, err) == phone::ReplyAssembler::Result::Progress);
    CHECK(as.have() == 4 && as.total() == 5);
    CHECK(as.add(qrs[3], s, full, err) == phone::ReplyAssembler::Result::Complete);
    CHECK(full == reply);
    std::string cid, c2;
    CHECK(phone::parseReply(full, s, cid, c2, err) && c2 == code);
    CHECK(as.total() == 0);
    // Wrong session tag.
    std::string bad = qrs[0];
    bad.replace(6, 4, s.state.substr(0, 4) == "zzzz" ? "yyyy" : "zzzz");
    CHECK(as.add(bad, s, full, err) == phone::ReplyAssembler::Result::Error && !err.empty());
    // Malformed.
    CHECK(as.add("S3D295" + s.state.substr(0, 4) + "x", s, full, err) == phone::ReplyAssembler::Result::Error);
    CHECK(as.add("S3D215", s, full, err) == phone::ReplyAssembler::Result::Error);
    CHECK(as.add("S3D21z" + s.state.substr(0, 4) + "x", s, full, err) == phone::ReplyAssembler::Result::Error);
    CHECK(as.add("S3D2a5" + s.state.substr(0, 4) + "x", s, full, err) == phone::ReplyAssembler::Result::Error);
    // Parts above 9 use base-36 digits.
    std::string big = reply + reply.substr(7) + reply.substr(7);   // just needs to be long
    phone::ReplyAssembler as2;
    int bn = 12;
    size_t bper = (big.size() + bn - 1) / bn;
    std::string bfull;
    for (int i = 0; i < bn; i++) {
        auto d = [](int v) { return char(v < 10 ? '0' + v : 'a' + v - 10); };
        as2.add(std::string("S3D2") + d(i + 1) + d(bn) + s.state.substr(0, 4) + big.substr(i * bper, bper), s, bfull, err);
    }
    CHECK(bfull == big);
    // Single-part split also works.
    CHECK(as.add("S3D211" + s.state.substr(0, 4) + reply, s, full, err) ==
          phone::ReplyAssembler::Result::Complete && full == reply);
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
    std::string decoded;
    CHECK(roundTripQr(url, 3, decoded) && decoded == url);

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

static std::vector<uint8_t> readPgm(const char* path, int& w, int& h)
{
    std::vector<uint8_t> px;
    FILE* f = fopen(path, "rb");
    if (!f) return px;
    int maxv = 0;
    if (fscanf(f, "P5 %d %d %d", &w, &h, &maxv) == 3 && maxv == 255) {
        fgetc(f);
        px.resize((size_t)w * h);
        if (fread(px.data(), 1, px.size(), f) != px.size()) px.clear();
    }
    fclose(f);
    return px;
}

// End-to-end driver used by tests/phone_e2e.js:
//   prints the start URL, then reads lines "decode <pgm>" from stdin, joins split replies and checks them.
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
    std::string lanResult = "LAN NONE";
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
    spotify::phone::ReplyAssembler parts;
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
            bool done = live && !lastCode.empty() && spotify::phone::complete(s, lastCid, lastCode, err);
            printf("EXCHANGE %s err=%s\n", done ? "UNEXPECTED_SUCCESS" : "refused", err.c_str());
            fflush(stdout);
            continue;
        }
        if (line.rfind("decode ", 0) != 0) continue;
        int w = 0, h = 0;
        auto px = readPgm(line.substr(7).c_str(), w, h);
        std::string text, cid, code, err;
        if (px.empty() || !decodeGray(px, w, h, text)) { printf("DECODE_FAIL\n"); fflush(stdout); continue; }
        if (spotify::phone::ReplyAssembler::isPart(text)) {
            std::string full;
            auto r = parts.add(text, s, full, err);
            if (r != spotify::phone::ReplyAssembler::Result::Complete) {
                printf("PART %s have=%d total=%d err=%s\n",
                       r == spotify::phone::ReplyAssembler::Result::Progress ? "OK" : "REJECTED", parts.have(),
                       parts.total(), err.c_str());
                fflush(stdout);
                continue;
            }
            text = full;
        }
        bool ok = spotify::phone::parseReply(text, s, cid, code, err);
        if (ok) { lastCid = cid; lastCode = code; }
        printf("REPLY %s cid=%s codelen=%zu err=%s\n", ok ? "OK" : "REJECTED", cid.c_str(), code.size(), err.c_str());
        fflush(stdout);
    }
    lanQuit = true;
    lanThread.join();
    return 0;
}

int main(int argc, char** argv)
{
    if (argc > 2 && strcmp(argv[1], "--handoff") == 0) return handoffClient(argv[2]);
    if (argc > 2 && strcmp(argv[1], "--decode") == 0) {   // decode one PGM with quirc (density experiments)
        int w = 0, h = 0;
        auto px = readPgm(argv[2], w, h);
        std::string text;
        if (px.empty() || !decodeGray(px, w, h, text)) { puts("DECODE_FAIL"); return 1; }
        puts(text.c_str());
        return 0;
    }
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
    testParsing();
    testCrypto();
    testHandoff();
    testAccountStore();
    testPhoneLogin();
    testReplyAssembler();
    testLanReceiver();
    testRgb565Decode();
    if (live) {
        testLiveSpotifyUnauth();
        testLiveLyrics();
    }
    net::releaseThreadClient();
    printf("host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
