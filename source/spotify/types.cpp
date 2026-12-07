// Waveline - Spotify data model parsing
//
// Parsing is tolerant of Spotify's February 2026 schema changes: playlists may
// expose their track count under "items" (new) or "tracks" (old), and playlist
// entries may wrap the track in "item" (new) or "track" (old).
#include "spotify/types.h"
#include "core/util.h"

#include <json-c/json.h>

using namespace util;

namespace spotify {

const std::string& Images::best(int px) const
{
    if (px <= 96) {
        if (!small.empty()) return small;
        if (!medium.empty()) return medium;
        return large;
    }
    if (px <= 320) {
        if (!medium.empty()) return medium;
        if (!large.empty()) return large;
        return small;
    }
    if (!large.empty()) return large;
    if (!medium.empty()) return medium;
    return small;
}

std::string Track::artistLine() const
{
    std::vector<std::string> n;
    for (auto& a : artists) n.push_back(a.name);
    return joinNames(n);
}

std::string Album::artistLine() const
{
    std::vector<std::string> n;
    for (auto& a : artists) n.push_back(a.name);
    return joinNames(n);
}

int PlaybackState::progressNow(uint64_t nowMs) const
{
    int p = progressMs;
    if (isPlaying && nowMs > sampledAtMs) p += (int)(nowMs - sampledAtMs);
    if (track.durationMs > 0 && p > track.durationMs) p = track.durationMs;
    return p < 0 ? 0 : p;
}

std::string idFromUri(const std::string& uri)
{
    auto p = uri.rfind(':');
    return p == std::string::npos ? uri : uri.substr(p + 1);
}

Images parseImages(json_object* arr)
{
    Images im;
    // Spotify lists images widest first; width may be null for mosaics.
    int bestSmall = 1 << 30, bestMed = 1 << 30, bestLarge = 0;
    for (size_t i = 0; i < jlen(arr); i++) {
        json_object* o = jat(arr, i);
        std::string url = jstr(o, "url");
        if (url.empty()) continue;
        int w = (int)jint(o, "width", 0);
        if (w <= 0) {  // unknown size: use it for every slot not yet filled
            if (im.large.empty()) im.large = url;
            if (im.medium.empty()) im.medium = url;
            if (im.small.empty()) im.small = url;
            continue;
        }
        if (w >= 64 && w < bestSmall) { bestSmall = w; im.small = url; }
        if (w >= 250 && w < bestMed) { bestMed = w; im.medium = url; }
        if (w > bestLarge) { bestLarge = w; im.large = url; }
    }
    if (im.medium.empty()) im.medium = im.large;
    if (im.small.empty()) im.small = im.medium;
    return im;
}

std::vector<ArtistRef> parseArtistRefs(json_object* arr)
{
    std::vector<ArtistRef> v;
    for (size_t i = 0; i < jlen(arr); i++) {
        json_object* o = jat(arr, i);
        ArtistRef a{jstr(o, "id"), jstr(o, "name"), jstr(o, "uri")};
        if (!a.name.empty()) v.push_back(a);
    }
    return v;
}

bool parseTrack(json_object* o, Track& t)
{
    if (!o) return false;
    t = Track();
    t.id = jstr(o, "id");
    t.uri = jstr(o, "uri");
    t.name = jstr(o, "name");
    t.durationMs = (int)jint(o, "duration_ms");
    t.trackNumber = (int)jint(o, "track_number");
    t.explicitContent = jbool(o, "explicit");
    t.playable = jbool(o, "is_playable", true);
    t.isLocal = jbool(o, "is_local");
    std::string type = jstr(o, "type", "track");
    if (type == "episode") {
        t.isEpisode = true;
        json_object* show = jget(o, "show");
        if (show) {
            t.artists.push_back(ArtistRef{jstr(show, "id"), jstr(show, "name"), jstr(show, "uri")});
            t.albumName = jstr(show, "name");
        }
        t.images = parseImages(jget(o, "images"));
        if (t.images.empty() && show) t.images = parseImages(jget(show, "images"));
    } else {
        t.artists = parseArtistRefs(jget(o, "artists"));
        json_object* album = jget(o, "album");
        if (album) {
            t.albumId = jstr(album, "id");
            t.albumName = jstr(album, "name");
            t.albumUri = jstr(album, "uri");
            t.images = parseImages(jget(album, "images"));
        }
    }
    return !t.name.empty();
}

bool parseAlbum(json_object* o, Album& a)
{
    if (!o) return false;
    a = Album();
    a.id = jstr(o, "id");
    a.uri = jstr(o, "uri");
    a.name = jstr(o, "name");
    a.albumType = jstr(o, "album_type");
    a.releaseDate = jstr(o, "release_date");
    a.artists = parseArtistRefs(jget(o, "artists"));
    a.images = parseImages(jget(o, "images"));
    a.totalTracks = (int)jint(o, "total_tracks");
    return !a.id.empty();
}

bool parseArtist(json_object* o, Artist& a)
{
    if (!o) return false;
    a = Artist();
    a.id = jstr(o, "id");
    a.uri = jstr(o, "uri");
    a.name = jstr(o, "name");
    a.images = parseImages(jget(o, "images"));
    json_object* g = jget(o, "genres");
    for (size_t i = 0; i < jlen(g); i++) {
        json_object* s = jat(g, i);
        if (s && json_object_is_type(s, json_type_string)) a.genres.push_back(json_object_get_string(s));
    }
    return !a.id.empty();
}

bool parsePlaylist(json_object* o, Playlist& p)
{
    if (!o) return false;
    p = Playlist();
    p.id = jstr(o, "id");
    p.uri = jstr(o, "uri");
    p.name = jstr(o, "name");
    p.description = jstr(o, "description");
    p.snapshotId = jstr(o, "snapshot_id");
    p.collaborative = jbool(o, "collaborative");
    p.isPublic = jbool(o, "public");
    json_object* owner = jget(o, "owner");
    p.ownerId = jstr(owner, "id");
    p.ownerName = jstr(owner, "display_name", p.ownerId.c_str());
    p.images = parseImages(jget(o, "images"));
    json_object* cnt = jget(o, "items");
    if (!cnt || !json_object_is_type(cnt, json_type_object)) cnt = jget(o, "tracks");
    if (cnt && json_object_is_type(cnt, json_type_object)) p.totalTracks = (int)jint(cnt, "total", -1);
    return !p.id.empty();
}

bool parseDevice(json_object* o, Device& d)
{
    if (!o) return false;
    d = Device();
    d.id = jstr(o, "id");
    d.name = jstr(o, "name", "Unknown device");
    d.type = jstr(o, "type", "Unknown");
    d.isActive = jbool(o, "is_active");
    d.isRestricted = jbool(o, "is_restricted");
    d.supportsVolume = jbool(o, "supports_volume", true);
    json_object* v = jget(o, "volume_percent");
    d.volume = v ? (int)json_object_get_int(v) : -1;
    return true;
}

bool parsePlayback(json_object* o, PlaybackState& s, uint64_t nowMs)
{
    s = PlaybackState();
    s.sampledAtMs = nowMs;
    if (!o) return true;  // 204: nothing playing
    s.hasPlayback = true;
    s.isPlaying = jbool(o, "is_playing");
    s.progressMs = (int)jint(o, "progress_ms");
    s.shuffle = jbool(o, "shuffle_state");
    s.repeat = jstr(o, "repeat_state", "off");
    s.type = jstr(o, "currently_playing_type", "track");
    parseDevice(jget(o, "device"), s.device);
    s.contextUri = jstr(jget(o, "context"), "uri");
    parseTrack(jget(o, "item"), s.track);
    json_object* dis = jpath(o, "actions.disallows");
    if (dis) {
        s.canPause = !jbool(dis, "pausing");
        s.canResume = !jbool(dis, "resuming");
        s.canSkipNext = !jbool(dis, "skipping_next");
        s.canSkipPrev = !jbool(dis, "skipping_prev");
        s.canSeek = !jbool(dis, "seeking");
        s.canShuffle = !jbool(dis, "toggling_shuffle");
        s.canRepeat = !jbool(dis, "toggling_repeat_context");
    }
    return true;
}

bool parseQueue(json_object* o, QueueState& q)
{
    q = QueueState();
    if (!o) return false;
    q.hasCurrent = parseTrack(jget(o, "currently_playing"), q.current);
    json_object* arr = jget(o, "queue");
    for (size_t i = 0; i < jlen(arr); i++) {
        Track t;
        if (parseTrack(jat(arr, i), t)) q.upcoming.push_back(std::move(t));
    }
    return true;
}

bool parseUser(json_object* o, User& u)
{
    if (!o) return false;
    u = User();
    u.id = jstr(o, "id");
    u.displayName = jstr(o, "display_name", u.id.c_str());
    u.images = parseImages(jget(o, "images"));
    return !u.id.empty();
}

} // namespace spotify
