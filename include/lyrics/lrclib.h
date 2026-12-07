// Waveline - synchronized lyrics from LRCLIB (https://lrclib.net)
//
// Only public track metadata (title, artist, album, duration) is sent to
// LRCLIB. No Spotify token or account data ever leaves for this host.
#pragma once

#include <string>
#include <vector>

namespace lyrics {

struct Line {
    int timeMs = -1;      // -1 for unsynchronized lines
    std::string text;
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
// Strip " - Remastered 2011", "(feat. X)" etc. for a looser second search.
std::string simplifyTitle(const std::string& title);

void clearCache();

} // namespace lyrics
