// Waveline - rendering toolkit on citro2d
#include "ui/gfx.h"

#include "artwork/cache.h"
#include "core/util.h"

#include <cmath>
#include <unordered_map>
#include <vector>

namespace ui {

namespace {

C3D_RenderTarget* g_top = nullptr;
C3D_RenderTarget* g_bot = nullptr;
C2D_TextBuf g_textBuf = nullptr;      // per-frame draw buffer
C2D_TextBuf g_measureBuf = nullptr;   // scratch for measuring
uint64_t g_startMs = 0;
uint64_t g_frames = 0;
std::vector<C3D_Mtx> g_viewStack;
const float Z = 0.5f;

std::unordered_map<std::string, float> g_widthCache;
std::unordered_map<std::string, std::string> g_ellipsisCache;
std::unordered_map<std::string, std::vector<std::string>> g_wrapCache;

// Lyrics font (Inter Display Bold, Latin only). While active, every text call uses it, scaled
// so its line height matches the system font: callers keep the same sizes.
C2D_Font g_lyricsFont = nullptr;
C2D_Font g_font = nullptr;      // active font; nullptr = system font
float g_fontFix = 1.f;
std::unordered_map<std::string, bool> g_coverCache;

inline std::string fontKey() { return g_font ? "F|" : ""; }

Theme g_theme;
uint32_t g_tint = 0, g_tintTarget = 0;

const float kScales[] = {0.40f, 0.46f, 0.53f, 0.62f, 0.78f, 1.0f};

float measure(const std::string& s, float scale)
{
    if (s.empty()) return 0;
    std::string key = fontKey() + std::to_string((int)(scale * 1000)) + "|" + s;
    auto it = g_widthCache.find(key);
    if (it != g_widthCache.end()) return it->second;
    if (g_widthCache.size() > 3000) g_widthCache.clear();
    C2D_TextBufClear(g_measureBuf);
    C2D_Text t;
    C2D_TextFontParse(&t, g_font, g_measureBuf, s.c_str());
    float w = 0, h = 0;
    float sc = g_font ? scale * g_fontFix : scale;
    C2D_TextGetDimensions(&t, sc, sc, &w, &h);
    g_widthCache[key] = w;
    return w;
}

const std::string& ellipsize(const std::string& s, float scale, float maxW)
{
    std::string key = fontKey() + std::to_string((int)(scale * 1000)) + "|" + std::to_string((int)maxW) + "|" + s;
    auto it = g_ellipsisCache.find(key);
    if (it != g_ellipsisCache.end()) return it->second;
    if (g_ellipsisCache.size() > 2000) g_ellipsisCache.clear();
    std::string out = s;
    if (measure(s, scale) > maxW) {
        const std::string dots = "\xE2\x80\xA6";  // …
        // Binary search on code point boundaries for the longest prefix that fits.
        std::vector<size_t> cuts;
        for (size_t i = 0; i < s.size(); i = util::utf8Next(s, i)) cuts.push_back(i);
        int lo = 0, hi = (int)cuts.size() - 1, best = 0;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            std::string cand = util::trim(s.substr(0, cuts[mid])) + dots;
            if (measure(cand, scale) <= maxW) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        out = util::trim(s.substr(0, cuts[best])) + dots;
    }
    return g_ellipsisCache[key] = out;
}

uint8_t chan(uint32_t c, int i) { return (uint8_t)((c >> (i * 8)) & 0xFF); }

} // namespace

// ---- colours ---------------------------------------------------------------------------
uint32_t withAlpha(uint32_t c, float a)
{
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    return (c & 0x00FFFFFF) | ((uint32_t)(chan(c, 3) * a) << 24);
}

uint32_t mix(uint32_t a, uint32_t b, float t)
{
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    uint32_t o = 0;
    for (int i = 0; i < 4; i++) {
        float v = chan(a, i) + (chan(b, i) - chan(a, i)) * t;
        o |= (uint32_t)(v + 0.5f) << (i * 8);
    }
    return o;
}

uint32_t darken(uint32_t c, float f)
{
    return rgba((uint8_t)(chan(c, 0) * f), (uint8_t)(chan(c, 1) * f), (uint8_t)(chan(c, 2) * f), chan(c, 3));
}

const Accent kAccents[] = {
    {"Coral",   C2D_Color32(255, 92, 122, 255), C2D_Color32(124, 92, 255, 255)},
    {"Violet",  C2D_Color32(150, 110, 255, 255), C2D_Color32(80, 160, 255, 255)},
    {"Mint",    C2D_Color32(64, 224, 170, 255), C2D_Color32(40, 150, 255, 255)},
    {"Amber",   C2D_Color32(255, 176, 64, 255), C2D_Color32(255, 92, 122, 255)},
    {"Sky",     C2D_Color32(80, 190, 255, 255), C2D_Color32(140, 110, 255, 255)},
    {"Rose",    C2D_Color32(255, 120, 190, 255), C2D_Color32(255, 170, 90, 255)},
};
const int kAccentCount = sizeof(kAccents) / sizeof(kAccents[0]);

Theme& theme() { return g_theme; }

void applyAccent(int index)
{
    if (index < 0 || index >= kAccentCount) index = 0;
    Theme& t = g_theme;
    t.bg = rgba(11, 11, 17);
    t.bg2 = rgba(17, 17, 26);
    t.surface = rgba(26, 26, 38);
    t.surface2 = rgba(36, 36, 52);
    t.surfaceHi = rgba(50, 50, 72);
    t.divider = rgba(255, 255, 255, 18);
    t.text = rgba(244, 244, 250);
    t.textDim = rgba(170, 170, 190);
    t.textFaint = rgba(110, 110, 132);
    t.accent = kAccents[index].a;
    t.accent2 = kAccents[index].b;
    t.onAccent = rgba(255, 255, 255);
    t.danger = rgba(255, 86, 86);
    t.success = rgba(70, 220, 140);
    t.warning = rgba(255, 190, 70);
    if (!g_tint) g_tint = g_tintTarget = darken(t.accent2, 0.35f);
}

void setDynamicTint(uint32_t c) { g_tintTarget = c; }
uint32_t dynamicTint() { return g_tint; }

void tickTheme(float dt)
{
    g_tint = mix(g_tint, g_tintTarget, dt * 3.0f);
}

// ---- text ---------------------------------------------------------------------------------
float textScale(TextSize s) { return kScales[(int)s]; }

float lineHeight(TextSize s)
{
    return fontGetInfo(nullptr)->lineFeed * kScales[(int)s];
}

float textScaled(const std::string& s, float x, float y, float scale, uint32_t color, Align align, float maxW)
{
    if (s.empty()) return 0;
    const std::string& str = maxW > 0 ? ellipsize(s, scale, maxW) : s;
    float w = measure(str, scale);
    if (align == Center) x -= w / 2;
    else if (align == Right) x -= w;
    C2D_Text t;
    C2D_TextFontParse(&t, g_font, g_textBuf, str.c_str());
    C2D_TextOptimize(&t);
    float sc = g_font ? scale * g_fontFix : scale;
    C2D_DrawText(&t, C2D_WithColor, x, y, Z, sc, sc, color);
    return w;
}

float text(const std::string& s, float x, float y, TextSize size, uint32_t color, Align align, float maxW)
{
    return textScaled(s, x, y, kScales[(int)size], color, align, maxW);
}

float textWidth(const std::string& s, TextSize size) { return measure(s, kScales[(int)size]); }
float textWidthScaled(const std::string& s, float scale) { return measure(s, scale); }

bool lyricsFontCovers(const std::string& s)
{
    if (!g_lyricsFont) return false;
    auto it = g_coverCache.find(s);
    if (it != g_coverCache.end()) return it->second;
    if (g_coverCache.size() > 1000) g_coverCache.clear();
    int missing = C2D_FontGetInfo(g_lyricsFont)->alterCharIndex;
    bool ok = true;
    for (size_t i = 0; i < s.size() && ok;) {
        size_t n = util::utf8Next(s, i);
        // decode one UTF-8 code point
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra) cp = c & (0x3F >> extra);
        for (int k = 1; k <= extra && i + k < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        if (cp != ' ' && C2D_FontGlyphIndexFromCodePoint(g_lyricsFont, cp) == missing) ok = false;
        i = n;
    }
    return g_coverCache[s] = ok;
}

LyricsFont::LyricsFont(bool on) : prev_(g_font) { g_font = on && g_lyricsFont ? g_lyricsFont : nullptr; }
LyricsFont::~LyricsFont() { g_font = prev_; }

const std::vector<std::string>& wrap(const std::string& s, float scale, float maxW, int maxLines)
{
    std::string key = fontKey() + std::to_string((int)(scale * 1000)) + "|" + std::to_string((int)maxW) + "|" +
                      std::to_string(maxLines) + "|" + s;
    auto it = g_wrapCache.find(key);
    if (it != g_wrapCache.end()) return it->second;
    if (g_wrapCache.size() > 600) g_wrapCache.clear();

    std::vector<std::string> lines;
    std::string cur;
    auto words = util::split(s, ' ');
    for (size_t wi = 0; wi < words.size(); wi++) {
        const std::string& w = words[wi];
        std::string cand = cur.empty() ? w : cur + " " + w;
        if (measure(cand, scale) <= maxW || cur.empty()) {
            // A single word wider than the line: hard-break on code points.
            if (cur.empty() && measure(w, scale) > maxW) {
                std::string piece;
                for (size_t i = 0; i < w.size();) {
                    size_t n = util::utf8Next(w, i);
                    std::string next = piece + w.substr(i, n - i);
                    if (measure(next, scale) > maxW && !piece.empty()) {
                        lines.push_back(piece);
                        piece = w.substr(i, n - i);
                    } else {
                        piece = next;
                    }
                    i = n;
                }
                cur = piece;
            } else {
                cur = cand;
            }
        } else {
            lines.push_back(cur);
            cur = w;
        }
    }
    if (!cur.empty() || lines.empty()) lines.push_back(cur);
    if (maxLines > 0 && (int)lines.size() > maxLines) {
        std::string rest;
        for (size_t i = maxLines - 1; i < lines.size(); i++) rest += (rest.empty() ? "" : " ") + lines[i];
        lines.resize(maxLines);
        lines.back() = ellipsize(rest, scale, maxW);
    }
    return g_wrapCache[key] = lines;
}

// ---- shapes ---------------------------------------------------------------------------------
void rect(float x, float y, float w, float h, uint32_t c)
{
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectSolid(x, y, Z, w, h, c);
}

void rectGrad(float x, float y, float w, float h, uint32_t top, uint32_t bottom)
{
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectangle(x, y, Z, w, h, top, top, bottom, bottom);
}

void rectGradH(float x, float y, float w, float h, uint32_t left, uint32_t right)
{
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectangle(x, y, Z, w, h, left, right, left, right);
}

void circle(float cx, float cy, float r, uint32_t c)
{
    if (r <= 0) return;
    C2D_DrawCircleSolid(cx, cy, Z, r, c);
}

void rrect(float x, float y, float w, float h, float r, uint32_t c)
{
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 1) { rect(x, y, w, h, c); return; }
    // Corners overlap the rects; to avoid alpha double-blending, draw the
    // centre column full height and side strips without the corner squares.
    rect(x + r, y, w - 2 * r, h, c);
    rect(x, y + r, r, h - 2 * r, c);
    rect(x + w - r, y + r, r, h - 2 * r, c);
    // Quarter discs approximated with fans of triangles (no overlap).
    const int seg = 6;
    const float cxs[4] = {x + r, x + w - r, x + w - r, x + r};
    const float cys[4] = {y + r, y + r, y + h - r, y + h - r};
    const float start[4] = {3.14159f, 4.71239f, 0.0f, 1.5708f};
    for (int k = 0; k < 4; k++) {
        for (int i = 0; i < seg; i++) {
            float a0 = start[k] + 1.5708f * i / seg, a1 = start[k] + 1.5708f * (i + 1) / seg;
            tri(cxs[k], cys[k], cxs[k] + cosf(a0) * r, cys[k] + sinf(a0) * r, cxs[k] + cosf(a1) * r,
                cys[k] + sinf(a1) * r, c);
        }
    }
}

