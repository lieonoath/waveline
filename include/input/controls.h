// Waveline - remappable button actions and per-frame input state
#pragma once

#include <cstdint>
#include <string>

namespace input {

enum class Action : int {
    Select = 0,   // A: select / play-pause on the player
    Back,         // B
    Search,       // X
    Lyrics,       // Y
    PrevTrack,    // L
    NextTrack,    // R
    QuickMenu,    // START
    Settings,     // SELECT
    VolumeDown,   // ZL (New 3DS)
    VolumeUp,     // ZR (New 3DS)
    PlayPause,    // unbound by default
    Count
};

const char* actionName(Action a);
const char* keyName(uint32_t key);             // "A", "L", "START"...
uint32_t defaultBinding(Action a);
bool isRemappableKey(uint32_t key);

struct Touch {
    bool down = false;      // touching this frame
    bool pressed = false;   // touch started this frame
    bool released = false;  // touch ended this frame
    int x = 0, y = 0;       // current (or last, when released)
    int startX = 0, startY = 0;
    uint64_t startMs = 0;
    bool moved = false;     // drifted far enough to be a drag
    bool tap = false;       // released without moving, short press
    bool longPress = false; // held still > 500 ms (fires once)
    bool longFired = false;
};

struct State {
    uint32_t down = 0, held = 0, up = 0;   // raw keys
    uint32_t repeat = 0;                   // down + auto-repeat for held d-pad/circle
    uint32_t actionsDown = 0;              // bitmask of Action
    Touch touch;
    int circleX = 0, circleY = 0;          // circle pad -156..156
    int cstickX = 0, cstickY = 0;          // C-stick (New 3DS)
    bool consumed = false;                 // set by overlays to stop propagation

    bool action(Action a) const { return !consumed && (actionsDown & (1u << (int)a)); }
    bool key(uint32_t k) const { return !consumed && (down & k); }
    bool keyRepeat(uint32_t k) const { return !consumed && (repeat & k); }
    // Hit-test the tap that just completed.
    bool tapIn(int x, int y, int w, int h) const;
    bool pressIn(int x, int y, int w, int h) const;   // touch started inside
    bool heldIn(int x, int y, int w, int h) const;    // still touching inside, not dragging
};

class Controls {
public:
    static Controls& get();
    void scan(State& s);                    // read HID, fill State
    uint32_t binding(Action a) const { return map_[(int)a]; }
    void bind(Action a, uint32_t key);      // swaps with any action already using key
    void resetDefaults();
    std::string serialize() const;          // "A,B,X,..." key names
    void deserialize(const std::string& s);
private:
    Controls();
    uint32_t map_[(int)Action::Count];
    Touch touch_;
    uint32_t repeatStart_ = 0;
    uint64_t heldSinceMs_ = 0, lastRepeatMs_ = 0;
};

} // namespace input
