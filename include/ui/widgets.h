// Waveline - reusable widgets: kinetic lists, headers, buttons, sliders
#pragma once

#include "input/controls.h"
#include "ui/gfx.h"
#include "artwork/cache.h"

#include <functional>
#include <string>
#include <vector>

namespace ui {

constexpr float HEADER_H = 30;
constexpr float MINI_H = 38;

// ---- kinetic scrolling list -------------------------------------------------------------
struct ListView {
    float x = 0, y = HEADER_H, w = BOT_W, h = SCREEN_H - HEADER_H - MINI_H;
    float rowH = 40;
    float headerH = 0;        // scrolling content above the first row
    float footerH = 0;        // scrolling content after the last row (e.g. "load more")
    int count = 0;
    int sel = 0;
    float scroll = 0;
    float vel = 0;
    bool focus = false;       // highlight selection (after D-pad use)

    struct Event {
        int tapped = -1;          // row tapped
        float tapX = 0;           // x within the row (for per-row buttons)
        int longPressed = -1;
        int activated = -1;       // Select action on the highlighted row
        bool headerTapped = false;
        float headerTapX = 0, headerTapY = 0;  // relative to header origin
        bool footerTapped = false;
    };

    Event update(input::State& in, float dt, bool keys = true);
    void draw(const std::function<void(int i, float rx, float ry, float rw, float rh, bool selected)>& row,
              const std::function<void(float hx, float hy)>& header = nullptr,
              const std::function<void(float fx, float fy)>& footer = nullptr);
    void ensureVisible(int index);
    float maxScroll() const;
    bool nearEnd(int rows = 4) const;
    void reset() { scroll = 0; vel = 0; sel = 0; }
    float rowY(int i) const { return y + headerH + i * rowH - scroll; }

private:
    bool dragging_ = false;
    float dragStartScroll_ = 0;
    float lastTouchY_ = 0;
    bool touchInside_ = false;
};

// ---- chrome -------------------------------------------------------------------------------------
// Bottom-screen header bar. Returns true when the back chevron was tapped.
bool header(const std::string& title, bool back, input::State* in = nullptr, const std::string& subtitle = "");
// Right-aligned header icon buttons (drawn and hit-tested). index 0 is rightmost.
bool headerButton(int index, Icon icon, input::State* in, bool active = false);
void statusBarTop();   // clock, Wi-Fi and battery on the top screen
void backdropTop();    // gradient backdrop tinted by the artwork
void backdropBottom();

// ---- controls --------------------------------------------------------------------------------
// Circular icon button with press feedback. Returns true on tap.
bool iconButton(Icon icon, float cx, float cy, float r, input::State* in, uint32_t bg, uint32_t fg,
                bool enabled = true, float iconScale = 0.9f);
// Rounded text button. Returns true on tap.
bool button(const std::string& label, float x, float y, float w, float h, input::State* in, bool primary = true,
            Icon ic = Icon::Close, bool withIcon = false);
// Horizontal slider; returns true while being dragged, value in 0..1.
bool slider(float x, float y, float w, float& value, input::State* in, uint32_t fill, bool enabled = true,
            bool* released = nullptr);
void toggle(float x, float y, bool on);
// Segmented tabs; returns the tapped index or -1.
int tabs(const std::vector<std::string>& labels, int active, float x, float y, float w, float h,
         input::State* in);
void progressBar(float x, float y, float w, float h, float frac, uint32_t fill, uint32_t track);
void equalizer(float x, float y, float h, bool playing, uint32_t c);
void emptyState(Icon ic, const std::string& title, const std::string& body, float cy = 130);
void loadingState(const std::string& label, float cy = 130);
// Draws `text` as a QR code (white quiet zone included) in a size x size square.
// Returns false if the text is too long to encode.
bool qrCode(const std::string& text, float x, float y, float size);

// ---- composite views ------------------------------------------------------------------------------
// Mini player bar at the bottom of the touch screen. Returns true when tapped (open player).
bool miniPlayer(input::State* in);
// Top-screen Now Playing hero (artwork, metadata, progress, device).
void nowPlayingTop(bool large);

// Top-screen detail panel for the item highlighted in a list.
void detailTop(const std::string& artUrl, const std::string& seed, const std::string& kicker,
               const std::string& title, const std::vector<std::string>& lines, bool roundArt = false);

// System software keyboard (blocks while open). Suggestions feed predictive input.
bool keyboard(const std::string& hint, std::string& inout, const std::vector<std::string>& suggestions = {},
              const char* okLabel = "Search");

// Standard list rows
void trackRow(float x, float y, float w, float h, const std::string& title, const std::string& sub,
              const std::string& artUrl, bool selected, bool playing, const std::string& right = "",
              bool moreButton = true, bool roundArt = false);
void menuRow(float x, float y, float w, float h, Icon ic, const std::string& label, const std::string& value,
             bool selected, bool chevron = true);

} // namespace ui
