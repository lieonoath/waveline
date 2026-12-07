// Waveline - global catalog search with an in-memory result cache
//
// Spotify caps search pages at 10 items (2026). We request one page per
// category the user is looking at and fetch further pages on demand as the
// list is scrolled, so results appear quickly and nothing loads up-front.
#include "spotify/api.h"

#include <json-c/json.h>

#include <list>
#include <mutex>

namespace spotify {
namespace api {

namespace {

struct CacheEntry {
    std::string key;
    uint64_t at;
    SearchResults results;
};

std::mutex g_mtx;
std::list<CacheEntry> g_cache;   // most recent first
const size_t kMaxEntries = 24;
const uint64_t kTtlMs = 10 * 60 * 1000;

std::string typeList(int mask)
{
    std::vector<std::string> t;
    if (mask & kTracks) t.push_back("track");
    if (mask & kArtists) t.push_back("artist");
    if (mask & kAlbums) t.push_back("album");
    if (mask & kPlaylists) t.push_back("playlist");
    return util::joinNames(t, ",");
}

} // namespace

void clearSearchCache()
{
    std::lock_guard<std::mutex> lk(g_mtx);
    g_cache.clear();
}

bool search(const std::string& query, int typeMask, int offset, SearchResults& out, ApiError& err)
{
    std::string q = util::trim(query);
    if (q.empty() || typeMask == 0) { out = SearchResults(); return true; }
    std::string key = util::toLower(q) + "|" + std::to_string(typeMask) + "|" + std::to_string(offset);
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
            if (it->key == key && util::nowMs() - it->at < kTtlMs) {
                out = it->results;
                g_cache.splice(g_cache.begin(), g_cache, it);
                return true;
            }
        }
    }

    std::string path = "/search?q=" + util::urlEncode(q) + "&type=" + typeList(typeMask) +
                       util::printf("&limit=%d&offset=%d", kSearchPage, offset);
    util::Json j;
    if (!call("GET", path, "", j, err)) return false;

    SearchResults r;
    json_object* root = j.get();
    if (json_object* t = util::jget(root, "tracks")) {
        r.totalTracks = (int)util::jint(t, "total");
        json_object* items = util::jget(t, "items");
        for (size_t i = 0; i < util::jlen(items); i++) {
            Track tr;
            if (parseTrack(util::jat(items, i), tr)) r.tracks.push_back(std::move(tr));
        }
    }
    if (json_object* a = util::jget(root, "artists")) {
        r.totalArtists = (int)util::jint(a, "total");
        json_object* items = util::jget(a, "items");
        for (size_t i = 0; i < util::jlen(items); i++) {
            Artist ar;
            if (parseArtist(util::jat(items, i), ar)) r.artists.push_back(std::move(ar));
        }
    }
    if (json_object* a = util::jget(root, "albums")) {
        r.totalAlbums = (int)util::jint(a, "total");
        json_object* items = util::jget(a, "items");
        for (size_t i = 0; i < util::jlen(items); i++) {
            Album al;
            if (parseAlbum(util::jat(items, i), al)) r.albums.push_back(std::move(al));
        }
    }
    if (json_object* p = util::jget(root, "playlists")) {
        r.totalPlaylists = (int)util::jint(p, "total");
        json_object* items = util::jget(p, "items");
        for (size_t i = 0; i < util::jlen(items); i++) {  // entries can be null
            Playlist pl;
            if (parsePlaylist(util::jat(items, i), pl)) r.playlists.push_back(std::move(pl));
        }
    }
    out = r;

    std::lock_guard<std::mutex> lk(g_mtx);
    g_cache.push_front(CacheEntry{key, util::nowMs(), std::move(r)});
    while (g_cache.size() > kMaxEntries) g_cache.pop_back();
    return true;
}

} // namespace api
} // namespace spotify
