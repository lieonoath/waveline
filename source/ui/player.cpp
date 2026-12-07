// Waveline - Now Playing screen
#include "app.h"
#include "core/settings.h"
#include "core/util.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <cmath>

namespace app {
namespace {

using namespace ui;

class PlayerScreen : public Screen {
public:
    const char* id() const override { return "player"; }
    bool miniPlayer() const override { return false; }
    bool fastPolling() const override { return true; }

    void onEnter() override { App::get().player.pollSoon(0); }

    void update(input::State& in, float) override
    {
        PlayerModel& p = App::get().player;
        if (in.action(input::Action::Back)) { App::get().pop(); return; }
        if (in.action(input::Action::Select)) p.togglePlay();
        if (in.keyRepeat(KEY_DLEFT)) p.seekRelative(-10000);
        if (in.keyRepeat(KEY_DRIGHT)) p.seekRelative(10000);
        if (in.keyRepeat(KEY_DUP)) p.changeVolume(Settings::get().volumeStep);
        if (in.keyRepeat(KEY_DDOWN)) p.changeVolume(-Settings::get().volumeStep);
        in_ = &in;
    }

    void drawTop() override { nowPlayingTop(true); }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        PlayerModel& p = a.player;
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();
        if (header("Now Playing", true, in, p.st.hasPlayback ? "on " + p.st.device.name : "")) { a.pop(); return; }
        if (headerButton(0, Icon::Devices, in)) { a.goDevices(); return; }
        if (headerButton(1, Icon::Queue, in)) { a.goQueue(); return; }

        bool has = p.st.hasPlayback;
        const auto& tr = p.st.track;

        // --- seek bar
        float sx = 52, sw = BOT_W - 104, sy = 58;
        int prog = p.progress();
        float frac = tr.durationMs > 0 ? (float)prog / tr.durationMs : 0;
        if (scrubbing_) frac = scrubValue_;
        bool released = false;
        float v = frac;
        bool dragging = slider(sx, sy, sw, v, in, t.accent, has && p.st.canSeek, &released);
        if (dragging) { scrubbing_ = true; scrubValue_ = v; }
        if (released && scrubbing_) {
            scrubbing_ = false;
            p.seek((int)(v * tr.durationMs));
        }
        int shown = scrubbing_ ? (int)(scrubValue_ * tr.durationMs) : prog;
        text(util::formatDuration(shown), sx - 8, sy - 7, XS, t.textDim, Right);
        text(util::formatDuration(tr.durationMs), sx + sw + 8, sy - 7, XS, t.textDim);
        if (scrubbing_) {
            float bx = sx + sw * scrubValue_;
            rrect(bx - 22, sy - 30, 44, 18, 6, t.surface2);
            text(util::formatDuration(shown), bx, sy - 28, XS, t.text, Center);
        }

        // --- transport
        float cy = 112;
        uint32_t on = t.accent, off = t.textDim;
        if (iconButton(Icon::Shuffle, 40, cy, 18, in, 0, p.st.shuffle ? on : off, has && p.st.canShuffle)) p.toggleShuffle();
        if (p.st.shuffle) circle(40, cy + 15, 2, on);
        if (iconButton(Icon::Prev, 98, cy, 22, in, 0, t.text, has)) p.previous();
        float pr = 30;
        uint32_t pbg = t.text;
        if (in && in->heldIn(BOT_W / 2 - 30, (int)cy - 30, 60, 60)) pbg = mix(t.text, t.accent, 0.3f);
        circle(BOT_W / 2, cy + 2, pr + 4, withAlpha(t.accent, 0.18f + 0.06f * sinf(ui::time() * 3)));
        if (iconButton(p.st.isPlaying ? Icon::Pause : Icon::Play, BOT_W / 2, cy, pr, in, pbg, t.bg, true, 0.75f))
            p.togglePlay();
        if (iconButton(Icon::Next, 222, cy, 22, in, 0, t.text, has && p.st.canSkipNext)) p.next();
        Icon rep = p.st.repeat == "track" ? Icon::RepeatOne : Icon::Repeat;
        if (iconButton(rep, 280, cy, 18, in, 0, p.st.repeat != "off" ? on : off, has && p.st.canRepeat)) p.cycleRepeat();
        if (p.st.repeat != "off") circle(280, cy + 15, 2, on);

        // --- shortcuts row
        float ry = 166;
        struct Btn { Icon ic; const char* label; };
        Btn btns[4] = {{p.liked ? Icon::HeartFill : Icon::Heart, p.liked ? "Liked" : "Like"},
                       {Icon::Lyrics, "Lyrics"}, {Icon::Queue, "Queue"}, {Icon::Devices, "Devices"}};
        for (int i = 0; i < 4; i++) {
            float bx = 40 + i * 80;
            uint32_t fg = (i == 0 && p.liked) ? t.accent : t.text;
            bool tapped = iconButton(btns[i].ic, bx, ry, 17, in, t.surface2, fg, i != 0 || (has && !tr.isLocal));
            text(btns[i].label, bx, ry + 19, XS, t.textDim, Center);
            if (!tapped) continue;
            if (i == 0) p.toggleLike();
            if (i == 1) { a.goLyrics(); return; }
            if (i == 2) { a.goQueue(); return; }
            if (i == 3) { a.goDevices(); return; }
        }

        // --- volume
        float vy = 222;
        bool volOk = has && p.st.device.supportsVolume && p.st.device.volume >= 0;
        int vol = p.volumeShown >= 0 ? p.volumeShown : (p.st.device.volume >= 0 ? p.st.device.volume : 0);
        icon(vol == 0 ? Icon::VolumeMute : Icon::Volume, 22, vy, 13, volOk ? t.textDim : t.textFaint);
        float vv = volDragging_ ? volValue_ : vol / 100.f;
        bool vrel = false;
        if (slider(42, vy, BOT_W - 84, vv, in, t.text, volOk, &vrel)) {
            volDragging_ = true;
            volValue_ = vv;
            p.volumeShown = (int)(vv * 100);
            p.volumeHudUntil = util::nowMs() + 1200;
        }
        if (vrel && volDragging_) {
            volDragging_ = false;
            p.setVolume((int)(vv * 100 + 0.5f));
        }
        if (volOk) text(util::printf("%d", (int)(vv * 100 + 0.5f)), BOT_W - 18, vy - 7, XS, t.textDim, Center);
        else if (has) text("Fixed volume", BOT_W / 2, vy - 7, XS, t.textFaint, Center);
    }

private:
    input::State* in_ = nullptr;
    bool scrubbing_ = false;
    float scrubValue_ = 0;
    bool volDragging_ = false;
    float volValue_ = 0;
};

} // namespace

std::unique_ptr<Screen> makePlayer() { return std::unique_ptr<Screen>(new PlayerScreen()); }

} // namespace app