void pill(float x, float y, float w, float h, uint32_t c) { rrect(x, y, w, h, h / 2, c); }

void ring(float cx, float cy, float r, float t, uint32_t c, float startA, float sweep)
{
    int seg = (int)(fabsf(sweep) / 6.2832f * 28) + 4;
    float px = cx + cosf(startA) * r, py = cy + sinf(startA) * r;
    for (int i = 1; i <= seg; i++) {
        float a = startA + sweep * i / seg;
        float nx = cx + cosf(a) * r, ny = cy + sinf(a) * r;
        C2D_DrawLine(px, py, c, nx, ny, c, t, Z);
        px = nx;
        py = ny;
    }
}

void line(float x0, float y0, float x1, float y1, float w, uint32_t c) { C2D_DrawLine(x0, y0, c, x1, y1, c, w, Z); }

void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c)
{
    C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, Z);
}

void shadow(float x, float y, float w, float h, float spread, float alpha)
{
    uint32_t dark = rgba(0, 0, 0, (uint8_t)(alpha * 255));
    uint32_t clear = rgba(0, 0, 0, 0);
    // soft edges made of gradient strips + corner fades
    C2D_DrawRectangle(x, y + h, Z, w, spread, dark, dark, clear, clear);
    C2D_DrawRectangle(x, y - spread, Z, w, spread, clear, clear, dark, dark);
    C2D_DrawRectangle(x - spread, y, Z, spread, h, clear, dark, clear, dark);
    C2D_DrawRectangle(x + w, y, Z, spread, h, dark, clear, dark, clear);
    C2D_DrawRectangle(x - spread, y - spread, Z, spread, spread, clear, clear, clear, dark);
    C2D_DrawRectangle(x + w, y - spread, Z, spread, spread, clear, clear, dark, clear);
    C2D_DrawRectangle(x - spread, y + h, Z, spread, spread, clear, dark, clear, clear);
    C2D_DrawRectangle(x + w, y + h, Z, spread, spread, dark, clear, clear, clear);
}

