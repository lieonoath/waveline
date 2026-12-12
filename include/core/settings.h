// Waveline - persisted preferences and search history
#pragma once

#include <string>
#include <vector>

struct Settings {
    // Interface
    int  accent = 0;              // index into ui::kAccents
    bool dynamicColor = true;     // tint backgrounds from album artwork
    bool animations = true;
    bool showClock = true;
    bool leftHanded = false;      // mirror the mini player
    // Lyrics
    int  lyricsSize = 1;          // 0 small, 1 medium, 2 large
    bool lyricsPreferSynced = true;
    bool lyricsPrefetch = true;   // fetch lyrics when a track starts
    int  lyricsOffsetMs = 0;      // + shows lines later
    bool lyricsDimPast = true;
    bool lyricsWordSync = true;   // light up each word as it's sung (else whole lines)
    bool lyricsBoldFont = true;   // Inter Display Bold for the big lyrics view
    // Playback
    std::string lastDeviceId;     // used to auto-resume when nothing is active
    int  volumeStep = 5;
    // Controls
    std::string keymap;           // input::Controls::serialize()

    static Settings& get();
    void load();
    void save() const;
};

class SearchHistory {
public:
    static SearchHistory& get();
    void load();
    void add(const std::string& q);
    void remove(const std::string& q);
    void clear();
    const std::vector<std::string>& items() const { return items_; }
private:
    void save() const;
    std::vector<std::string> items_;
};
