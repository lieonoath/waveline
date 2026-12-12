// Waveline - synchronized lyrics from LRCLIB
#include "lyrics/lrclib.h"

#include "core/paths.h"
#include "core/util.h"
#include "networking/http.h"

#include <json-c/json.h>

#include <algorithm>
#include <cctype>
#include <cstring>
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
        l.wordSynced = buildWordTimings(l.lines, q.durationMs);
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
    req.headers.push_back("Lrclib-Client: Waveline v1.0.1");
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

namespace {
std::vector<std::string> splitWords(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) out.push_back(cur), cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

std::string joinWords(const std::vector<std::string>& w)
{
    std::string s;
    for (const auto& x : w) s += (s.empty() ? "" : " ") + x;
    return s;
}

// Enhanced LRC ("A2"): "<00:12.30>Hello <00:12.80>world <00:13.40>". Each tag starts a
// segment (usually a word, sometimes a syllable or phrase); a final tag marks the end.
// Returns false when the text has no word tags. `text` gets the clean line.
bool parseWordTags(const std::string& raw, std::string& text, std::vector<Word>& words)
{
    struct Seg { int ms; std::string text; };
    std::vector<Seg> segs;
    std::string lead;
    size_t pos = 0;
    bool any = false;
    while (pos < raw.size()) {
        size_t lt = raw.find('<', pos);
        std::string chunk = raw.substr(pos, lt == std::string::npos ? std::string::npos : lt - pos);
        if (segs.empty()) lead += chunk;
        else segs.back().text += chunk;
        if (lt == std::string::npos) break;
        size_t gt = raw.find('>', lt);
        int ms;
        if (gt != std::string::npos && parseTimestamp(raw.substr(lt + 1, gt - lt - 1), ms)) {
            segs.push_back(Seg{ms, ""});
            any = true;
            pos = gt + 1;
        } else {   // a literal '<'
            if (segs.empty()) lead += '<';
            else segs.back().text += '<';
            pos = lt + 1;
        }
    }
    if (!any) return false;
    // Rebuild the clean line; a segment that doesn't start with a space continues the
    // previous word (syllable timing), so join it to that word.
    std::vector<std::string> outWords;
    std::vector<int> wordStart, wordEnd;
    for (const auto& w : splitWords(lead)) outWords.push_back(w), wordStart.push_back(segs[0].ms), wordEnd.push_back(segs[0].ms);
    for (size_t i = 0; i < segs.size(); i++) {
        int start = segs[i].ms;
        int end = i + 1 < segs.size() ? segs[i + 1].ms : start;
        auto parts = splitWords(segs[i].text);
        if (parts.empty()) continue;
        bool continues = !outWords.empty() && !segs[i].text.empty() && segs[i].text[0] != ' ' && segs[i].text[0] != '\t' &&
                         i > 0 && !segs[i - 1].text.empty() && segs[i - 1].text.back() != ' ';
        int n = (int)parts.size();
        for (int k = 0; k < n; k++) {
            int ws = start + (end - start) * k / n, we = start + (end - start) * (k + 1) / n;
            if (k == 0 && continues) { outWords.back() += parts[0]; wordEnd.back() = we; continue; }
            outWords.push_back(parts[k]);
            wordStart.push_back(ws);
            wordEnd.push_back(we);
        }
    }
    text = joinWords(outWords);
    words.clear();
    for (size_t i = 0; i < outWords.size(); i++) words.push_back(Word{wordStart[i], wordEnd[i], outWords[i]});
    return !words.empty();
}
} // namespace

bool parseLrc(const std::string& lrc, std::vector<Line>& out)
{
    out.clear();
    int offsetMs = 0;
    for (std::string raw : util::split(lrc, '\n')) {
        raw = normalizeText(raw);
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
        std::string rest = raw.substr(pos), text;
        std::vector<Word> words;
        bool timed = parseWordTags(rest, text, words);
        if (!timed) text = joinWords(splitWords(rest));
        for (int ms : stamps) {
            // LRC convention: positive offset shifts lyrics earlier.
            int t = ms - offsetMs;
            Line l{t < 0 ? 0 : t, text, {}, false};
            if (timed) {
                // Word tags are absolute for the first stamp; repeats of the line shift with it.
                int shift = (ms - stamps[0]) - offsetMs;
                for (Word w : words) {
                    w.startMs = std::max(0, w.startMs + shift);
                    w.endMs = std::max(w.startMs, w.endMs + shift);
                    l.words.push_back(w);
                }
                l.wordTimed = true;
            }
            out.push_back(l);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.timeMs < b.timeMs; });
    // Need at least two distinct timestamps to call it synchronized.
    return out.size() >= 2 && out.front().timeMs != out.back().timeMs;
}

// Rough syllable count for pacing: vowel groups in Latin words (a silent final e doesn't
// count), and one per character for scripts like Chinese, Japanese or Korean.
static int syllables(const std::string& w)
{
    int n = 0, letters = 0;
    bool inVowel = false;
    for (size_t i = 0; i < w.size();) {
        unsigned char c = (unsigned char)w[i];
        int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (len >= 3) { n++; inVowel = false; letters++; i += len; continue; }  // CJK, kana, hangul...
        bool vowel = len == 2 || strchr("aeiouyAEIOUY", c) != nullptr;          // accented letters are vowels
        if (len == 2 || isalpha(c)) letters++;
        if (vowel && !inVowel) n++;
        inVowel = vowel;
        i += len;
    }
    size_t L = w.size();
    if (n > 1 && L >= 2 && (w[L - 1] == 'e' || w[L - 1] == 'E') && !strchr("aeiouyAEIOUY", w[L - 2])) n--;
    if (n == 0) n = letters > 0 ? 1 : 0;
    return std::max(1, n);
}

