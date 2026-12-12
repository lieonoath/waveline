// Waveline - Spotify Connect playback control
#include "spotify/api.h"

#include <json-c/json.h>

namespace spotify {
namespace api {

static std::string devParam(const std::string& deviceId, char sep = '?')
{
    if (deviceId.empty()) return "";
    return std::string(1, sep) + "device_id=" + util::urlEncode(deviceId);
}

bool playback(PlaybackState& s, ApiError& err)
{
    util::Json j;
    uint64_t sent = util::nowMs();
    if (!call("GET", "/me/player?additional_types=track,episode", "", j, err, 8000)) return false;
    uint64_t now = util::nowMs();
    parsePlayback(j.get(), s, now);
    // progress_ms is the position when Spotify answered, which is about halfway through the
    // round trip, not when the reply finished arriving here.
    s.sampledAtMs = sent + (now - sent) / 2;
    return true;
}

bool play(ApiError& err, const std::string& deviceId)
{
    util::Json j;
    return call("PUT", "/me/player/play" + devParam(deviceId), "", j, err);
}

static std::string toJson(json_object* o)
{
    std::string s = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    json_object_put(o);
    return s;
}

bool playContext(const std::string& contextUri, const std::string& offsetUri, int offsetIndex,
                 ApiError& err, const std::string& deviceId)
{
    json_object* o = json_object_new_object();
    json_object_object_add(o, "context_uri", json_object_new_string(contextUri.c_str()));
    // Artist contexts don't accept an offset.
    if (contextUri.find(":artist:") == std::string::npos) {
        if (!offsetUri.empty()) {
            json_object* off = json_object_new_object();
            json_object_object_add(off, "uri", json_object_new_string(offsetUri.c_str()));
            json_object_object_add(o, "offset", off);
        } else if (offsetIndex > 0) {
            json_object* off = json_object_new_object();
            json_object_object_add(off, "position", json_object_new_int(offsetIndex));
            json_object_object_add(o, "offset", off);
        }
    }
    util::Json j;
    return call("PUT", "/me/player/play" + devParam(deviceId), toJson(o), j, err);
}

bool playUris(const std::vector<std::string>& uris, int index, ApiError& err, const std::string& deviceId)
{
    json_object* o = json_object_new_object();
    json_object* arr = json_object_new_array();
    // Keep the request small: Spotify accepts many URIs but the 3DS heap is tight.
    size_t start = 0, end = uris.size();
    if (end > 100) {
        start = index > 50 ? (size_t)index - 50 : 0;
        end = start + 100 < uris.size() ? start + 100 : uris.size();
        index -= (int)start;
    }
    for (size_t i = start; i < end; i++) json_object_array_add(arr, json_object_new_string(uris[i].c_str()));
    json_object_object_add(o, "uris", arr);
    if (index > 0) {
        json_object* off = json_object_new_object();
        json_object_object_add(off, "position", json_object_new_int(index));
        json_object_object_add(o, "offset", off);
    }
    util::Json j;
    return call("PUT", "/me/player/play" + devParam(deviceId), toJson(o), j, err);
}

bool pause(ApiError& err)
{
    util::Json j;
    return call("PUT", "/me/player/pause", "", j, err);
}

bool next(ApiError& err)
{
    util::Json j;
    return call("POST", "/me/player/next", "", j, err);
}

bool previous(ApiError& err)
{
    util::Json j;
    return call("POST", "/me/player/previous", "", j, err);
}

bool seek(int positionMs, ApiError& err)
{
    if (positionMs < 0) positionMs = 0;
    util::Json j;
    return call("PUT", util::printf("/me/player/seek?position_ms=%d", positionMs), "", j, err);
}

bool setVolume(int percent, ApiError& err)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    util::Json j;
    return call("PUT", util::printf("/me/player/volume?volume_percent=%d", percent), "", j, err);
}

bool setShuffle(bool on, ApiError& err)
{
    util::Json j;
    return call("PUT", std::string("/me/player/shuffle?state=") + (on ? "true" : "false"), "", j, err);
}

bool setRepeat(const std::string& mode, ApiError& err)
{
    util::Json j;
    return call("PUT", "/me/player/repeat?state=" + util::urlEncode(mode), "", j, err);
}

bool queue(QueueState& q, ApiError& err)
{
    util::Json j;
    if (!call("GET", "/me/player/queue", "", j, err)) return false;
    parseQueue(j.get(), q);
    return true;
}

bool addToQueue(const std::string& uri, ApiError& err)
{
    util::Json j;
    return call("POST", "/me/player/queue?uri=" + util::urlEncode(uri), "", j, err);
}

} // namespace api
} // namespace spotify
