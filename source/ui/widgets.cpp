// Waveline - reusable widgets
#include "ui/widgets.h"

#include "app.h"
#include "artwork/cache.h"
#include "core/settings.h"
#include "core/util.h"

#include <3ds.h>
#include "qrcodegen.h"
#include <cmath>
#include <ctime>

namespace ui {

// ---- ListView ------------------------------------------------------------------------------
float ListView::maxScroll() const
{
    float content = headerH + count * rowH + footerH;
    return content > h ? content - h : 0;
}

bool ListView::nearEnd(int rows) const
{
    return scroll + h >= headerH + (count - rows) * rowH;
}

void ListView::ensureVisible(int i)
{
    if (i < 0 || i >= count) return;
    float top = headerH + i * rowH;
    if (i == 0) top = 0;  // reveal the header with the first row
    if (top < scroll) scroll = top;
    if (headerH + (i + 1) * rowH > scroll + h) scroll = headerH + (i + 1) * rowH - h;
    vel = 0;
}

ListView::Event ListView::update(input::State& in, float dt, bool keys)
{
    Event ev;
    const input::Touch& t = in.touch;
    if (in.consumed) keys = false;

    // --- touch
    if (!in.consumed && t.pressed) {
        touchInside_ = t.x >= x && t.x < x + w && t.y >= y && t.y < y + h;
        if (touchInside_) {
            dragging_ = false;
            dragStartScroll_ = scroll;
            lastTouchY_ = (float)t.y;
            vel = 0;
        }
    }
    if (touchInside_ && t.down && !in.consumed) {
        if (t.moved) {
            dragging_ = true;
            focus = false;
        }
        if (dragging_) {
            float ns = dragStartScroll_ - (t.y - t.startY);
            // rubber band past the edges
            if (ns < 0) ns *= 0.4f;
            if (ns > maxScroll()) ns = maxScroll() + (ns - maxScroll()) * 0.4f;
            float d = lastTouchY_ - t.y;
            vel = vel * 0.6f + (dt > 0 ? d / dt : 0) * 0.4f;
            scroll = ns;
            lastTouchY_ = (float)t.y;
        }
        if (t.longPress) {
            float cy = t.y - y + scroll - headerH;
            int idx = cy >= 0 ? (int)(cy / rowH) : -1;
            if (idx >= 0 && idx < count) { ev.longPressed = idx; sel = idx; }
        }
    }
    if (touchInside_ && t.released) {
        touchInside_ = false;
        if (t.tap && !in.consumed) {
            float cy = t.y - y + scroll;
            if (cy < headerH) {
                ev.headerTapped = true;
                ev.headerTapX = t.x - x;
                ev.headerTapY = cy;
            } else {
                int idx = (int)((cy - headerH) / rowH);
                if (idx >= 0 && idx < count) {
                    ev.tapped = idx;
                    ev.tapX = t.x - x;
                    sel = idx;
                } else if (footerH > 0 && cy >= headerH + count * rowH && cy < headerH + count * rowH + footerH) {
                    ev.footerTapped = true;
                }
            }
        }
        dragging_ = false;
    }

    // --- keys
    if (keys && count > 0) {
        int old = sel;
        if (in.keyRepeat(KEY_DUP) || in.keyRepeat(KEY_CPAD_UP)) sel--;
        if (in.keyRepeat(KEY_DDOWN) || in.keyRepeat(KEY_CPAD_DOWN)) sel++;
        int page = (int)(h / rowH) - 1;
        if (page < 1) page = 1;
        if (in.keyRepeat(KEY_DLEFT)) sel -= page;
        if (in.keyRepeat(KEY_DRIGHT)) sel += page;
        if (sel < 0) sel = 0;
        if (sel >= count) sel = count - 1;
        if (sel != old || ((in.down & (KEY_DUP | KEY_DDOWN)) && !focus)) {
            focus = true;
            ensureVisible(sel);
        }
        if (in.action(input::Action::Select)) {
            ev.activated = sel;
            focus = true;
        }
    }
    // C-stick scrolls freely (New 3DS)
    if (!in.consumed && (in.cstickY > 20 || in.cstickY < -20)) {
        scroll -= in.cstickY * dt * 4.0f;
        vel = 0;
    }

    // --- physics
    if (!dragging_) {
        scroll += vel * dt;
        vel *= powf(0.04f, dt);   // exponential friction
        if (fabsf(vel) < 5) vel = 0;
        float ms = maxScroll();
        if (scroll < 0) { scroll += (0 - scroll) * fminf(1.f, dt * 14); vel = 0; if (scroll > -0.5f) scroll = 0; }
        if (scroll > ms) { scroll += (ms - scroll) * fminf(1.f, dt * 14); vel = 0; if (scroll < ms + 0.5f) scroll = ms; }
    }
    if (sel >= count) sel = count > 0 ? count - 1 : 0;
    return ev;
}

void ListView::draw(const std::function<void(int, float, float, float, float, bool)>& row,
                    const std::function<void(float, float)>& header, const std::function<void(float, float)>& footer)
{
    if (header && headerH > 0) {
        float hy = y - scroll;
        if (hy + headerH > y - 40) header(x, hy);
    }
    int first = (int)((scroll - headerH) / rowH);
    if (first < 0) first = 0;
    for (int i = first; i < count; i++) {
        float ry = rowY(i);
        if (ry > y + h) break;
        if (ry + rowH < y - 1) continue;
        row(i, x, ry, w, rowH, focus && i == sel);
    }
    if (footer && footerH > 0) {
        float fy = y + headerH + count * rowH - scroll;
        if (fy < y + h) footer(x, fy);
    }
    // scrollbar
    float ms = maxScroll();
    if (ms > 1) {
        float frac = h / (h + ms);
        float bh = fmaxf(16, h * frac);
        float by = y + (h - bh) * fminf(1, fmaxf(0, scroll / ms));
        pill(x + w - 4, by, 3, bh, withAlpha(theme().text, 0.25f));
    }
}

// ---- chrome --------------------------------------------------------------------------------
void backdropTop()
{
    const Theme& t = theme();
    uint32_t tint = Settings::get().dynamicColor ? dynamicTint() : darken(t.accent2, 0.35f);
    rectGrad(0, 0, TOP_W, SCREEN_H, mix(t.bg, tint, 0.85f), t.bg);
    // soft glow blobs
    float tt = time();
    circle(330 + sinf(tt * 0.3f) * 20, 30, 120, withAlpha(mix(tint, t.accent, 0.3f), 0.10f));
    circle(60, 220 + cosf(tt * 0.25f) * 10, 110, withAlpha(t.accent2, 0.06f));
}

void backdropBottom()
{
    const Theme& t = theme();
    uint32_t tint = Settings::get().dynamicColor ? dynamicTint() : darken(t.accent2, 0.35f);
    rectGrad(0, 0, BOT_W, SCREEN_H, mix(t.bg, tint, 0.35f), t.bg);
}

bool header(const std::string& title, bool back, input::State* in, const std::string& subtitle)
{
    const Theme& t = theme();
    rectGrad(0, 0, BOT_W, HEADER_H, withAlpha(t.bg2, 0.98f), withAlpha(t.bg2, 0.92f));
    rect(0, HEADER_H - 1, BOT_W, 1, t.divider);
    float x = 10;
    bool tapped = false;
    if (back) {
        bool held = in && in->heldIn(0, 0, 40, HEADER_H);
        if (held) circle(17, HEADER_H / 2, 13, withAlpha(t.text, 0.12f));
        icon(Icon::Back, 17, HEADER_H / 2, 14, t.text);
        if (in && in->tapIn(0, 0, 44, HEADER_H)) tapped = true;
        x = 36;
    }
    if (subtitle.empty()) {
        text(title, x, 6, M, t.text, Left, 190);
    } else {
        text(title, x, 1, S, t.text, Left, 190);
        text(subtitle, x, 15, XS, t.textDim, Left, 190);
    }
    return tapped;
}

bool headerButton(int index, Icon ic, input::State* in, bool active)
{
    const Theme& t = theme();
    float cx = BOT_W - 18 - index * 32, cy = HEADER_H / 2;
    bool held = in && in->heldIn((int)cx - 15, 0, 30, (int)HEADER_H);
    if (held || active) circle(cx, cy, 13, withAlpha(active ? t.accent : t.text, active ? 0.25f : 0.12f));
    icon(ic, cx, cy, 14, active ? t.accent : t.text);
    return in && in->tapIn((int)cx - 15, 0, 30, (int)HEADER_H);
}

void statusBarTop()
{
    const Theme& t = theme();
    if (Settings::get().showClock) {
        time_t now = ::time(nullptr);
        struct tm* lt = localtime(&now);
        char buf[16];
        strftime(buf, sizeof buf, "%H:%M", lt);
        text(buf, TOP_W - 54, 4, S, withAlpha(t.text, 0.85f), Right);
    }
    // Wi-Fi
    bool wifi = app::App::get().wifiOk;
    icon(wifi ? Icon::Wifi : Icon::WifiOff, TOP_W - 40, 10, 13, wifi ? withAlpha(t.text, 0.85f) : t.danger);
    // battery
    u8 level = 5, charging = 0;
    PTMU_GetBatteryLevel(&level);
    PTMU_GetBatteryChargeState(&charging);
    float bx = TOP_W - 28, by = 5;
    rrect(bx, by, 20, 10, 2, withAlpha(t.text, 0.85f));
    rect(bx + 1.5f, by + 1.5f, 17, 7, t.bg);
    rect(bx + 20, by + 3, 2, 4, withAlpha(t.text, 0.85f));
    uint32_t fill = level <= 1 ? t.danger : charging ? t.success : withAlpha(t.text, 0.85f);
    rect(bx + 2.5f, by + 2.5f, 15.0f * (level > 5 ? 5 : level) / 5.0f, 5, fill);
}

// ---- controls ----------------------------------------------------------------------------------
bool iconButton(Icon ic, float cx, float cy, float r, input::State* in, uint32_t bg, uint32_t fg, bool enabled,
                float iconScale)
{
    bool held = enabled && in && in->heldIn((int)(cx - r), (int)(cy - r), (int)(r * 2), (int)(r * 2));
    float rr = held ? r * 0.92f : r;
    if ((bg >> 24) != 0) circle(cx, cy, rr, held ? mix(bg, rgba(255, 255, 255), 0.15f) : bg);
    else if (held) circle(cx, cy, rr, withAlpha(theme().text, 0.12f));
    icon(ic, cx, cy, rr * iconScale, enabled ? fg : withAlpha(fg, 0.3f));
    return enabled && in && in->tapIn((int)(cx - r), (int)(cy - r), (int)(r * 2), (int)(r * 2));
}

bool button(const std::string& label, float x, float y, float w, float h, input::State* in, bool primary, Icon ic,
            bool withIcon)
{
    const Theme& t = theme();
    bool held = in && in->heldIn((int)x, (int)y, (int)w, (int)h);
    float inset = held ? 1.5f : 0;
    if (primary) {
        // gradient pill
        uint32_t a = held ? darken(t.accent, 0.85f) : t.accent;
        uint32_t b = held ? darken(t.accent2, 0.85f) : t.accent2;
        float r = h / 2 - inset;
        circle(x + h / 2, y + h / 2, r, a);
        circle(x + w - h / 2, y + h / 2, r, b);
        rectGradH(x + h / 2, y + inset, w - h, h - inset * 2, a, b);
    } else {
        pill(x + inset, y + inset, w - inset * 2, h - inset * 2, held ? t.surfaceHi : t.surface2);
    }
    uint32_t fg = primary ? t.onAccent : t.text;
    float tw = textWidth(label, S) + (withIcon ? 20 : 0);
    float sx = x + (w - tw) / 2;
    if (withIcon) {
        icon(ic, sx + 7, y + h / 2, 13, fg);
        sx += 20;
    }
    text(label, sx, y + h / 2 - lineHeight(S) / 2 + 1, S, fg, Left, w - 16);
    return in && in->tapIn((int)x, (int)y, (int)w, (int)h);
}

bool slider(float x, float y, float w, float& value, input::State* in, uint32_t fill, bool enabled, bool* released)
{
    const Theme& t = theme();
    bool active = false;
    if (released) *released = false;
    if (enabled && in && !in->consumed) {
        const input::Touch& tc = in->touch;
        bool startedIn = tc.startX >= x - 8 && tc.startX <= x + w + 8 && tc.startY >= y - 14 && tc.startY <= y + 14;
        if (startedIn && tc.down) {
            value = fminf(1, fmaxf(0, (tc.x - x) / w));
            active = true;
        }
        if (startedIn && tc.released) {
            value = fminf(1, fmaxf(0, (tc.x - x) / w));
            if (released) *released = true;
        }
    }
    float v = fminf(1, fmaxf(0, value));
    pill(x, y - 2, w, 4, withAlpha(t.text, 0.16f));
    if (v > 0) pill(x, y - 2, fmaxf(4, w * v), 4, enabled ? fill : withAlpha(fill, 0.4f));
    if (enabled) {
        circle(x + w * v, y, active ? 8 : 6, t.text);
    }
    return active;
}

void toggle(float x, float y, bool on)
{
    const Theme& t = theme();
    pill(x, y, 34, 18, on ? t.accent : t.surfaceHi);
    circle(on ? x + 25 : x + 9, y + 9, 7, t.text);
}

int tabs(const std::vector<std::string>& labels, int active, float x, float y, float w, float h, input::State* in)
{
    const Theme& t = theme();
    int n = (int)labels.size();
    if (!n) return -1;
    float tw = w / n;
    pill(x, y, w, h, t.surface);
    pill(x + tw * active + 2, y + 2, tw - 4, h - 4, t.surfaceHi);
    int tapped = -1;
    for (int i = 0; i < n; i++) {
        text(labels[i], x + tw * i + tw / 2, y + h / 2 - lineHeight(XS) / 2, XS, i == active ? t.text : t.textDim,
             Center, tw - 6);
        if (in && in->tapIn((int)(x + tw * i), (int)y, (int)tw, (int)h)) tapped = i;
    }
    return tapped;
}

void progressBar(float x, float y, float w, float h, float frac, uint32_t fill, uint32_t track)
{
    frac = fminf(1, fmaxf(0, frac));
    pill(x, y, w, h, track);
    if (frac > 0) pill(x, y, fmaxf(h, w * frac), h, fill);
}

void equalizer(float x, float y, float h, bool playing, uint32_t c)
{
    float tt = time();
    for (int i = 0; i < 4; i++) {
        float v = playing ? 0.35f + 0.65f * fabsf(sinf(tt * (3.1f + i * 1.3f) + i)) : 0.3f;
        float bh = h * v;
        rect(x + i * 4, y + h - bh, 2.5f, bh, c);
    }
}

void emptyState(Icon ic, const std::string& title, const std::string& body, float cy)
{
    const Theme& t = theme();
    circle(BOT_W / 2, cy - 34, 22, t.surface2);
    icon(ic, BOT_W / 2, cy - 34, 20, t.textDim);
    text(title, BOT_W / 2, cy - 6, M, t.text, Center, 290);
    const auto& lines = wrap(body, textScale(S), 280, 3);
    for (size_t i = 0; i < lines.size(); i++)
        text(lines[i], BOT_W / 2, cy + 16 + i * lineHeight(S), S, t.textDim, Center);
}

bool qrCode(const std::string& text, float x, float y, float size)
{
    // Encoding is cached: the matrix only changes when the text does.
    static std::string cachedText;
    static std::vector<uint8_t> modules;
    static int n = 0;
    if (text != cachedText) {
        static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
        cachedText = text;
        n = 0;
        modules.clear();
        if (qrcodegen_encodeText(text.c_str(), tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                 qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true)) {
            n = qrcodegen_getSize(qr);
            modules.resize(n * n);
            for (int yy = 0; yy < n; yy++)
                for (int xx = 0; xx < n; xx++) modules[yy * n + xx] = qrcodegen_getModule(qr, xx, yy) ? 1 : 0;
        }
    }
    rect(x, y, size, size, rgba(255, 255, 255));
    if (n == 0) return false;
    // Whole pixels per module keep the code crisp on the 3DS screen.
    int cell = (int)(size / (n + 4));
    if (cell < 1) cell = 1;
    float off = (size - cell * n) / 2;
    uint32_t black = rgba(0, 0, 0);
    for (int yy = 0; yy < n; yy++) {
        int xx = 0;
        while (xx < n) {   // merge horizontal runs into one rectangle
            if (!modules[yy * n + xx]) { xx++; continue; }
            int start = xx;
            while (xx < n && modules[yy * n + xx]) xx++;
            rect(floorf(x + off) + start * cell, floorf(y + off) + yy * cell, (xx - start) * cell, cell, black);
        }
    }
    return true;
}

void loadingState(const std::string& label, float cy)
{
    const Theme& t = theme();
    spinner(BOT_W / 2, cy - 12, 12, t.accent);
    text(label, BOT_W / 2, cy + 10, S, t.textDim, Center);
}

// ---- composite -------------------------------------------------------------------------------
bool miniPlayer(input::State* in)
{
    const Theme& t = theme();
    app::PlayerModel& p = app::App::get().player;
    float y = SCREEN_H - MINI_H;
    rectGrad(0, y, BOT_W, MINI_H, mix(t.surface, dynamicTint(), 0.3f), t.surface);
    rect(0, y, BOT_W, 1, t.divider);
    // progress line
    if (p.st.hasPlayback && p.st.track.durationMs > 0) {
        float frac = (float)p.progress() / p.st.track.durationMs;
        rectGradH(0, y, BOT_W * fminf(1, frac), 2, t.accent, t.accent2);
    }
    bool tapped = false;
    if (!p.st.hasPlayback) {
        icon(Icon::Devices, 22, y + MINI_H / 2, 16, t.textDim);
        text(p.loaded ? "Nothing playing" : "Connecting to Spotify\xE2\x80\xA6", 42, y + 5, S, t.text, Left, 220);
        text(p.loaded ? "Tap to pick a device" : "", 42, y + 20, XS, t.textDim, Left, 220);
        if (in && in->tapIn(0, (int)y, BOT_W, (int)MINI_H)) app::App::get().goDevices();
        return false;
    }
    const auto& tr = p.st.track;
    const art::Image* im = art::get(tr.images.best(64), art::Size::Small);
    artwork(im, 6, y + 4, 30, 1, tr.albumId);
    text(tr.name, 44, y + 4, S, t.text, Left, 214);
    text(tr.artistLine(), 44, y + 20, XS, t.textDim, Left, 214);
    if (iconButton(Icon::Next, BOT_W - 22, y + MINI_H / 2, 14, in, 0, t.text, p.st.canSkipNext)) p.next();
    if (iconButton(p.st.isPlaying ? Icon::Pause : Icon::Play, BOT_W - 56, y + MINI_H / 2, 15, in, t.text, t.bg))
        p.togglePlay();
    if (in && in->tapIn(0, (int)y, BOT_W - 76, (int)MINI_H)) tapped = true;
    return tapped;
}

void nowPlayingTop(bool large)
{
    const Theme& t = theme();
    app::App& a = app::App::get();
    app::PlayerModel& p = a.player;
    backdropTop();
    statusBarTop();

    if (!p.st.hasPlayback) {
        float cx = TOP_W / 2;
        circle(cx, 100, 44, withAlpha(t.accent, 0.12f));
        ring(cx, 100, 44, 2, withAlpha(t.accent, 0.4f));
        icon(Icon::Devices, cx, 100, 38, t.text);
        text(p.loaded ? "Nothing playing right now" : "Connecting\xE2\x80\xA6", cx, 156, L, t.text, Center);
        std::string hint = p.lastError == spotify::ErrKind::Offline ? "No connection. Check the Wi-Fi switch."
                         : p.lastError == spotify::ErrKind::AuthRevoked ? "Sign in again from Settings."
                         : "Start Spotify on a phone, PC or speaker, or choose a device.";
        text(hint, cx, 182, S, t.textDim, Center, 360);
        if (a.userLoaded) text("Signed in as " + a.user.displayName, cx, 214, XS, t.textFaint, Center, 360);
        return;
    }

    const auto& tr = p.st.track;
    float size = large ? 180 : 156;
    float ax = large ? 18 : 24, ay = large ? 36 : 44;
    const art::Image* im = art::get(tr.images.best(300), art::Size::Large);
    if (im && Settings::get().dynamicColor) setDynamicTint(darken(im->avgColor, 0.55f));
    shadow(ax, ay, size, size, 10, 0.45f);
    artwork(im, ax, ay, size, 1, tr.albumId);

    float cx = ax + size + 18, cw = TOP_W - cx - 16;
    float y = ay + 2;
    equalizer(cx, y + 1, 10, p.st.isPlaying, t.accent);
    text(p.st.isPlaying ? "NOW PLAYING" : "PAUSED", cx + 20, y, XS, t.accent);
    y += 18;
    const auto& lines = wrap(tr.name, textScale(XL), cw, 2);
    for (auto& l : lines) {
        text(l, cx, y, XL, t.text);
        y += lineHeight(XL) * 0.92f;
    }
    y += 2;
    text(tr.artistLine(), cx, y, M, mix(t.text, t.textDim, 0.3f), Left, cw);
    y += lineHeight(M);
    if (!tr.albumName.empty()) text(tr.albumName, cx, y, S, t.textDim, Left, cw);

    // progress
    float py = ay + size - 36;
    int prog = p.progress();
    float frac = tr.durationMs > 0 ? (float)prog / tr.durationMs : 0;
    progressBar(cx, py, cw, 4, frac, t.text, withAlpha(t.text, 0.18f));
    text(util::formatDuration(prog), cx, py + 8, XS, t.textDim);
    text(util::formatDuration(tr.durationMs), cx + cw, py + 8, XS, t.textDim, Right);

    // device + mode badges
    float dy = ay + size - 8;
    Icon devIcon = p.st.device.type == "Computer" ? Icon::Computer
                 : p.st.device.type == "Smartphone" ? Icon::Phone
                 : p.st.device.type == "TV" ? Icon::Tv : Icon::Speaker;
    icon(devIcon, cx + 6, dy, 11, t.accent);
    std::string dev = p.st.device.name;
    if (p.st.device.volume >= 0) dev += util::printf("  \xC2\xB7  %d%%", p.volumeShown >= 0 ? p.volumeShown : p.st.device.volume);
    text(dev, cx + 16, dy - 7, XS, t.textDim, Left, cw - 50);
    float bx = cx + cw;
    if (p.st.repeat != "off") {
        icon(p.st.repeat == "track" ? Icon::RepeatOne : Icon::Repeat, bx - 6, dy, 11, t.accent);
        bx -= 18;
    }
    if (p.st.shuffle) icon(Icon::Shuffle, bx - 6, dy, 11, t.accent);

    // bottom strip: playing-from / liked
    if (large) {
        float sy = SCREEN_H - 18;
        if (p.likedKnown && p.liked) icon(Icon::HeartFill, ax + 8, sy + 6, 11, t.accent);
        if (tr.explicitContent) {
            rrect(ax + 20, sy, 12, 12, 2, withAlpha(t.text, 0.5f));
            text("E", ax + 26, sy, XS, t.bg, Center);
        }
    }
}

// ---- rows ---------------------------------------------------------------------------------
void trackRow(float x, float y, float w, float h, const std::string& title, const std::string& sub,
              const std::string& artUrl, bool selected, bool playing, const std::string& right, bool moreButton,
              bool roundArt)
{
    const Theme& t = theme();
    if (selected) rrect(x + 4, y + 1, w - 8, h - 2, 8, withAlpha(t.text, 0.08f));
    float as = h - 10;
    const art::Image* im = artUrl.empty() ? nullptr : art::get(artUrl, art::Size::Small);
    artwork(im, x + 8, y + 5, as, 1, title);
    if (roundArt) {
        // mask corners for an avatar look using the row background colour
        float r = as / 2;
        ring(x + 8 + r, y + 5 + r, r + 2.5f, 5, selected ? mix(t.bg, t.text, 0.08f) : t.bg);
    }
    float tx = x + 8 + as + 10;
    float rightW = right.empty() ? 0 : textWidth(right, XS) + 8;
    float tw = w - (tx - x) - (moreButton ? 34 : 10) - rightW;
    uint32_t titleColor = playing ? t.accent : t.text;
    if (playing) {
        equalizer(tx, y + 8, 9, app::App::get().player.st.isPlaying, t.accent);
        text(title, tx + 20, y + 5, S, titleColor, Left, tw - 20);
    } else {
        text(title, tx, y + 5, S, titleColor, Left, tw);
    }
    text(sub, tx, y + h / 2 + 2, XS, t.textDim, Left, tw);
    if (!right.empty()) text(right, x + w - (moreButton ? 34 : 10), y + h / 2 - 6, XS, t.textFaint, Right);
    if (moreButton) icon(Icon::More, x + w - 18, y + h / 2, 12, t.textDim);
}

void menuRow(float x, float y, float w, float h, Icon ic, const std::string& label, const std::string& value,
             bool selected, bool chevron)
{
    const Theme& t = theme();
    if (selected) rrect(x + 4, y + 1, w - 8, h - 2, 8, withAlpha(t.text, 0.08f));
    circle(x + 24, y + h / 2, 13, t.surface2);
    icon(ic, x + 24, y + h / 2, 14, t.text);
    text(label, x + 46, y + h / 2 - lineHeight(S) / 2, S, t.text, Left, w - 150);
    float vx = x + w - (chevron ? 26 : 12);
    if (!value.empty()) text(value, vx, y + h / 2 - lineHeight(XS) / 2, XS, t.textDim, Right, 110);
    if (chevron) icon(Icon::Chevron, x + w - 14, y + h / 2, 10, t.textFaint);
    rect(x + 46, y + h - 1, w - 56, 1, t.divider);
}

} // namespace ui

