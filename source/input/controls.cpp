// Waveline - remappable button actions and per-frame input state
#include "input/controls.h"
#include "core/util.h"

#include <3ds.h>
#include <cstdlib>

namespace input {

namespace {

struct KeyInfo { uint32_t key; const char* name; };
const KeyInfo kKeys[] = {
    {KEY_A, "A"}, {KEY_B, "B"}, {KEY_X, "X"}, {KEY_Y, "Y"},
    {KEY_L, "L"}, {KEY_R, "R"}, {KEY_ZL, "ZL"}, {KEY_ZR, "ZR"},
    {KEY_START, "START"}, {KEY_SELECT, "SELECT"},
};

const uint32_t kDirKeys = KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT |
                          KEY_CPAD_UP | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT;

} // namespace

const char* actionName(Action a)
{
    switch (a) {
    case Action::Select: return "Select / Play-Pause";
    case Action::Back: return "Back";
    case Action::Search: return "Search";
    case Action::Lyrics: return "Lyrics";
    case Action::PrevTrack: return "Previous track";
    case Action::NextTrack: return "Next track";
    case Action::QuickMenu: return "Quick menu";
    case Action::Settings: return "Settings";
    case Action::VolumeDown: return "Volume down";
    case Action::VolumeUp: return "Volume up";
    case Action::PlayPause: return "Play / Pause (global)";
    default: return "?";
    }
}

const char* keyName(uint32_t key)
{
    if (!key) return "None";
    for (auto& k : kKeys)
        if (k.key == key) return k.name;
    return "?";
}

bool isRemappableKey(uint32_t key)
{
    for (auto& k : kKeys)
        if (k.key == key) return true;
    return false;
}

uint32_t defaultBinding(Action a)
{
    switch (a) {
    case Action::Select: return KEY_A;
    case Action::Back: return KEY_B;
    case Action::Search: return KEY_X;
    case Action::Lyrics: return KEY_Y;
    case Action::PrevTrack: return KEY_L;
    case Action::NextTrack: return KEY_R;
    case Action::QuickMenu: return KEY_START;
    case Action::Settings: return KEY_SELECT;
    case Action::VolumeDown: return KEY_ZL;
    case Action::VolumeUp: return KEY_ZR;
    default: return 0;
    }
}

bool State::tapIn(int x, int y, int w, int h) const
{
    return !consumed && touch.tap && touch.x >= x && touch.x < x + w && touch.y >= y && touch.y < y + h &&
           touch.startX >= x && touch.startX < x + w && touch.startY >= y && touch.startY < y + h;
}

bool State::pressIn(int x, int y, int w, int h) const
{
    return !consumed && touch.pressed && touch.x >= x && touch.x < x + w && touch.y >= y && touch.y < y + h;
}

bool State::heldIn(int x, int y, int w, int h) const
{
    return !consumed && touch.down && !touch.moved && touch.startX >= x && touch.startX < x + w &&
           touch.startY >= y && touch.startY < y + h;
}

Controls& Controls::get()
{
    static Controls c;
    return c;
}

Controls::Controls() { resetDefaults(); }

void Controls::resetDefaults()
{
    for (int i = 0; i < (int)Action::Count; i++) map_[i] = defaultBinding((Action)i);
}

void Controls::bind(Action a, uint32_t key)
{
    if (key && !isRemappableKey(key)) return;
    for (int i = 0; i < (int)Action::Count; i++)
        if (i != (int)a && key && map_[i] == key) map_[i] = map_[(int)a];   // swap
    map_[(int)a] = key;
}

std::string Controls::serialize() const
{
    std::string s;
    for (int i = 0; i < (int)Action::Count; i++) {
        if (i) s += ',';
        s += map_[i] ? keyName(map_[i]) : "None";
    }
    return s;
}

void Controls::deserialize(const std::string& s)
{
    auto parts = util::split(s, ',');
    if ((int)parts.size() != (int)Action::Count) return;
    uint32_t m[(int)Action::Count];
    for (int i = 0; i < (int)Action::Count; i++) {
        m[i] = 0;
        for (auto& k : kKeys)
            if (parts[i] == k.name) m[i] = k.key;
        // Back and Select must always be reachable.
        if (!m[i] && (i == (int)Action::Back || i == (int)Action::Select)) return;
    }
    for (int i = 0; i < (int)Action::Count; i++) map_[i] = m[i];
}

void Controls::scan(State& s)
{
    hidScanInput();
    s = State();
    s.down = hidKeysDown();
    s.held = hidKeysHeld();
    s.up = hidKeysUp();

    circlePosition cp;
    hidCircleRead(&cp);
    s.circleX = cp.dx;
    s.circleY = cp.dy;
    circlePosition cs;
    hidCstickRead(&cs);
    s.cstickX = cs.dx;
    s.cstickY = cs.dy;

    // Auto-repeat for directional keys: 350 ms delay, then every 70 ms.
    uint64_t now = util::nowMs();
    s.repeat = s.down & kDirKeys;
    uint32_t heldDir = s.held & kDirKeys;
    if (s.down & kDirKeys) { heldSinceMs_ = now; lastRepeatMs_ = now; repeatStart_ = heldDir; }
    else if (heldDir && heldDir == repeatStart_ && now - heldSinceMs_ > 350 && now - lastRepeatMs_ > 70) {
        s.repeat |= heldDir;
        lastRepeatMs_ = now;
    }
    if (!heldDir) repeatStart_ = 0;

    for (int i = 0; i < (int)Action::Count; i++)
        if (map_[i] && (s.down & map_[i])) s.actionsDown |= 1u << i;

    // Touch gesture tracking
    touchPosition tp;
    hidTouchRead(&tp);
    Touch& t = touch_;
    t.pressed = t.released = t.tap = t.longPress = false;
    if (s.held & KEY_TOUCH) {
        if (s.down & KEY_TOUCH) {
            t.startX = tp.px;
            t.startY = tp.py;
            t.startMs = now;
            t.moved = false;
            t.longFired = false;
            t.pressed = true;
        }
        t.down = true;
        t.x = tp.px;
        t.y = tp.py;
        if (abs(t.x - t.startX) > 8 || abs(t.y - t.startY) > 8) t.moved = true;
        if (!t.moved && !t.longFired && now - t.startMs > 500) { t.longPress = true; t.longFired = true; }
    } else if (t.down) {
        t.down = false;
        t.released = true;
        t.tap = !t.moved && !t.longFired;
    }
    s.touch = t;
}

} // namespace input
