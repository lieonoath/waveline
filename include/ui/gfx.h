// Waveline - rendering toolkit on citro2d: theme, text, shapes, vector icons
#pragma once

#include <citro2d.h>

#include <cstdint>
#include <string>
#include <vector>

namespace art { struct Image; }

namespace ui {

constexpr int TOP_W = 400, BOT_W = 320, SCREEN_H = 240;

// ---- colours -----------------------------------------------------------------------
inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) { return C2D_Color32(r, g, b, a); }
uint32_t withAlpha(uint32_t c, float a);          // multiply alpha
uint32_t mix(uint32_t a, uint32_t b, float t);    // linear blend
uint32_t darken(uint32_t c, float f);             // f in 0..1 (0 = black)

struct Accent { const char* name; uint32_t a, b; };   // gradient pair
extern const Accent kAccents[];
extern const int kAccentCount;

struct Theme {
    uint32_t bg, bg2, surface, surface2, surfaceHi, divider;
    uint32_t text, textDim, textFaint;
    uint32_t accent, accent2, onAccent;
    uint32_t danger, success, warning;
};
Theme& theme();
void applyAccent(int index);
// Artwork-driven tint for backgrounds (eases towards target each frame).
void setDynamicTint(uint32_t c);
uint32_t dynamicTint();
void tickTheme(float dt);

// ---- text ---------------------------------------------------------------------------
enum TextSize { XS = 0, S, M, L, XL, XXL };
float textScale(TextSize s);
float lineHeight(TextSize s);

enum Align { Left = 0, Center = 1, Right = 2 };

// Draws text with optional width limit (ellipsized). Returns the drawn width.
float text(const std::string& s, float x, float y, TextSize size, uint32_t color, Align align = Left,
           float maxW = 0);
float textScaled(const std::string& s, float x, float y, float scale, uint32_t color, Align align = Left,
                 float maxW = 0);
float textWidth(const std::string& s, TextSize size);
float textWidthScaled(const std::string& s, float scale);
// The bold lyrics font. While a LyricsFont is alive (and `on`), all text calls draw and
// measure with it at the same sizes as the system font. It holds Latin letters only, so
// check lyricsFontCovers() first: other scripts stay on the system font.
bool lyricsFontCovers(const std::string& s);
struct LyricsFont {
    explicit LyricsFont(bool on);
    ~LyricsFont();
    LyricsFont(const LyricsFont&) = delete;
    LyricsFont& operator=(const LyricsFont&) = delete;
private:
    C2D_Font prev_;
};

// Word-wrap into at most maxLines lines; returns the lines (cached).
const std::vector<std::string>& wrap(const std::string& s, float scale, float maxW, int maxLines = 0);

// ---- shapes ---------------------------------------------------------------------------
void rect(float x, float y, float w, float h, uint32_t c);
void rectGrad(float x, float y, float w, float h, uint32_t top, uint32_t bottom);
void rectGradH(float x, float y, float w, float h, uint32_t left, uint32_t right);
void rrect(float x, float y, float w, float h, float r, uint32_t c);
void pill(float x, float y, float w, float h, uint32_t c);
void circle(float cx, float cy, float r, uint32_t c);
void ring(float cx, float cy, float r, float thickness, uint32_t c, float startA = 0, float sweep = 6.2832f);
void line(float x0, float y0, float x1, float y1, float w, uint32_t c);
void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c);
void shadow(float x, float y, float w, float h, float spread, float alpha = 0.5f);
void spinner(float cx, float cy, float r, uint32_t c);

// ---- images -----------------------------------------------------------------------------
// Draws artwork (or a placeholder when null) into the given square.
void artwork(const art::Image* img, float x, float y, float size, float alpha = 1.f, const std::string& seed = "");
void placeholderArt(float x, float y, float size, const std::string& seed, float alpha = 1.f);

// ---- icons --------------------------------------------------------------------------------
enum class Icon {
    Play, Pause, Next, Prev, Search, Home, Library, Lyrics, Queue, Devices, Settings,
    Heart, HeartFill, Shuffle, Repeat, RepeatOne, Volume, VolumeMute, Back, Chevron, ChevronDown,
    Plus, More, Check, Wifi, WifiOff, Album, Artist, Playlist, Clock, Refresh, SdCard, Close,
    Phone, Computer, Speaker, Tv, Note, Info, User, Filter, Logout, Gamepad, Palette, Trash,
};
void icon(Icon i, float cx, float cy, float size, uint32_t c);

// ---- frame management ----------------------------------------------------------------------
bool init();
void exit();
void beginFrame();
void beginTop();
void beginBottom();
void endFrame();
float time();              // seconds since start, for animations
uint64_t frameCount();

// Translation applied to subsequent draws on the current target.
void pushOffset(float dx, float dy);
void popOffset();

} // namespace ui
