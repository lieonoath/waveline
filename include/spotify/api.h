// Waveline - Spotify Web API client (call only from worker threads)
//
// Verified against Spotify's Web API as of the February-July 2026 Development
// Mode changes: search returns at most 10 items per page, playlist contents
// come from /playlists/{id}/items (owner/collaborator playlists only), batch
// lookups and /artists/{id}/top-tracks are gone, and library writes use
// /me/library. Player endpoints require the account to have Premium.
#pragma once

#include "spotify/types.h"
#include "core/util.h"

#include <string>
#include <vector>

namespace spotify {

enum class ErrKind {
    None,
    Offline,        // Wi-Fi down / DNS / connect failure
    Timeout,
    SignedOut,
    AuthRevoked,    // refresh token rejected: re-run setup
    AuthFailed,     // token refresh failed for another reason
    NoDevice,       // 404 NO_ACTIVE_DEVICE
    Premium,        // 403 PREMIUM_REQUIRED
    Restricted,     // 403 other: action not allowed right now
    RateLimited,    // 429 (Retry-After honoured)
    NotFound,
    Forbidden,      // 403 on a non-player resource (e.g. playlist not owned)
    Server,         // 5xx
    Parse,
    Other,
};

struct ApiError {
    ErrKind kind = ErrKind::None;
    int status = 0;
    int retryAfterSec = 0;
    std::string reason;    // Spotify "reason" field, if any
    std::string message;   // human readable, safe to display
    bool ok() const { return kind == ErrKind::None; }
};

std::string describe(const ApiError& e);   // friendly text for toasts

namespace api {

// Low level: path starts with "/" (relative to https://api.spotify.com/v1).
// On success `out` holds the parsed body (null for 202/204).
bool call(const char* method, const std::string& path, const std::string& jsonBody,
          util::Json& out, ApiError& err, int timeoutMs = 12000);

// ---- profile ------------------------------------------------------------------
bool me(User& u, ApiError& err);

// ---- playback (playback.cpp) ------------------------------------------------------
bool playback(PlaybackState& s, ApiError& err);
bool play(ApiError& err, const std::string& deviceId = "");   // resume
// Start a context (album/playlist/artist URI), optionally at a track URI or index.
bool playContext(const std::string& contextUri, const std::string& offsetUri, int offsetIndex,
                 ApiError& err, const std::string& deviceId = "");
// Start an explicit list of track URIs at index.
bool playUris(const std::vector<std::string>& uris, int index, ApiError& err,
              const std::string& deviceId = "");
bool pause(ApiError& err);
bool next(ApiError& err);
bool previous(ApiError& err);
bool seek(int positionMs, ApiError& err);
bool setVolume(int percent, ApiError& err);
bool setShuffle(bool on, ApiError& err);
bool setRepeat(const std::string& mode, ApiError& err);
bool queue(QueueState& q, ApiError& err);
bool addToQueue(const std::string& uri, ApiError& err);

// ---- devices (devices.cpp) --------------------------------------------------------
bool devices(std::vector<Device>& out, ApiError& err);
bool transfer(const std::string& deviceId, bool startPlaying, ApiError& err);

// ---- search (search.cpp) -------------------------------------------------------------
enum SearchType { kTracks = 1, kArtists = 2, kAlbums = 4, kPlaylists = 8 };
constexpr int kSearchPage = 10;  // Spotify's 2026 maximum page size
bool search(const std::string& query, int typeMask, int offset, SearchResults& out, ApiError& err);
void clearSearchCache();

// ---- library (library.cpp) ------------------------------------------------------------
struct Page {
    int total = 0;
    int nextOffset = -1;   // -1 when there are no more pages
    std::string nextCursor;
};
// cacheOnly: parse the copy saved on the SD card by the last successful
// first-page fetch instead of hitting the network (instant startup).
bool likedTracks(int offset, std::vector<Track>& out, Page& page, ApiError& err, bool cacheOnly = false);
bool myPlaylists(int offset, std::vector<Playlist>& out, Page& page, ApiError& err, bool cacheOnly = false);
bool savedAlbums(int offset, std::vector<Album>& out, Page& page, ApiError& err, bool cacheOnly = false);
bool followedArtists(const std::string& after, std::vector<Artist>& out, Page& page, ApiError& err,
                     bool cacheOnly = false);
bool recentlyPlayed(std::vector<PlayHistoryItem>& out, ApiError& err, bool cacheOnly = false);
bool playlistItems(const std::string& id, int offset, std::vector<Track>& out, Page& page, ApiError& err);
bool album(const std::string& id, Album& a, std::vector<Track>& tracks, ApiError& err);
bool albumTracks(const std::string& id, int offset, const Album& meta, std::vector<Track>& out,
                 Page& page, ApiError& err);
bool artist(const std::string& id, Artist& a, ApiError& err);
bool artistAlbums(const std::string& id, int offset, std::vector<Album>& out, Page& page, ApiError& err);
// Replacement for the removed top-tracks endpoint: tracks search scoped to the artist.
bool artistPopular(const Artist& a, std::vector<Track>& out, ApiError& err);
bool isSaved(const std::string& uri, bool& saved, ApiError& err);
bool setSaved(const std::string& uri, bool save, ApiError& err);

// Offline copies of library pages for instant display at startup.
void cacheStore(const std::string& key, const std::string& body);
bool cacheLoad(const std::string& key, std::string& body, int64_t* ageSec = nullptr);
void cacheClear();

} // namespace api
} // namespace spotify
