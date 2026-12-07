// Waveline - synchronized lyrics from LRCLIB
#include "lyrics/lrclib.h"

#include "core/paths.h"
#include "core/util.h"
#include "networking/http.h"

#include <json-c/json.h>

#include <algorithm>
#include <cstdlib>
#include <dirent.h>

namespace lyrics {

namespace {

const char kBase[] = "https://lrclib.net/api";

std::string cacheFile(const std::string& trackId)
{
    std::string safe;
    for (char c : trackId)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) safe += c;
    if (safe.empty()) return "";
    return paths::lyricsDir() + "/" + safe + ".json";
}

bool parseTimestamp(const std::string& tag, int& ms)
{
    // mm:ss, mm:ss.x, mm:ss.xx, mm:ss.xxx, mm:ss:xx
    size_t colon = tag.find(':');
    if (colon == std::string::npos || colon == 0) return false;
    for (size_t i = 0; i < colon; i++)
        if (tag[i] < '0' || tag[i] > '9') return false;
    int minutes = atoi(tag.substr(0, colon).c_str());
    std::string rest = tag.substr(colon + 1);
    size_t sep = rest.find_first_of(".:");
    std::string secPart = rest.substr(0, sep);
    if (secPart.empty() || secPart.size() > 2) return false;
    for (char c : secPart)
        if (c < '0' || c > '9') return false;
    int seconds = atoi(secPart.c_str());
    int frac = 0;
    if (sep != std::string::npos) {
        std::string f = rest.substr(sep + 1);
        if (f.empty() || f.size() > 3) return false;
        for (char c : f)
            if (c < '0' || c > '9') return false;
        frac = atoi(f.c_str());
        if (f.size() == 1) frac *= 100;
        else if (f.size() == 2) frac *= 10;
    }
    if (seconds >= 60) return false;
    ms = (minutes * 60 + seconds) * 1000 + frac;
    return true;
}

// Score an LRCLIB record against the track (lower is better, <0 rejects).
int score(json_object* rec, const Query& q, bool preferSynced)
{
    double dur = util::jdouble(rec, "duration", 0);
    int diff = q.durationMs > 0 && dur > 0 ? std::abs((int)(dur * 1000) - q.durationMs) : 0;
    if (q.durationMs > 0 && dur > 0 && diff > 4000) return -1;
    bool hasSynced = !util::jstr(rec, "syncedLyrics").empty();
    bool hasPlain = !util::jstr(rec, "plainLyrics").empty();
    bool instrumental = util::jbool(rec, "instrumental");
    if (!hasSynced && !hasPlain && !instrumental) return -1;
    int s = diff / 100;  // 1 point per 100 ms
    if (preferSynced && !hasSynced) s += 50;
    if (!util::containsCI(util::jstr(rec, "artistName"), q.artist.substr(0, q.artist.find(',')))) s += 30;
    if (!util::containsCI(util::jstr(rec, "trackName"), simplifyTitle(q.title))) s += 20;
    return s;
}

Lyrics fromRecord(json_object* rec, const Query& q, bool preferSynced)
{
    Lyrics l;
    l.trackId = q.trackId;
    l.source = util::printf("LRCLIB #%lld", (long long)util::jint(rec, "id"));
    std::string synced = util::jstr(rec, "syncedLyrics");
    std::string plain = util::jstr(rec, "plainLyrics");
    if (util::jbool(rec, "instrumental") && synced.empty() && plain.empty()) {
        l.status = Status::Instrumental;
        return l;
    }
    if ((preferSynced || plain.empty()) && !synced.empty() && parseLrc(synced, l.lines)) {
        l.status = Status::Synced;
        return l;
    }
    l.lines = parsePlain(plain.empty() ? synced : plain);
    if (!plain.empty() || !l.lines.empty()) {
        // If we fell back to synced text without timestamps, strip tags.
        l.status = l.lines.empty() ? Status::NotFound : Status::Plain;
        return l;
    }
    l.status = Status::NotFound;
    return l;
}

bool httpGetJson(const std::string& url, util::Json& out, int& status, std::string& err)
{
    net::HttpRequest req;
    req.url = url;
    req.timeoutMs = 12000;
    req.maxBytes = 2u << 20;
    req.headers.push_back("Accept: application/json");
    // LRCLIB asks clients to identify themselves.
    req.headers.push_back("Lrclib-Client: Waveline v1.0.0");
    net::HttpResponse r = net::threadClient().perform(req);
    status = r.status;
    if (r.error != net::NetError::None) { err = net::netErrorText(r.error); return false; }
    out.reset(util::jparse(r.body));
    return true;
}

void storeCache(const Query& q, json_object* rec)
{
    std::string f = cacheFile(q.trackId);
    if (f.empty() || !rec) return;
    util::writeFileAtomic(f, json_object_to_json_string_ext(rec, JSON_C_TO_STRING_PLAIN));
}

} // namespace