namespace ui {

void detailTop(const std::string& artUrl, const std::string& seed, const std::string& kicker, const std::string& title,
               const std::vector<std::string>& lines, bool roundArt)
{
    const Theme& t = theme();
    backdropTop();
    statusBarTop();
    float size = 164, ax = 22, ay = 42;
    const art::Image* im = artUrl.empty() ? nullptr : art::get(artUrl, art::Size::Large);
    shadow(ax, ay, size, size, 10, 0.45f);
    artwork(im, ax, ay, size, 1, seed);
    if (roundArt) ring(ax + size / 2, ay + size / 2, size / 2 + 14, 28, mix(t.bg, dynamicTint(), 0.6f));
    float cx = ax + size + 20, cw = TOP_W - cx - 16, y = ay + 4;
    text(kicker, cx, y, XS, t.accent);
    y += 16;
    for (auto& l : wrap(title, textScale(XL), cw, 3)) {
        text(l, cx, y, XL, t.text);
        y += lineHeight(XL) * 0.92f;
    }
    y += 4;
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].empty()) continue;
        text(lines[i], cx, y, i == 0 ? M : S, i == 0 ? mix(t.text, t.textDim, 0.3f) : t.textDim, Left, cw);
        y += lineHeight(i == 0 ? M : S) + 1;
    }
}

bool keyboard(const std::string& hint, std::string& inout, const std::vector<std::string>& suggestions,
              const char* okLabel)
{
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, 120);
    swkbdSetHintText(&kb, hint.c_str());
    swkbdSetInitialText(&kb, inout.c_str());
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Cancel", false);
    swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, okLabel, true);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    std::vector<SwkbdDictWord> words;
    for (auto& s : suggestions) {
        if (s.size() > 40 || words.size() >= 20) continue;
        SwkbdDictWord w;
        swkbdSetDictWord(&w, s.c_str(), s.c_str());
        words.push_back(w);
    }
    if (!words.empty()) {
        swkbdSetDictionary(&kb, words.data(), (int)words.size());
        swkbdSetFeatures(&kb, SWKBD_PREDICTIVE_INPUT);
    }
    char buf[512] = {0};
    SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
    if (b != SWKBD_BUTTON_RIGHT) return false;
    inout = buf;
    return true;
}

} // namespace ui
