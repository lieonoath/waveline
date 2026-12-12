// Waveline - synchronized lyrics from LRCLIB (https://lrclib.net)
//
// Only public track metadata (title, artist, album, duration) is sent to
// LRCLIB. No Spotify token or account data ever leaves for this host.
#pragma once

#include <string>
#include <vector>

namespace lyrics {

// One word of a synced line and when it is sung.
struct Word {
    int startMs = 0;
    int endMs = 0;
    std::string text;
};

struct Line {
    int timeMs = -1;      // -1 for unsynchronized lines
    std::string text;     // the line without any timing tags
    // Synced lines only: the words of `text` in order (split at spaces), with timings.
    // Real timings when the LRC has per-word tags (enhanced LRC, <mm:ss.xx>), otherwise
    // estimated by buildWordTimings().
    std::vector<Word> words;
    bool wordTimed = false;   // true: timings came from the lyrics file, not estimated
};

enum class Status {
    Loading,
    Synced,
    Plain,          // unsynchronized fallback
    Instrumental,
    NotFound,
    Error,
};

struct Lyrics {
    Status status = Status::Loading;
    std::string trackId;
    std::vector<Line> lines;
    std::string source;     // e.g. "LRCLIB #12345"
    std::string error;
    bool synced() const { return status == Status::Synced; }
    bool wordSynced = false;   // most lines have real per-word timings
    // Index of the line active at positionMs (-1 before the first line).
    int lineAt(int positionMs) const;
};

struct Query {
    std::string trackId;   // Spotify id, used as cache key
    std::string title, artist, album;
    int durationMs = 0;
};

// Blocking fetch (worker thread). Uses the SD cache when available.
Lyrics fetch(const Query& q, bool preferSynced = true);

// Parsing helpers (exposed for tests).
bool parseLrc(const std::string& lrc, std::vector<Line>& out);
std::vector<Line> parsePlain(const std::string& text);
// Gives every synced line its words: keeps real per-word timings, and for the other
// lines spreads the line's singing time over its words (longer words get more time).
// Returns true when most lines had real per-word timings.
bool buildWordTimings(std::vector<Line>& lines, int trackDurationMs);

// Turns the odd spaces LRC files carry (no-break, thin, ideographic...) into plain spaces and
// drops invisible characters (zero-width space, BOM, soft hyphen, control codes).
std::string normalizeText(const std::string& s);

// A pause in the singing long enough to show the waiting dots: from when line `after` is
// done (-1: the intro, before the first line) until the next sung line starts.
struct Break { int after = -2; int startMs = 0; int endMs = 0; };
constexpr int kMinBreakMs = 4000;
bool findBreak(const std::vector<Line>& lines, int posMs, Break& out);
// Strip " - Remastered 2011", "(feat. X)" etc. for a looser second search.
std::string simplifyTitle(const std::string& title);

void clearCache();

} // namespace lyrics
