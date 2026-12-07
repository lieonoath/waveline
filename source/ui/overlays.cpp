// Waveline - modal overlays: quick menu, track actions, confirm and info sheets
#include "app.h"
#include "core/settings.h"
#include "core/util.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <cmath>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

// A bottom sheet with a vertical list of actions.
class Sheet : public Overlay {
public:
    struct Item {
        Icon icon;
        std::string label;
        std::function<void()> fn;
        bool enabled = true;
    };

    Sheet(std::string title, std::string subtitle, std::string artUrl = "", std::string seed = "")
        : title_(std::move(title)), subtitle_(std::move(subtitle)), art_(std::move(artUrl)), seed_(std::move(seed)) {}

    void add(Icon ic, const std::string& label, std::function<void()> fn, bool enabled = true)
    {
        items_.push_back(Item{ic, label, std::move(fn), enabled});
    }

    bool update(input::State& in, float dt) override
    {
        in_ = &in;
        anim_ = fminf(1, anim_ + dt * (Settings::get().animations ? 7 : 100));
        if (closing_) {
            close_ += dt * 8;
            if (close_ >= 1) {
                if (pending_) { auto f = pending_; pending_ = nullptr; f(); }
                return false;
            }
            return true;
        }
        if (in.action(input::Action::Back) || in.action(input::Action::QuickMenu)) { closing_ = true; return true; }
        int n = (int)items_.size();
        if (in.keyRepeat(KEY_DUP)) { sel_ = (sel_ + n - 1) % n; keyFocus_ = true; }
        if (in.keyRepeat(KEY_DDOWN)) { sel_ = (sel_ + 1) % n; keyFocus_ = true; }
        if (in.action(input::Action::Select)) choose(sel_);
        // tap outside the sheet closes it
        if (in.touch.tap && in.touch.y < top()) closing_ = true;
        return true;
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        input::State* in = in_;
        in_ = nullptr;
        float e = 1 - powf(1 - anim_, 3);
        float slide = (1 - e) * 120 + close_ * 160;
        float y0 = top() + slide;
        rrect(0, y0, BOT_W, SCREEN_H - y0 + 20, 16, t.surface);
        pill(BOT_W / 2 - 18, y0 + 6, 36, 4, withAlpha(t.text, 0.25f));
        float y = y0 + 16;
        float tx = 14;
        if (!art_.empty() || !seed_.empty()) {
            artwork(art_.empty() ? nullptr : art::get(art_, art::Size::Small), 14, y, 36, 1, seed_);
            tx = 58;
        }
        text(title_, tx, y + 1, M, t.text, Left, BOT_W - tx - 14);
        text(subtitle_, tx, y + 20, XS, t.textDim, Left, BOT_W - tx - 14);
        y += 44;
        rect(14, y - 4, BOT_W - 28, 1, t.divider);
        for (size_t i = 0; i < items_.size(); i++) {
            const Item& it = items_[i];
            float ry = y + i * kRowH;
            bool held = in && it.enabled && in->heldIn(0, (int)ry, BOT_W, (int)kRowH);
            if (held || (keyFocus_ && (int)i == sel_)) rrect(8, ry, BOT_W - 16, kRowH - 2, 8, withAlpha(t.text, 0.08f));
            uint32_t c = it.enabled ? t.text : t.textFaint;
            icon(it.icon, 30, ry + kRowH / 2 - 1, 14, it.enabled ? t.accent : t.textFaint);
            text(it.label, 52, ry + kRowH / 2 - lineHeight(S) / 2 - 1, S, c, Left, BOT_W - 70);
            if (in && it.enabled && !closing_ && in->tapIn(0, (int)ry, BOT_W, (int)kRowH)) choose((int)i);
        }
    }

protected:
    static constexpr float kRowH = 30;
    float top() const { return SCREEN_H - 66 - items_.size() * kRowH; }

    void choose(int i)
    {
        if (i < 0 || i >= (int)items_.size() || !items_[i].enabled) return;
        pending_ = items_[i].fn;
        closing_ = true;
    }

    std::string title_, subtitle_, art_, seed_;
    std::vector<Item> items_;
    input::State* in_ = nullptr;
    int sel_ = 0;
    bool keyFocus_ = false;
    float anim_ = 0, close_ = 0;
    bool closing_ = false;
    std::function<void()> pending_;
};

class ConfirmDialog : public Overlay {
public:
    ConfirmDialog(std::string title, std::string body, std::string ok, std::function<void()> fn)
        : title_(std::move(title)), body_(std::move(body)), ok_(std::move(ok)), fn_(std::move(fn)) {}

    bool update(input::State& in, float dt) override
    {
        in_ = &in;
        anim_ = fminf(1, anim_ + dt * 8);
        if (done_) return false;
        if (in.action(input::Action::Back)) return false;
        if (in.action(input::Action::Select)) { if (fn_) fn_(); return false; }
        return true;
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        input::State* in = in_;
        in_ = nullptr;
        float s = 0.9f + 0.1f * anim_;
        float w = 280 * s, h = 150 * s;
        float x = (BOT_W - w) / 2, y = (SCREEN_H - h) / 2;
        shadow(x, y, w, h, 10, 0.5f);
        rrect(x, y, w, h, 14, t.surface);
        text(title_, BOT_W / 2, y + 14, M, t.text, Center, w - 20);
        const auto& lines = wrap(body_, textScale(S), w - 30, 4);
        for (size_t i = 0; i < lines.size(); i++)
            text(lines[i], BOT_W / 2, y + 40 + i * lineHeight(S), S, t.textDim, Center);
        if (button("Cancel", x + 14, y + h - 38, w / 2 - 20, 28, in, false)) done_ = true;
        if (button(ok_, x + w / 2 + 6, y + h - 38, w / 2 - 20, 28, in, true)) {
            done_ = true;
            if (fn_) fn_();
        }
    }

private:
    std::string title_, body_, ok_;
    std::function<void()> fn_;
    input::State* in_ = nullptr;
    float anim_ = 0;
    bool done_ = false;
};