int Lyrics::lineAt(int positionMs) const
{
    if (status != Status::Synced || lines.empty()) return -1;
    // Binary search for the last line with time <= position.
    int lo = 0, hi = (int)lines.size() - 1, ans = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (lines[mid].timeMs <= positionMs) { ans = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return ans;
}

bool parseLrc(const std::string& lrc, std::vector<Line>& out)
{
    out.clear();
    int offsetMs = 0;
    for (std::string raw : util::split(lrc, '\n')) {
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        std::vector<int> stamps;
        size_t pos = 0;
        while (pos < raw.size() && raw[pos] == '[') {
            size_t close = raw.find(']', pos);
            if (close == std::string::npos) break;
            std::string tag = raw.substr(pos + 1, close - pos - 1);
            int ms;
            if (parseTimestamp(tag, ms)) {
                stamps.push_back(ms);
            } else if (util::startsWith(util::toLower(tag), "offset:")) {
                offsetMs = atoi(tag.c_str() + 7);
            }
            pos = close + 1;
        }
        if (stamps.empty()) continue;
        std::string text = util::trim(raw.substr(pos));
        for (int ms : stamps) {
            // LRC convention: positive offset shifts lyrics earlier.
            int t = ms - offsetMs;
            out.push_back(Line{t < 0 ? 0 : t, text});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.timeMs < b.timeMs; });
    // Need at least two distinct timestamps to call it synchronized.
    return out.size() >= 2 && out.front().timeMs != out.back().timeMs;
}

std::vector<Line> parsePlain(const std::string& text)
{
    std::vector<Line> out;
    for (std::string raw : util::split(text, '\n')) {
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        // Drop LRC tags if any slipped through.
        while (!raw.empty() && raw[0] == '[') {
            size_t c = raw.find(']');
            if (c == std::string::npos) break;
            raw = raw.substr(c + 1);
        }
        out.push_back(Line{-1, util::trim(raw)});
    }
    while (!out.empty() && out.back().text.empty()) out.pop_back();
    while (!out.empty() && out.front().text.empty()) out.erase(out.begin());
    return out;
}

std::string simplifyTitle(const std::string& title)
{
    std::string t = title;
    const char* cutters[] = {" - ", " (feat", " (with", " [feat", " (Remaster", " (Live", " - Remaster"};
    for (const char* c : cutters) {
        auto p = util::toLower(t).find(util::toLower(c));
        if (p != std::string::npos && p > 0) t = t.substr(0, p);
    }
    return util::trim(t);
}

Lyrics fetch(const Query& q, bool preferSynced)
{
    Lyrics none;
    none.trackId = q.trackId;
    if (q.title.empty()) { none.status = Status::NotFound; return none; }

    // 1) SD cache
    std::string cf = cacheFile(q.trackId);
    std::string cached;
    if (!cf.empty() && util::readFile(cf, cached, 1u << 20)) {
        util::Json j(util::jparse(cached));
        if (j) {
            if (util::jbool(j.get(), "notFound")) { none.status = Status::NotFound; return none; }
            Lyrics l = fromRecord(j.get(), q, preferSynced);
            if (l.status != Status::NotFound) return l;
        }
    }

    std::string primaryArtist = q.artist.substr(0, q.artist.find(','));
    std::string err;
    int status = 0;

    // 2) Exact signature match
    {
        std::string url = std::string(kBase) + "/get?track_name=" + util::urlEncode(q.title) +
                          "&artist_name=" + util::urlEncode(primaryArtist) +
                          "&album_name=" + util::urlEncode(q.album) +
                          util::printf("&duration=%d", (q.durationMs + 500) / 1000);
        util::Json j;
        if (!httpGetJson(url, j, status, err)) {
            none.status = Status::Error;
            none.error = err;
            return none;
        }
        if (status == 200 && j && score(j.get(), q, preferSynced) >= 0) {
            Lyrics l = fromRecord(j.get(), q, preferSynced);
            if (l.status == Status::Synced || l.status == Status::Instrumental || !preferSynced) {
                storeCache(q, j.get());
                return l;
            }
        }
    }

    // 3) Fuzzy search, pick the best-scoring candidate
    std::string titles[2] = {q.title, simplifyTitle(q.title)};
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1 && titles[1] == titles[0]) break;
        std::string url = std::string(kBase) + "/search?track_name=" + util::urlEncode(titles[pass]) +
                          "&artist_name=" + util::urlEncode(primaryArtist);
        util::Json j;
        if (!httpGetJson(url, j, status, err)) {
            none.status = Status::Error;
            none.error = err;
            return none;
        }
        if (status != 200) continue;
        json_object* best = nullptr;
        int bestScore = 1 << 30;
        for (size_t i = 0; i < util::jlen(j.get()); i++) {
            json_object* rec = util::jat(j.get(), i);
            int s = score(rec, q, preferSynced);
            if (s >= 0 && s < bestScore) { bestScore = s; best = rec; }
        }
        if (best) {
            storeCache(q, best);
            return fromRecord(best, q, preferSynced);
        }
    }

    if (!cf.empty()) util::writeFileAtomic(cf, std::string("{\"notFound\":true}"));
    none.status = Status::NotFound;
    return none;
}

void clearCache()
{
    DIR* d = opendir(paths::lyricsDir().c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") names.push_back(n);
    }
    closedir(d);
    for (auto& n : names) util::removeFile(paths::lyricsDir() + "/" + n);
}

} // namespace lyrics