void spinner(float cx, float cy, float r, uint32_t c)
{
    float t = time() * 5.0f;
    for (int i = 0; i < 8; i++) {
        float a = t + i * 0.785f;
        float alpha = (i + 1) / 8.0f;
        circle(cx + cosf(a) * r, cy + sinf(a) * r, r * 0.22f, withAlpha(c, alpha));
    }
}

// ---- images -------------------------------------------------------------------------------------
void placeholderArt(float x, float y, float size, const std::string& seed, float alpha)
{
    uint64_t h = util::fnv1a64(seed.empty() ? "x" : seed);
    uint32_t a = mix(theme().accent, rgba((h >> 8) & 0xFF, (h >> 16) & 0xFF, (h >> 24) & 0xFF), 0.45f);
    uint32_t b = darken(mix(theme().accent2, a, 0.3f), 0.45f);
    C2D_DrawRectangle(x, y, Z, size, size, withAlpha(a, alpha * 0.9f), withAlpha(b, alpha), withAlpha(b, alpha),
                      withAlpha(darken(b, 0.6f), alpha));
    icon(Icon::Note, x + size / 2, y + size / 2, size * 0.42f, withAlpha(rgba(255, 255, 255), alpha * 0.85f));
}

void artwork(const art::Image* img, float x, float y, float size, float alpha, const std::string& seed)
{
    if (!img) {
        placeholderArt(x, y, size, seed, alpha);
        return;
    }
    float fade = (float)((uint32_t)util::nowMs() - img->loadedAtMs) / 250.0f;
    if (fade < 1.0f) {
        placeholderArt(x, y, size, seed, alpha);
        alpha *= fade < 0 ? 0 : fade;
    }
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, alpha);
    float s = size / img->px;
    C2D_DrawImageAt(img->img, x, y, Z, &tint, s, s);
}

