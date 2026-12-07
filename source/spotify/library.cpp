// Waveline - library, playlists, albums and artists
#include "spotify/api.h"
#include "core/paths.h"

#include <json-c/json.h>

#include <cstdio>
#include <dirent.h>

namespace spotify {
namespace api {

// ---- SD card cache of first pages ------------------------------------------------
static std::string cachePath(const std::string& key)
{
    return paths::libraryDir() + "/" + key + ".json";
}

void cacheStore(const std::string& key, const std::string& body)
{
    std::string wrapped = std::to_string(util::unixTime()) + "\n" + body;
    util::writeFileAtomic(cachePath(key), wrapped);
}

bool cacheLoad(const std::string& key, std::string& body, int64_t* ageSec)
{
    std::string raw;
    if (!util::readFile(cachePath(key), raw, 2u << 20)) return false;
    auto nl = raw.find('\n');
    if (nl == std::string::npos) return false;
    if (ageSec) *ageSec = util::unixTime() - atoll(raw.substr(0, nl).c_str());
    body = raw.substr(nl + 1);
    return true;
}

void cacheClear()
{
    DIR* d = opendir(paths::libraryDir().c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") names.push_back(n);
    }
    closedir(d);
    for (auto& n : names) util::removeFile(paths::libraryDir() + "/" + n);
}

// Fetch (or load from cache) a GET resource. Page 0 responses are cached.
static bool fetch(const std::string& path, const std::string& cacheKey, bool cacheOnly,
                  util::Json& j, ApiError& err)
{
    err = ApiError();
    if (cacheOnly) {
        std::string body;
        if (cacheKey.empty() || !cacheLoad(cacheKey, body)) { err.kind = ErrKind::NotFound; return false; }
        j.reset(util::jparse(body));
        if (!j) { err.kind = ErrKind::Parse; return false; }
        return true;
    }
    if (!call("GET", path, "", j, err)) return false;
    if (!j) { err.kind = ErrKind::Parse; return false; }
    if (!cacheKey.empty())
        cacheStore(cacheKey, json_object_to_json_string_ext(j.get(), JSON_C_TO_STRING_PLAIN));
    return true;
}

static void fillPage(json_object* o, int offset, int count, Page& page)
{
    page.total = (int)util::jint(o, "total", count);
    page.nextOffset = util::jget(o, "next") ? offset + count : -1;
    if (page.nextOffset >= 0 && count == 0) page.nextOffset = -1;
}

bool likedTracks(int offset, std::vector<Track>& out, Page& page, ApiError& err, bool cacheOnly)
{
    out.clear();
    util::Json j;
    if (!fetch(util::printf("/me/tracks?limit=50&offset=%d", offset), offset == 0 ? "liked" : "",
               cacheOnly, j, err))
        return false;
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        Track t;
        if (parseTrack(util::jget(util::jat(items, i), "track"), t)) out.push_back(std::move(t));
    }
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

bool myPlaylists(int offset, std::vector<Playlist>& out, Page& page, ApiError& err, bool cacheOnly)
{
    out.clear();
    util::Json j;
    if (!fetch(util::printf("/me/playlists?limit=50&offset=%d", offset), offset == 0 ? "playlists" : "",
               cacheOnly, j, err))
        return false;
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        Playlist p;
        if (parsePlaylist(util::jat(items, i), p)) out.push_back(std::move(p));
    }
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

bool savedAlbums(int offset, std::vector<Album>& out, Page& page, ApiError& err, bool cacheOnly)
{
    out.clear();
    util::Json j;
    if (!fetch(util::printf("/me/albums?limit=50&offset=%d", offset), offset == 0 ? "albums" : "",
               cacheOnly, j, err))
        return false;
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        Album a;
        if (parseAlbum(util::jget(util::jat(items, i), "album"), a)) out.push_back(std::move(a));
    }
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

bool followedArtists(const std::string& after, std::vector<Artist>& out, Page& page, ApiError& err,
                     bool cacheOnly)
{
    out.clear();
    std::string path = "/me/following?type=artist&limit=50";
    if (!after.empty()) path += "&after=" + util::urlEncode(after);
    util::Json j;
    if (!fetch(path, after.empty() ? "artists" : "", cacheOnly, j, err)) return false;
    json_object* a = util::jget(j.get(), "artists");
    json_object* items = util::jget(a, "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        Artist ar;
        if (parseArtist(util::jat(items, i), ar)) out.push_back(std::move(ar));
    }
    page.total = (int)util::jint(a, "total", (int64_t)out.size());
    page.nextCursor = util::jstr(util::jget(a, "cursors"), "after");
    page.nextOffset = page.nextCursor.empty() ? -1 : 0;
    return true;
}

bool recentlyPlayed(std::vector<PlayHistoryItem>& out, ApiError& err, bool cacheOnly)
{
    out.clear();
    util::Json j;
    if (!fetch("/me/player/recently-played?limit=50", "recent", cacheOnly, j, err)) return false;
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        json_object* it = util::jat(items, i);
        PlayHistoryItem h;
        if (!parseTrack(util::jget(it, "track"), h.track)) continue;
        h.playedAt = util::jstr(it, "played_at");
        json_object* ctx = util::jget(it, "context");
        h.contextUri = util::jstr(ctx, "uri");
        h.contextType = util::jstr(ctx, "type");
        out.push_back(std::move(h));
    }
    return true;
}

bool playlistItems(const std::string& id, int offset, std::vector<Track>& out, Page& page, ApiError& err)
{
    out.clear();
    util::Json j;
    std::string path = "/playlists/" + util::urlEncode(id) +
                       util::printf("/items?limit=50&offset=%d&additional_types=track,episode", offset);
    if (!call("GET", path, "", j, err)) {
        if (err.kind == ErrKind::Forbidden || err.kind == ErrKind::NotFound) {
            err.kind = ErrKind::Forbidden;
            err.message = "Spotify only lets apps list songs in playlists you own or collaborate on. "
                          "You can still play this playlist.";
        }
        return false;
    }
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        json_object* it = util::jat(items, i);
        json_object* tr = util::jget(it, "item");     // 2026 schema
        if (!tr) tr = util::jget(it, "track");        // legacy schema
        Track t;
        if (parseTrack(tr, t)) out.push_back(std::move(t));
    }
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

static void fillAlbumTracks(json_object* items, const Album& meta, std::vector<Track>& out)
{
    for (size_t i = 0; i < util::jlen(items); i++) {
        Track t;
        if (!parseTrack(util::jat(items, i), t)) continue;
        t.albumId = meta.id;
        t.albumName = meta.name;
        t.albumUri = meta.uri;
        t.images = meta.images;
        out.push_back(std::move(t));
    }
}

bool album(const std::string& id, Album& a, std::vector<Track>& tracks, ApiError& err)
{
    tracks.clear();
    util::Json j;
    if (!call("GET", "/albums/" + util::urlEncode(id), "", j, err)) return false;
    if (!parseAlbum(j.get(), a)) { err.kind = ErrKind::Parse; return false; }
    fillAlbumTracks(util::jpath(j.get(), "tracks.items"), a, tracks);
    return true;
}

bool albumTracks(const std::string& id, int offset, const Album& meta, std::vector<Track>& out, Page& page,
                 ApiError& err)
{
    out.clear();
    util::Json j;
    if (!call("GET", "/albums/" + util::urlEncode(id) + util::printf("/tracks?limit=50&offset=%d", offset), "",
              j, err))
        return false;
    json_object* items = util::jget(j.get(), "items");
    fillAlbumTracks(items, meta, out);
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

bool artist(const std::string& id, Artist& a, ApiError& err)
{
    util::Json j;
    if (!call("GET", "/artists/" + util::urlEncode(id), "", j, err)) return false;
    if (!parseArtist(j.get(), a)) { err.kind = ErrKind::Parse; return false; }
    return true;
}

bool artistAlbums(const std::string& id, int offset, std::vector<Album>& out, Page& page, ApiError& err)
{
    out.clear();
    util::Json j;
    if (!call("GET", "/artists/" + util::urlEncode(id) +
                         util::printf("/albums?include_groups=album,single,compilation&limit=20&offset=%d", offset),
              "", j, err))
        return false;
    json_object* items = util::jget(j.get(), "items");
    for (size_t i = 0; i < util::jlen(items); i++) {
        Album al;
        if (parseAlbum(util::jat(items, i), al)) out.push_back(std::move(al));
    }
    fillPage(j.get(), offset, (int)util::jlen(items), page);
    return true;
}

bool artistPopular(const Artist& a, std::vector<Track>& out, ApiError& err)
{
    out.clear();
    SearchResults r;
    if (!search("artist:\"" + a.name + "\"", kTracks, 0, r, err)) return false;
    for (auto& t : r.tracks) {
        for (auto& ar : t.artists) {
            if (ar.id == a.id) { out.push_back(t); break; }
        }
    }
    return true;
}

bool isSaved(const std::string& uri, bool& saved, ApiError& err)
{
    util::Json j;
    if (!call("GET", "/me/library/contains?uris=" + util::urlEncode(uri), "", j, err)) return false;
    json_object* v = util::jat(j.get(), 0);
    saved = v && json_object_get_boolean(v);
    return true;
}

bool setSaved(const std::string& uri, bool save, ApiError& err)
{
    std::string body = "{\"uris\":[\"" + uri + "\"]}";
    util::Json j;
    const char* m = save ? "PUT" : "DELETE";
    if (call(m, "/me/library", body, j, err)) return true;
    if (err.status == 400)  // older deployments take the URIs as a query parameter
        return call(m, "/me/library?uris=" + util::urlEncode(uri), "", j, err);
    return false;
}

} // namespace api
} // namespace spotify