bool buildWordTimings(std::vector<Line>& lines, int trackDurationMs)
{
    int real = 0, sung = 0;
    for (size_t i = 0; i < lines.size(); i++) {
        Line& l = lines[i];
        if (l.timeMs < 0) continue;
        int next = i + 1 < lines.size() ? lines[i + 1].timeMs : (trackDurationMs > l.timeMs ? trackDurationMs : l.timeMs + 6000);
        if (next <= l.timeMs) next = l.timeMs + 1500;
        if (l.wordTimed && !l.words.empty()) {
            sung++, real++;
            // The last word has no end tag in some files: hold it until the next line.
            Word& last = l.words.back();
            if (last.endMs <= last.startMs) last.endMs = std::min(next, last.startMs + 1200);
            continue;
        }
        auto parts = splitWords(l.text);
        l.words.clear();
        l.wordTimed = false;
        if (parts.empty()) continue;
        sung++;
        // No word timings: estimate them the way a line is usually sung. Words take time by
        // syllable (about 0.28 s each); the line fills its whole slot up to the next line,
        // and whatever time the words don't need goes mostly to the last word, which is the
        // one singers hold. Only a long instrumental gap after the line is left out (that is
        // where the waiting dots go).
        std::vector<int> syl;
        int sylTotal = 0;
        for (const auto& p : parts) { syl.push_back(syllables(p)); sylTotal += syl.back(); }
        int gap = next - l.timeMs;
        int natural = sylTotal * 280;
        int dur;
        // Slow songs run at under half the usual pace, so only a gap far longer than the
        // words need counts as a break.
        if (gap <= natural * 4 + 6000) dur = gap - std::min(250, gap / 10);   // sung right up to the next line
        else dur = std::min(gap - 250, natural * 5 / 2 + 3000);                // a break follows: still hold long
        if (dur < 1) dur = 1;
        int paced = std::min(dur, natural);
        int spare = dur - paced;
        // Weight of each word: its syllables; the spare time is shared 1/3 evenly, 2/3 to the last word.
        std::vector<double> len(parts.size());
        for (size_t k = 0; k < parts.size(); k++)
            len[k] = (double)paced * syl[k] / sylTotal + spare / 3.0 * syl[k] / sylTotal;
        len.back() += spare * 2.0 / 3.0;
        double at = l.timeMs;
        for (size_t k = 0; k < parts.size(); k++) {
            int ws = (int)at;
            at += len[k];
            int we = k + 1 == parts.size() ? l.timeMs + dur : (int)at;
            l.words.push_back(Word{ws, std::max(ws + 1, we), parts[k]});
        }
    }
    return sung > 0 && real * 2 >= sung;
}

std::string normalizeText(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + len > s.size()) len = 1;
        uint32_t cp = c;
        if (len > 1) {
            cp = c & (0x7F >> len);
            for (int k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        }
        if (cp == '\t' || cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F || cp == 0x3000)
            out += ' ';
        else if (cp < 0x20 || cp == 0x7F || cp == 0xAD || (cp >= 0x200B && cp <= 0x200F) || cp == 0x2060 || cp == 0xFEFF)
            ;   // invisible: drop
        else
            out.append(s, i, len);
        i += len;
    }
    return out;
}

bool findBreak(const std::vector<Line>& lines, int posMs, Break& out)
{
    auto sung = [&](size_t i) { return !lines[i].text.empty() && lines[i].timeMs >= 0; };
    int cur = -1;
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].timeMs < 0) return false;   // unsynced
        if (lines[i].timeMs <= posMs) cur = (int)i;
    }
    size_t next = cur + 1;
    while (next < lines.size() && !sung(next)) next++;
    if (next >= lines.size()) return false;      // nothing left to sing: no dots for the outro
    int startMs = 0;
    if (cur >= 0) {
        const Line& l = lines[cur];
        if (l.text.empty()) startMs = l.timeMs;
        else if (l.words.empty()) startMs = l.timeMs + 4000;
        // Exact timings end where the singer stops; estimated ones get some slack.
        else startMs = l.words.back().endMs + (l.wordTimed ? 0 : 400);
    }
    int endMs = lines[next].timeMs;
    if (endMs - startMs < kMinBreakMs || posMs < startMs || posMs >= endMs) return false;
    out.after = cur;
    out.startMs = startMs;
    out.endMs = endMs;
    return true;
}

std::vector<Line> parsePlain(const std::string& text)
{
    std::vector<Line> out;
    for (std::string raw : util::split(text, '\n')) {
        raw = normalizeText(raw);
        // Drop LRC tags if any slipped through.
        while (!raw.empty() && raw[0] == '[') {
            size_t c = raw.find(']');
            if (c == std::string::npos) break;
            raw = raw.substr(c + 1);
        }
        out.push_back(Line{-1, util::trim(raw), {}, false});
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
