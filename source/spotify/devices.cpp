// Waveline - Spotify Connect devices
#include "spotify/api.h"

#include <json-c/json.h>

namespace spotify {
namespace api {

bool devices(std::vector<Device>& out, ApiError& err)
{
    out.clear();
    util::Json j;
    if (!call("GET", "/me/player/devices", "", j, err)) return false;
    json_object* arr = util::jget(j.get(), "devices");
    for (size_t i = 0; i < util::jlen(arr); i++) {
        Device d;
        if (parseDevice(util::jat(arr, i), d)) out.push_back(d);
    }
    return true;
}

bool transfer(const std::string& deviceId, bool startPlaying, ApiError& err)
{
    json_object* o = json_object_new_object();
    json_object* ids = json_object_new_array();
    json_object_array_add(ids, json_object_new_string(deviceId.c_str()));
    json_object_object_add(o, "device_ids", ids);
    json_object_object_add(o, "play", json_object_new_boolean(startPlaying));
    std::string body = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    json_object_put(o);
    util::Json j;
    return call("PUT", "/me/player", body, j, err);
}

} // namespace api
} // namespace spotify