// ---- icons -------------------------------------------------------------------------------------------
static void strokeRect(float x, float y, float w, float h, float t, uint32_t c)
{
    rect(x, y, w, t, c);
    rect(x, y + h - t, w, t, c);
    rect(x, y + t, t, h - 2 * t, c);
    rect(x + w - t, y + t, t, h - 2 * t, c);
}

static void heartShape(float cx, float cy, float s, uint32_t c)
{
    float r = s * 0.26f;
    circle(cx - r * 0.95f, cy - s * 0.1f, r, c);
    circle(cx + r * 0.95f, cy - s * 0.1f, r, c);
    tri(cx - s * 0.49f, cy - s * 0.02f, cx + s * 0.49f, cy - s * 0.02f, cx, cy + s * 0.42f, c);
    rect(cx - r * 0.95f, cy - s * 0.2f, r * 1.9f, s * 0.2f, c);
}

void icon(Icon i, float cx, float cy, float s, uint32_t c)
{
    const float t = s * 0.11f > 1.4f ? s * 0.11f : 1.4f;  // stroke
    const float h = s / 2;
    switch (i) {
    case Icon::Play:
        tri(cx - s * 0.32f, cy - h, cx - s * 0.32f, cy + h, cx + s * 0.48f, cy, c);
        break;
    case Icon::Pause:
        rrect(cx - s * 0.38f, cy - h, s * 0.26f, s, s * 0.06f, c);
        rrect(cx + s * 0.12f, cy - h, s * 0.26f, s, s * 0.06f, c);
        break;
    case Icon::Next:
        tri(cx - s * 0.45f, cy - h * 0.85f, cx - s * 0.45f, cy + h * 0.85f, cx + s * 0.25f, cy, c);
        rect(cx + s * 0.25f, cy - h * 0.85f, s * 0.16f, s * 0.85f, c);
        break;
    case Icon::Prev:
        tri(cx + s * 0.45f, cy - h * 0.85f, cx + s * 0.45f, cy + h * 0.85f, cx - s * 0.25f, cy, c);
        rect(cx - s * 0.41f, cy - h * 0.85f, s * 0.16f, s * 0.85f, c);
        break;
    case Icon::Search:
        ring(cx - s * 0.08f, cy - s * 0.08f, s * 0.3f, t, c);
        line(cx + s * 0.14f, cy + s * 0.14f, cx + s * 0.44f, cy + s * 0.44f, t * 1.3f, c);
        break;
    case Icon::Home:
        tri(cx - h, cy - s * 0.02f, cx + h, cy - s * 0.02f, cx, cy - h, c);
        rect(cx - s * 0.36f, cy - s * 0.04f, s * 0.72f, s * 0.52f, c);
        break;
    case Icon::Library:
        rect(cx - s * 0.44f, cy - h, t * 1.2f, s, c);
        rect(cx - s * 0.18f, cy - h, t * 1.2f, s, c);
        line(cx + s * 0.08f, cy - h * 0.9f, cx + s * 0.38f, cy + h, t * 1.2f, c);
        break;
    case Icon::Lyrics:  // microphone
        rrect(cx - s * 0.17f, cy - h, s * 0.34f, s * 0.6f, s * 0.17f, c);
        ring(cx, cy + s * 0.02f, s * 0.3f, t * 0.8f, c, 0.2f, 2.74f);
        line(cx, cy + s * 0.32f, cx, cy + h, t, c);
        line(cx - s * 0.2f, cy + h, cx + s * 0.2f, cy + h, t, c);
        break;
    case Icon::Queue:
        for (int k = 0; k < 3; k++) rect(cx - h, cy - s * 0.38f + k * s * 0.3f, s * 0.62f, t, c);
        tri(cx + s * 0.2f, cy + s * 0.06f, cx + s * 0.2f, cy + s * 0.46f, cx + h, cy + s * 0.26f, c);
        break;
    case Icon::Devices:
    case Icon::Speaker:
        strokeRect(cx - s * 0.32f, cy - h, s * 0.64f, s, t, c);
        ring(cx, cy + s * 0.12f, s * 0.17f, t, c);
        circle(cx, cy - s * 0.27f, s * 0.06f, c);
        break;
    case Icon::Settings: {
        ring(cx, cy, s * 0.24f, t * 1.3f, c);
        for (int k = 0; k < 8; k++) {
            float a = k * 0.785f;
            line(cx + cosf(a) * s * 0.3f, cy + sinf(a) * s * 0.3f, cx + cosf(a) * s * 0.48f,
                 cy + sinf(a) * s * 0.48f, t * 1.6f, c);
        }
        break;
    }
    case Icon::HeartFill:
        heartShape(cx, cy, s, c);
        break;
    case Icon::Heart: {
        float r = s * 0.24f;
        ring(cx - r, cy - s * 0.12f, r, t, c, 2.3f, 3.6f);
        ring(cx + r, cy - s * 0.12f, r, t, c, 3.5f, 3.6f);
        line(cx - s * 0.45f, cy - s * 0.02f, cx, cy + s * 0.42f, t, c);
        line(cx + s * 0.45f, cy - s * 0.02f, cx, cy + s * 0.42f, t, c);
        break;
    }
    case Icon::Shuffle:
        line(cx - h, cy - s * 0.3f, cx + s * 0.3f, cy + s * 0.3f, t, c);
        line(cx - h, cy + s * 0.3f, cx + s * 0.3f, cy - s * 0.3f, t, c);
        tri(cx + s * 0.22f, cy - s * 0.48f, cx + s * 0.22f, cy - s * 0.12f, cx + h, cy - s * 0.3f, c);
        tri(cx + s * 0.22f, cy + s * 0.12f, cx + s * 0.22f, cy + s * 0.48f, cx + h, cy + s * 0.3f, c);
        break;
    case Icon::Repeat:
    case Icon::RepeatOne:
        line(cx - s * 0.4f, cy - s * 0.22f, cx + s * 0.3f, cy - s * 0.22f, t, c);
        line(cx - s * 0.3f, cy + s * 0.22f, cx + s * 0.4f, cy + s * 0.22f, t, c);
        line(cx - s * 0.42f, cy - s * 0.24f, cx - s * 0.42f, cy + s * 0.05f, t, c);
        line(cx + s * 0.42f, cy + s * 0.24f, cx + s * 0.42f, cy - s * 0.05f, t, c);
        tri(cx + s * 0.22f, cy - s * 0.42f, cx + s * 0.22f, cy - s * 0.02f, cx + h, cy - s * 0.22f, c);
        tri(cx - s * 0.22f, cy + s * 0.02f, cx - s * 0.22f, cy + s * 0.42f, cx - h, cy + s * 0.22f, c);
        if (i == Icon::RepeatOne) circle(cx, cy, s * 0.13f, c);
        break;
    case Icon::Volume:
    case Icon::VolumeMute:
        rect(cx - h, cy - s * 0.16f, s * 0.2f, s * 0.32f, c);
        tri(cx - s * 0.32f, cy - s * 0.16f, cx - s * 0.32f, cy + s * 0.16f, cx - s * 0.02f, cy - h * 0.85f, c);
        tri(cx - s * 0.32f, cy + s * 0.16f, cx - s * 0.02f, cy + h * 0.85f, cx - s * 0.02f, cy - h * 0.85f, c);
        if (i == Icon::Volume) {
            ring(cx, cy, s * 0.24f, t * 0.9f, c, -0.8f, 1.6f);
            ring(cx, cy, s * 0.42f, t * 0.9f, c, -0.8f, 1.6f);
        } else {
            line(cx + s * 0.12f, cy - s * 0.18f, cx + s * 0.46f, cy + s * 0.18f, t, c);
            line(cx + s * 0.12f, cy + s * 0.18f, cx + s * 0.46f, cy - s * 0.18f, t, c);
        }
        break;
    case Icon::Back:
        line(cx + s * 0.15f, cy - s * 0.4f, cx - s * 0.25f, cy, t * 1.3f, c);
        line(cx - s * 0.25f, cy, cx + s * 0.15f, cy + s * 0.4f, t * 1.3f, c);
        break;
    case Icon::Chevron:
        line(cx - s * 0.15f, cy - s * 0.4f, cx + s * 0.25f, cy, t * 1.3f, c);
        line(cx + s * 0.25f, cy, cx - s * 0.15f, cy + s * 0.4f, t * 1.3f, c);
        break;
    case Icon::ChevronDown:
        line(cx - s * 0.4f, cy - s * 0.15f, cx, cy + s * 0.25f, t * 1.3f, c);
        line(cx, cy + s * 0.25f, cx + s * 0.4f, cy - s * 0.15f, t * 1.3f, c);
        break;
    case Icon::Plus:
        rect(cx - h, cy - t / 2, s, t, c);
        rect(cx - t / 2, cy - h, t, s, c);
        break;
    case Icon::Close:
        line(cx - s * 0.38f, cy - s * 0.38f, cx + s * 0.38f, cy + s * 0.38f, t * 1.2f, c);
        line(cx - s * 0.38f, cy + s * 0.38f, cx + s * 0.38f, cy - s * 0.38f, t * 1.2f, c);
        break;
    case Icon::More:
        for (int k = -1; k <= 1; k++) circle(cx + k * s * 0.34f, cy, s * 0.1f, c);
        break;
    case Icon::Check:
        line(cx - s * 0.4f, cy, cx - s * 0.1f, cy + s * 0.32f, t * 1.4f, c);
        line(cx - s * 0.1f, cy + s * 0.32f, cx + s * 0.44f, cy - s * 0.34f, t * 1.4f, c);
        break;
    case Icon::Wifi:
    case Icon::WifiOff:
        for (int k = 1; k <= 3; k++) ring(cx, cy + s * 0.38f, s * 0.15f * k + s * 0.02f, t, c, 3.93f, 1.57f);
        circle(cx, cy + s * 0.36f, s * 0.08f, c);
        if (i == Icon::WifiOff) line(cx - h, cy - h, cx + h, cy + h, t * 1.2f, c);
        break;
    case Icon::Album:
        ring(cx, cy, s * 0.42f, t, c);
        circle(cx, cy, s * 0.12f, c);
        break;
    case Icon::Artist:
    case Icon::User:
        circle(cx, cy - s * 0.18f, s * 0.2f, c);
        C2D_DrawEllipseSolid(cx - s * 0.38f, cy + s * 0.08f, Z, s * 0.76f, s * 0.6f, c);
        break;
    case Icon::Playlist:
        for (int k = 0; k < 3; k++) rect(cx - h, cy - s * 0.4f + k * s * 0.26f, s * (k == 2 ? 0.4f : 0.62f), t, c);
        circle(cx + s * 0.22f, cy + s * 0.34f, s * 0.13f, c);
        rect(cx + s * 0.3f, cy - s * 0.1f, t, s * 0.44f, c);
        break;
    case Icon::Clock:
        ring(cx, cy, s * 0.42f, t, c);
        line(cx, cy, cx, cy - s * 0.26f, t, c);
        line(cx, cy, cx + s * 0.18f, cy + s * 0.1f, t, c);
        break;
    case Icon::Refresh:
        ring(cx, cy, s * 0.36f, t, c, 0.5f, 4.9f);
        tri(cx + s * 0.18f, cy - s * 0.5f, cx + s * 0.18f, cy - s * 0.1f, cx + s * 0.48f, cy - s * 0.3f, c);
        break;
    case Icon::SdCard:
        strokeRect(cx - s * 0.36f, cy - h, s * 0.72f, s, t, c);
        for (int k = 0; k < 3; k++) rect(cx - s * 0.2f + k * s * 0.15f, cy - s * 0.38f, t, s * 0.2f, c);
        break;
    case Icon::Phone:
        strokeRect(cx - s * 0.26f, cy - h, s * 0.52f, s, t, c);
        circle(cx, cy + s * 0.36f, s * 0.05f, c);
        break;
    case Icon::Computer:
        strokeRect(cx - h, cy - s * 0.42f, s, s * 0.62f, t, c);
        rect(cx - t / 2, cy + s * 0.2f, t, s * 0.16f, c);
        rect(cx - s * 0.26f, cy + s * 0.36f, s * 0.52f, t, c);
        break;
    case Icon::Tv:
        strokeRect(cx - h, cy - s * 0.38f, s, s * 0.66f, t, c);
        line(cx - s * 0.2f, cy + s * 0.44f, cx + s * 0.2f, cy + s * 0.44f, t, c);
        break;
    case Icon::Note:
        C2D_DrawEllipseSolid(cx - s * 0.34f, cy + s * 0.14f, Z, s * 0.36f, s * 0.28f, c);
        rect(cx - s * 0.02f, cy - h, s * 0.1f, s * 0.8f, c);
        tri(cx + s * 0.08f, cy - h, cx + s * 0.08f, cy - s * 0.12f, cx + s * 0.38f, cy - s * 0.2f, c);
        break;
    case Icon::Info:
        ring(cx, cy, s * 0.44f, t, c);
        circle(cx, cy - s * 0.2f, s * 0.06f, c);
        rect(cx - t / 2, cy - s * 0.06f, t, s * 0.3f, c);
        break;
    case Icon::Filter:
        rect(cx - h, cy - s * 0.32f, s, t, c);
        rect(cx - s * 0.32f, cy - t / 2, s * 0.64f, t, c);
        rect(cx - s * 0.14f, cy + s * 0.3f, s * 0.28f, t, c);
        break;
    case Icon::Logout:
        strokeRect(cx - h, cy - h, s * 0.5f, s, t, c);
        line(cx - s * 0.1f, cy, cx + s * 0.4f, cy, t, c);
        tri(cx + s * 0.28f, cy - s * 0.18f, cx + s * 0.28f, cy + s * 0.18f, cx + h, cy, c);
        break;
    case Icon::Gamepad:
        rrect(cx - h, cy - s * 0.3f, s, s * 0.6f, s * 0.2f, c);
        rect(cx - s * 0.34f, cy - t / 2, s * 0.24f, t, theme().bg);
        rect(cx - s * 0.22f - t / 2, cy - s * 0.12f, t, s * 0.24f, theme().bg);
        circle(cx + s * 0.22f, cy - s * 0.06f, s * 0.06f, theme().bg);
        circle(cx + s * 0.3f, cy + s * 0.08f, s * 0.06f, theme().bg);
        break;
    case Icon::Palette:
        ring(cx, cy, s * 0.42f, t, c);
        for (int k = 0; k < 4; k++)
            circle(cx + cosf(k * 1.4f + 3.6f) * s * 0.22f, cy + sinf(k * 1.4f + 3.6f) * s * 0.22f, s * 0.08f, c);
        break;
    case Icon::Trash:
        rect(cx - h, cy - s * 0.36f, s, t, c);
        rect(cx - s * 0.12f, cy - h, s * 0.24f, t, c);
        strokeRect(cx - s * 0.34f, cy - s * 0.3f, s * 0.68f, s * 0.8f, t, c);
        break;
    }
}

