// Waveline - persisted preferences and search history
#include "core/settings.h"
#include "core/paths.h"
#include "core/util.h"

#include <json-c/json.h>

#include <algorithm>

Settings& Settings::get()
{
    static Settings s;
    return s;
}

void Settings::load()
{
    std::string raw;
    if (!util::readFile(paths::settings(), raw, 256 * 1024)) return;
    util::Json j(util::jparse(raw));
    if (!j) return;
    json_object* o = j.get();
    accent = (int)util::jint(o, "accent", accent);
    dynamicColor = util::jbool(o, "dynamic_color", dynamicColor);
    animations = util::jbool(o, "animations", animations);
    showClock = util::jbool(o, "show_clock", showClock);
    leftHanded = util::jbool(o, "left_handed", leftHanded);
    lyricsSize = (int)util::jint(o, "lyrics_size", lyricsSize);
    lyricsPreferSynced = util::jbool(o, "lyrics_prefer_synced", lyricsPreferSynced);
    lyricsPrefetch = util::jbool(o, "lyrics_prefetch", lyricsPrefetch);
    lyricsOffsetMs = (int)util::jint(o, "lyrics_offset_ms", lyricsOffsetMs);
    lyricsDimPast = util::jbool(o, "lyrics_dim_past", lyricsDimPast);
    lyricsWordSync = util::jbool(o, "lyrics_word_sync", lyricsWordSync);
    lyricsBoldFont = util::jbool(o, "lyrics_bold_font", lyricsBoldFont);
    lastDeviceId = util::jstr(o, "last_device_id");
    volumeStep = (int)util::jint(o, "volume_step", volumeStep);
    keymap = util::jstr(o, "keymap");
    if (lyricsSize < 0 || lyricsSize > 2) lyricsSize = 1;
    if (volumeStep < 1 || volumeStep > 25) volumeStep = 5;
    if (lyricsOffsetMs < -5000 || lyricsOffsetMs > 5000) lyricsOffsetMs = 0;
}

void Settings::save() const
{
    json_object* o = json_object_new_object();
    json_object_object_add(o, "accent", json_object_new_int(accent));
    json_object_object_add(o, "dynamic_color", json_object_new_boolean(dynamicColor));
    json_object_object_add(o, "animations", json_object_new_boolean(animations));
    json_object_object_add(o, "show_clock", json_object_new_boolean(showClock));
    json_object_object_add(o, "left_handed", json_object_new_boolean(leftHanded));
    json_object_object_add(o, "lyrics_size", json_object_new_int(lyricsSize));
    json_object_object_add(o, "lyrics_prefer_synced", json_object_new_boolean(lyricsPreferSynced));
    json_object_object_add(o, "lyrics_prefetch", json_object_new_boolean(lyricsPrefetch));
    json_object_object_add(o, "lyrics_offset_ms", json_object_new_int(lyricsOffsetMs));
    json_object_object_add(o, "lyrics_dim_past", json_object_new_boolean(lyricsDimPast));
    json_object_object_add(o, "lyrics_word_sync", json_object_new_boolean(lyricsWordSync));
    json_object_object_add(o, "lyrics_bold_font", json_object_new_boolean(lyricsBoldFont));
    json_object_object_add(o, "last_device_id", json_object_new_string(lastDeviceId.c_str()));
    json_object_object_add(o, "volume_step", json_object_new_int(volumeStep));
    json_object_object_add(o, "keymap", json_object_new_string(keymap.c_str()));
    util::writeFileAtomic(paths::settings(), json_object_to_json_string_ext(o, JSON_C_TO_STRING_PRETTY));
    json_object_put(o);
}

SearchHistory& SearchHistory::get()
{
    static SearchHistory h;
    return h;
}

void SearchHistory::load()
{
    items_.clear();
    std::string raw;
    if (!util::readFile(paths::searchHistory(), raw, 64 * 1024)) return;
    util::Json j(util::jparse(raw));
    for (size_t i = 0; i < util::jlen(j.get()) && items_.size() < 20; i++) {
        json_object* s = util::jat(j.get(), i);
        if (s && json_object_is_type(s, json_type_string)) items_.push_back(json_object_get_string(s));
    }
}

void SearchHistory::save() const
{
    json_object* a = json_object_new_array();
    for (auto& s : items_) json_object_array_add(a, json_object_new_string(s.c_str()));
    util::writeFileAtomic(paths::searchHistory(), json_object_to_json_string_ext(a, JSON_C_TO_STRING_PLAIN));
    json_object_put(a);
}

void SearchHistory::add(const std::string& q)
{
    std::string t = util::trim(q);
    if (t.empty()) return;
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [&](const std::string& s) { return util::toLower(s) == util::toLower(t); }),
                 items_.end());
    items_.insert(items_.begin(), t);
    if (items_.size() > 20) items_.resize(20);
    save();
}

void SearchHistory::remove(const std::string& q)
{
    items_.erase(std::remove(items_.begin(), items_.end(), q), items_.end());
    save();
}

void SearchHistory::clear()
{
    items_.clear();
    save();
}