class InfoPanel : public Overlay {
public:
    InfoPanel(std::string title, std::vector<std::string> lines) : title_(std::move(title)), lines_(std::move(lines)) {}

    bool update(input::State& in, float dt) override
    {
        anim_ = fminf(1, anim_ + dt * 8);
        if (in.action(input::Action::Back) || in.action(input::Action::Select) || in.touch.tap) return false;
        return true;
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        float h = 50 + lines_.size() * 16.f;
        if (h > 220) h = 220;
        float y = (SCREEN_H - h) / 2 + (1 - anim_) * 20;
        rrect(14, y, BOT_W - 28, h, 14, t.surface);
        text(title_, BOT_W / 2, y + 10, M, t.text, Center, BOT_W - 50);
        for (size_t i = 0; i < lines_.size() && 36 + i * 16 < h - 12; i++)
            text(lines_[i], 26, y + 36 + i * 16, S, t.textDim, Left, BOT_W - 52);
        text("Tap or press B to close", BOT_W / 2, y + h - 14, XS, t.textFaint, Center);
    }

private:
    std::string title_;
    std::vector<std::string> lines_;
    float anim_ = 0;
};

} // namespace

std::unique_ptr<Overlay> makeQuickMenu()
{
    App& a = App::get();
    PlayerModel& p = a.player;
    std::string sub = p.st.hasPlayback ? p.st.track.name + "  \xC2\xB7  " + p.st.track.artistLine() : "Nothing playing";
    Sheet* s = new Sheet("Quick menu", sub);
    s->add(Icon::Home, "Home", [] { App::get().popToRoot(); });
    s->add(Icon::Play, "Now Playing", [] { App::get().goPlayer(); });
    s->add(Icon::Search, "Search", [] { App::get().goSearch(); });
    s->add(Icon::Library, "Your Library", [] { App::get().goLibrary(); });
    s->add(Icon::Lyrics, "Lyrics", [] { App::get().goLyrics(); });
    s->add(Icon::Devices, "Devices", [] { App::get().goDevices(); });
    s->add(Icon::Logout, "Exit Waveline", [] { App::get().requestQuit(); });
    return std::unique_ptr<Overlay>(s);
}

std::unique_ptr<Overlay> makeTrackActions(const Track& t, const std::string& contextUri, int indexInContext,
                                          std::vector<std::string> contextUris)
{
    Sheet* s = new Sheet(t.name, t.artistLine() + (t.albumName.empty() ? "" : "  \xC2\xB7  " + t.albumName),
                         t.images.best(64), t.albumId);
    Track tr = t;
    bool playable = !t.isLocal && !t.uri.empty();
    s->add(Icon::Play, "Play", [tr, contextUri, indexInContext, contextUris] {
        App& a = App::get();
        if (!contextUris.empty()) {
            int idx = 0;
            for (size_t i = 0; i < contextUris.size(); i++)
                if (contextUris[i] == tr.uri) idx = (int)i;
            a.player.playTracks(contextUris, idx);
        } else if (!contextUri.empty() && contextUri.find(":artist:") == std::string::npos) {
            a.player.playContext(contextUri, tr.uri, indexInContext);
        } else {
            a.player.playTracks({tr.uri}, 0);
        }
    }, playable);
    s->add(Icon::Queue, "Add to queue", [tr] { App::get().player.addToQueue(tr); }, playable);
    s->add(Icon::Album, "Go to album", [tr] { App::get().push(makeAlbumById(tr.albumId, tr.albumName)); },
           !tr.albumId.empty());
    s->add(Icon::Artist, tr.artists.size() > 1 ? "Go to artist (" + tr.artists[0].name + ")" : "Go to artist",
           [tr] { App::get().push(makeArtistById(tr.artists[0].id, tr.artists[0].name)); },
           !tr.artists.empty() && !tr.artists[0].id.empty());
    s->add(Icon::Info, "Song info", [tr] {
        std::vector<std::string> lines = {"Artist: " + tr.artistLine(), "Album: " + tr.albumName,
                                          "Length: " + util::formatDuration(tr.durationMs)};
        if (tr.trackNumber > 0) lines.push_back(util::printf("Track %d", tr.trackNumber));
        if (tr.explicitContent) lines.push_back("Explicit");
        if (!tr.playable) lines.push_back("Not playable in your region");
        lines.push_back("URI: " + tr.uri);
        App::get().openOverlay(makeInfo(tr.name, lines));
    });
    return std::unique_ptr<Overlay>(s);
}

std::unique_ptr<Overlay> makeConfirm(const std::string& title, const std::string& body, const std::string& okLabel,
                                     std::function<void()> onOk)
{
    return std::unique_ptr<Overlay>(new ConfirmDialog(title, body, okLabel, std::move(onOk)));
}

std::unique_ptr<Overlay> makeInfo(const std::string& title, const std::vector<std::string>& lines)
{
    return std::unique_ptr<Overlay>(new InfoPanel(title, lines));
}

} // namespace app
