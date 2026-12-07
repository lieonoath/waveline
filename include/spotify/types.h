// Waveline - Spotify data model
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct json_object;

namespace spotify {

struct Images {
    std::string small;   // ~64 px
    std::string medium;  // ~300 px
    std::string large;   // ~640 px
    bool empty() const { return small.empty() && medium.empty() && large.empty(); }
    const std::string& best(int px) const;   // closest URL for a target size
};

struct ArtistRef {
    std::string id, name, uri;
};

struct Track {
    std::string id, uri, name;
    std::vector<ArtistRef> artists;
    std::string albumId, albumName, albumUri;
    Images images;
    int durationMs = 0;
    int trackNumber = 0;
    bool explicitContent = false;
    bool playable = true;
    bool isLocal = false;
    bool isEpisode = false;
    std::string artistLine() const;
};

struct Album {
    std::string id, uri, name, albumType, releaseDate;
    std::vector<ArtistRef> artists;
    Images images;
    int totalTracks = 0;
    std::string artistLine() const;
    std::string year() const { return releaseDate.substr(0, 4); }
};

struct Artist {
    std::string id, uri, name;
    std::vector<std::string> genres;
    Images images;
};

struct Playlist {
    std::string id, uri, name, description, ownerId, ownerName, snapshotId;
    Images images;
    int totalTracks = -1;
    bool collaborative = false;
    bool isPublic = false;
};

struct Device {
    std::string id, name, type;
    bool isActive = false;
    bool isRestricted = false;
    bool supportsVolume = true;
    int volume = -1;   // 0..100, -1 unknown
};

struct PlaybackState {
    bool hasPlayback = false;     // false => nothing active (204 from Spotify)
    bool isPlaying = false;
    int progressMs = 0;
    uint64_t sampledAtMs = 0;     // util::nowMs() when progress was sampled
    Track track;
    Device device;
    bool shuffle = false;
    std::string repeat = "off";   // off | context | track
    std::string contextUri;
    std::string type = "track";   // track | episode | ad | unknown
    // Spotify "disallows": operations the current context does not allow
    bool canPause = true, canResume = true, canSkipNext = true, canSkipPrev = true, canSeek = true;
    bool canShuffle = true, canRepeat = true;
    int progressNow(uint64_t nowMs) const;
};

struct QueueState {
    bool hasCurrent = false;
    Track current;
    std::vector<Track> upcoming;
};

struct User {
    std::string id, displayName;
    Images images;
};

struct SearchResults {
    std::vector<Track> tracks;
    std::vector<Artist> artists;
    std::vector<Album> albums;
    std::vector<Playlist> playlists;
    int totalTracks = 0, totalArtists = 0, totalAlbums = 0, totalPlaylists = 0;
};

struct PlayHistoryItem {
    Track track;
    std::string playedAt;
    std::string contextUri, contextType;
};

// ---- parsing (json-c) ----------------------------------------------------------
Images parseImages(json_object* arr);
std::vector<ArtistRef> parseArtistRefs(json_object* arr);
bool parseTrack(json_object* o, Track& t);      // also accepts episodes
bool parseAlbum(json_object* o, Album& a);
bool parseArtist(json_object* o, Artist& a);
bool parsePlaylist(json_object* o, Playlist& p);
bool parseDevice(json_object* o, Device& d);
bool parsePlayback(json_object* o, PlaybackState& s, uint64_t nowMs);
bool parseQueue(json_object* o, QueueState& q);
bool parseUser(json_object* o, User& u);

std::string idFromUri(const std::string& uri);

} // namespace spotify