// ---- frames -------------------------------------------------------------------------------------------
bool init()
{
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return false;
    if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2)) return false;
    C2D_Prepare();
    g_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    g_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    g_textBuf = C2D_TextBufNew(12288);
    g_measureBuf = C2D_TextBufNew(1024);
    g_startMs = util::nowMs();
    applyAccent(0);
    g_lyricsFont = C2D_FontLoad("romfs:/fonts/lyrics.bcfnt");   // optional: system font if missing
    if (g_lyricsFont) g_fontFix = fontGetInfo(nullptr)->lineFeed / (float)C2D_FontGetInfo(g_lyricsFont)->lineFeed;
    return g_top && g_bot && g_textBuf && g_measureBuf;
}

void exit()
{
    if (g_textBuf) C2D_TextBufDelete(g_textBuf);
    if (g_measureBuf) C2D_TextBufDelete(g_measureBuf);
    if (g_lyricsFont) C2D_FontFree(g_lyricsFont);
    C2D_Fini();
    C3D_Fini();
}

void beginFrame()
{
    g_frames++;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(g_textBuf);
}

void beginTop()
{
    C2D_TargetClear(g_top, g_theme.bg);
    C2D_SceneBegin(g_top);
    C2D_ViewReset();
    g_viewStack.clear();
}

void beginBottom()
{
    C2D_TargetClear(g_bot, g_theme.bg);
    C2D_SceneBegin(g_bot);
    C2D_ViewReset();
    g_viewStack.clear();
}

void endFrame() { C3D_FrameEnd(0); }

float time() { return (float)(util::nowMs() - g_startMs) / 1000.0f; }
uint64_t frameCount() { return g_frames; }

void pushOffset(float dx, float dy)
{
    C3D_Mtx m;
    C2D_ViewSave(&m);
    g_viewStack.push_back(m);
    C2D_ViewTranslate(dx, dy);
}

void popOffset()
{
    if (g_viewStack.empty()) return;
    C2D_ViewRestore(&g_viewStack.back());
    g_viewStack.pop_back();
}

} // namespace ui
