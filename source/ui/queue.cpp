// Waveline - Queue and Spotify Connect device picker
#include "app.h"
#include "core/util.h"
#include "ui/widgets.h"

#include <3ds.h>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

// =============================================================================
// Queue
// =============================================================================
class QueueScreen : public Screen {
public:
    const char* id() const override { return "queue"; }

    QueueScreen()
    {
        list_.y = HEADER_H;
        list_.h = SCREEN_H - HEADER_H - MINI_H;
        list_.rowH = 40;
        list_.headerH = 64;
        list_.footerH = 44;
    }

    void onEnter() override { App::get().player.refreshQueue(); }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        PlayerModel& p = App::get().player;
        if (in.action(input::Action::Back)) { App::get().pop(); return; }
        // refresh when the track changes or every 15 s while open
        if ((!p.queueLoaded && !p.queueLoading) || (util::nowMs() - lastRefresh_ > 15000 && !p.queueLoading)) {
            lastRefresh_ = util::nowMs();
            p.refreshQueue();
        }
        list_.count = (int)p.queue.upcoming.size();
        auto ev = list_.update(in, dt);
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0 && pick < (int)p.queue.upcoming.size())
            App::get().openOverlay(makeTrackActions(p.queue.upcoming[pick], "", -1));
        if (ev.headerTapped && p.queue.hasCurrent) App::get().goPlayer();
    }

    void drawTop() override
    {
        PlayerModel& p = App::get().player;
        if (list_.focus && list_.sel < (int)p.queue.upcoming.size()) {
            const Track& t = p.queue.upcoming[list_.sel];
            detailTop(t.images.best(300), t.albumId, util::printf("UP NEXT  \xC2\xB7  #%d", list_.sel + 1), t.name,
                      {t.artistLine(), t.albumName, util::formatDuration(t.durationMs)});
            return;
        }
        nowPlayingTop(false);
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        PlayerModel& p = a.player;
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        list_.count = (int)p.queue.upcoming.size();
        if (!p.queueLoaded && p.queueLoading) {
            loadingState("Loading queue\xE2\x80\xA6", 130);
        } else if (!p.queueLoaded && p.queueError.kind != ErrKind::None) {
            emptyState(Icon::Queue, "Queue unavailable", describe(p.queueError), 130);
        } else {
            list_.draw(
                [&](int i, float x, float y, float w, float h, bool sel) {
                    const Track& tr = p.queue.upcoming[i];
                    trackRow(x, y, w, h, tr.name, tr.artistLine(), tr.images.best(64), sel, false,
                             util::formatDuration(tr.durationMs));
                },
                [&](float hx, float hy) {
                    text("Now playing", hx + 12, hy + 4, XS, t.accent);
                    if (p.queue.hasCurrent) {
                        const Track& c = p.queue.current;
                        trackRow(hx, hy + 18, BOT_W, 40, c.name, c.artistLine(), c.images.best(64), false, true, "", false);
                    } else {
                        text("Nothing playing", hx + 12, hy + 26, S, t.textDim);
                    }
                    if (!p.queue.upcoming.empty()) text("Next up", hx + 12, hy + 60 - 2, XS, t.textDim);
                },
                [&](float fx, float fy) {
                    const auto& lines = wrap(p.queue.upcoming.empty()
                                                 ? "Nothing queued. Add songs from Search or your Library with \"Add to queue\"."
                                                 : "Spotify's API shows upcoming songs but doesn't let apps reorder or remove them.",
                                             textScale(XS), 290, 3);
                    for (size_t i = 0; i < lines.size(); i++)
                        text(lines[i], fx + BOT_W / 2, fy + 6 + i * 12, XS, t.textFaint, Center);
                });
        }
        if (header("Queue", true, in, p.queueLoaded ? util::printf("%d upcoming", (int)p.queue.upcoming.size()) : "")) { a.pop(); return; }
        if (headerButton(0, Icon::Refresh, in)) p.refreshQueue();
        if (headerButton(1, Icon::Search, in)) { a.goSearch(); return; }
        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    input::State* in_ = nullptr;
    ListView list_;
    uint64_t lastRefresh_ = 0;
};

// =============================================================================
// Devices
// =============================================================================
Icon deviceIcon(const std::string& type)
{
    if (type == "Computer") return Icon::Computer;
    if (type == "Smartphone" || type == "Tablet") return Icon::Phone;
    if (type == "TV" || type == "CastVideo" || type == "STB") return Icon::Tv;
    if (type == "GameConsole") return Icon::Gamepad;
    return Icon::Speaker;
}

class DevicesScreen : public Screen {
public:
    const char* id() const override { return "devices"; }

    DevicesScreen()
    {
        list_.y = HEADER_H + 4;
        list_.h = SCREEN_H - HEADER_H - 4 - MINI_H;
        list_.rowH = 48;
        list_.footerH = 60;
    }

    void onEnter() override { App::get().player.refreshDevices(); }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        PlayerModel& p = App::get().player;
        if (in.action(input::Action::Back)) { App::get().pop(); return; }
        if (util::nowMs() - lastRefresh_ > 8000 && !p.devicesLoading) {
            lastRefresh_ = util::nowMs();
            p.refreshDevices();
        }
        list_.count = (int)p.devices.size();
        auto ev = list_.update(in, dt);
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0 && pick < (int)p.devices.size()) {
            const Device& d = p.devices[pick];
            if (d.isRestricted) App::get().toast(d.name + " can't be controlled through the Web API.", ToastKind::Error);
            else if (d.isActive) App::get().goPlayer();
            else p.transferTo(d);
        }
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        PlayerModel& p = a.player;
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        if (p.devices.empty()) {
            if (p.devicesLoading || !p.devicesLoaded) loadingState("Looking for devices\xE2\x80\xA6", 130);
            else emptyState(Icon::Devices, "No devices found",
                            "Open Spotify on your phone, computer, console or speaker (same account). It will appear here.", 130);
        } else {
            list_.count = (int)p.devices.size();
            list_.draw(
                [&](int i, float x, float y, float w, float h, bool sel) {
                    const Device& d = p.devices[i];
                    bool active = d.isActive;
                    rrect(x + 8, y + 3, w - 16, h - 6, 10, active ? mix(t.surface2, t.accent, 0.25f) : sel ? t.surface2 : t.surface);
                    circle(x + 32, y + h / 2, 15, active ? t.accent : t.surfaceHi);
                    icon(deviceIcon(d.type), x + 32, y + h / 2, 16, t.text);
                    text(d.name, x + 56, y + 9, S, active ? t.text : t.text, Left, w - 130);
                    std::string sub = d.type;
                    if (active) sub = "Playing here" + std::string(p.st.isPlaying ? "" : " (paused)");
                    if (d.isRestricted) sub += "  \xC2\xB7  Restricted";
                    else if (!d.supportsVolume) sub += "  \xC2\xB7  Fixed volume";
                    else if (d.volume >= 0) sub += util::printf("  \xC2\xB7  Vol %d%%", d.volume);
                    text(sub, x + 56, y + 26, XS, active ? t.accent : t.textDim, Left, w - 130);
                    if (active) equalizer(x + w - 40, y + h / 2 - 6, 12, p.st.isPlaying, t.accent);
                    else icon(Icon::Chevron, x + w - 24, y + h / 2, 10, t.textFaint);
                },
                nullptr,
                [&](float fx, float fy) {
                    const auto& lines = wrap("Waveline is a remote: music plays on the device you pick. Spotify Premium is "
                                             "required to control playback.", textScale(XS), 290, 3);
                    for (size_t i = 0; i < lines.size(); i++)
                        text(lines[i], fx + BOT_W / 2, fy + 8 + i * 12, XS, t.textFaint, Center);
                });
        }
        if (header("Connect to a device", true, in)) { a.pop(); return; }
        if (headerButton(0, Icon::Refresh, in, p.devicesLoading)) p.refreshDevices();
        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    input::State* in_ = nullptr;
    ListView list_;
    uint64_t lastRefresh_ = 0;
};

} // namespace

std::unique_ptr<Screen> makeQueue() { return std::unique_ptr<Screen>(new QueueScreen()); }
std::unique_ptr<Screen> makeDevices() { return std::unique_ptr<Screen>(new DevicesScreen()); }

} // namespace app
