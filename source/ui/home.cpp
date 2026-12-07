// Waveline - Home screen
#include "app.h"
#include "artwork/cache.h"
#include "core/util.h"
#include "spotify/auth.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <cmath>
#include <ctime>
#include <set>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

struct RecentTile {
    std::string title, subtitle, art, contextUri, contextType, trackUri, seed;
    Track track;
};

class HomeScreen : public Screen {
public:
    const char* id() const override { return "home"; }

    void onEnter() override
    {
        App& a = App::get();
        if (!a.userLoaded) a.refreshUser();
        a.refreshRecent(true);
    }

    void onResume() override
    {
        // Refresh "recently played" when coming back, at most every 30 s.
        if (util::nowMs() - lastRefresh_ > 30000) {
            lastRefresh_ = util::nowMs();
            App::get().refreshRecent(false);
        }
    }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        rebuildTiles();
        // keyboard focus: 0 = search bar, 1..4 = shortcuts, 5.. = recent tiles
        int n = 5 + (int)tiles_.size();
        int old = focus_;
        if (in.keyRepeat(KEY_DRIGHT)) focus_ = focus_ == 0 ? 1 : focus_ + 1;
        if (in.keyRepeat(KEY_DLEFT)) focus_ = focus_ > 1 ? focus_ - 1 : focus_;
        if (in.keyRepeat(KEY_DDOWN)) focus_ = focus_ == 0 ? 1 : focus_ <= 4 ? 5 : focus_;
        if (in.keyRepeat(KEY_DUP)) focus_ = focus_ >= 5 ? 1 : 0;
        if (focus_ >= n) focus_ = n - 1;
        if (focus_ != old) keyFocus_ = true;
        if (focus_ >= 5) {
            float want = (focus_ - 5) * 70.f - 100;
            if (want < 0) want = 0;
            if (want > maxRecentScroll()) want = maxRecentScroll();
            recentScroll_ = want;
        }
        if (in.action(input::Action::Select)) activate(focus_, false);
        if (in.action(input::Action::Back)) { /* root: nothing */ }

        // horizontal drag for the recent shelf
        const input::Touch& t = in.touch;
        if (t.pressed && t.y >= 130 && t.y < 200) { dragStart_ = recentScroll_; dragging_ = true; }
        if (dragging_ && t.down && t.moved) {
            recentScroll_ = dragStart_ - (t.x - t.startX);
            recentVel_ = 0;
        }
        if (t.released) dragging_ = false;
        if (!dragging_) {
            if (recentScroll_ < 0) recentScroll_ += -recentScroll_ * fminf(1, dt * 12);
            float ms = maxRecentScroll();
            if (recentScroll_ > ms) recentScroll_ += (ms - recentScroll_) * fminf(1, dt * 12);
        }
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        // --- header: greeting + connection indicator
        time_t now = ::time(nullptr);
        int hour = localtime(&now)->tm_hour;
        std::string greet = hour < 5 ? "Good night" : hour < 12 ? "Good morning" : hour < 18 ? "Good afternoon" : "Good evening";
        std::string name = a.userLoaded ? a.user.displayName : Auth::get().displayName();
        text(name.empty() ? greet : greet + ", " + name, 12, 6, M, t.text, Left, 230);
        bool online = a.wifiOk && a.player.lastError != ErrKind::Offline && a.player.lastError != ErrKind::AuthRevoked;
        uint32_t dot = !a.player.loaded ? t.warning : online ? t.success : t.danger;
        float pulse = 0.5f + 0.5f * sinf(ui::time() * 2.5f);
        circle(14, 28, 3 + pulse, withAlpha(dot, 0.35f));
        circle(14, 28, 3, dot);
        text(!a.player.loaded ? "Connecting\xE2\x80\xA6" : online ? "Connected to Spotify" : "Offline", 22, 22, XS,
             t.textDim);
        if (headerButton(0, Icon::Settings, in)) { a.goSettings(); return; }

        // --- search bar
        float sy = 40;
        bool sHeld = in && in->heldIn(10, (int)sy, 300, 26);
        pill(10, sy, 300, 26, sHeld ? t.surfaceHi : t.surface2);
        if (keyFocus_ && focus_ == 0) {
            pill(8, sy - 2, 304, 30, withAlpha(t.accent, 0.5f));
            pill(10, sy, 300, 26, sHeld ? t.surfaceHi : t.surface2);
        }
        icon(Icon::Search, 28, sy + 13, 13, t.textDim);
        text("Search songs, artists, albums\xE2\x80\xA6", 42, sy + 6, S, t.textDim, Left, 250);
        if (in && in->tapIn(10, (int)sy, 300, 26)) { activate(0, false); return; }

        // --- shortcut tiles
        struct Tile { Icon ic; const char* label; };
        Tile tiles[4] = {{Icon::Library, "Library"}, {Icon::Lyrics, "Lyrics"}, {Icon::Queue, "Queue"},
                         {Icon::Devices, "Devices"}};
        float ty = 74, tw = 72, th = 46;
        for (int i = 0; i < 4; i++) {
            float tx = 10 + i * (tw + 4.6f);
            bool held = in && in->heldIn((int)tx, (int)ty, (int)tw, (int)th);
            uint32_t c0 = mix(t.surface2, i % 2 ? t.accent2 : t.accent, 0.22f);
            if (held) c0 = mix(c0, t.text, 0.1f);
            if (keyFocus_ && focus_ == i + 1) rrect(tx - 2, ty - 2, tw + 4, th + 4, 12, withAlpha(t.accent, 0.6f));
            rrect(tx, ty, tw, th, 10, c0);
            icon(tiles[i].ic, tx + tw / 2, ty + 17, 16, t.text);
            text(tiles[i].label, tx + tw / 2, ty + 29, XS, t.text, Center);
            if (in && in->tapIn((int)tx, (int)ty, (int)tw, (int)th)) { activate(i + 1, false); return; }
        }

        // --- recently played shelf
        float ry = 128;
        text("Recently played", 12, ry, S, t.text);
        if (!a.recentLoaded) {
            spinner(160, ry + 40, 8, t.accent);
        } else if (tiles_.empty()) {
            text("Play something on Spotify and it will show up here.", 12, ry + 30, XS, t.textDim, Left, 296);
        } else {
            float ix = 12 - recentScroll_;
            for (size_t i = 0; i < tiles_.size(); i++) {
                float x = ix + i * 70;
                if (x > BOT_W) break;
                if (x + 60 < 0) continue;
                const RecentTile& rt = tiles_[i];
                bool held = in && in->heldIn((int)x, (int)ry + 18, 60, 60) && !dragging_moved(in);
                float s = held ? 56 : 60;
                if (keyFocus_ && focus_ == (int)i + 5) rrect(x - 3, ry + 15, 66, 66, 6, withAlpha(t.accent, 0.7f));
                artwork(art::get(rt.art, art::Size::Medium), x + (60 - s) / 2, ry + 18 + (60 - s) / 2, s, 1, rt.seed);
                text(rt.title, x, ry + 80, XS, t.text, Left, 62);
                if (in && in->tapIn((int)x, (int)ry + 18, 60, 74)) { activate((int)i + 5, false); return; }
                if (in && in->touch.longPress && in->touch.startX >= x && in->touch.startX < x + 60 &&
                    in->touch.startY >= ry + 18 && in->touch.startY < ry + 92) {
                    activate((int)i + 5, true);
                    return;
                }
            }
        }

        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    static bool dragging_moved(input::State* in) { return in && in->touch.moved; }

    float maxRecentScroll() const
    {
        float content = tiles_.size() * 70.f + 12;
        return content > BOT_W ? content - BOT_W : 0;
    }

    void rebuildTiles()
    {
        App& a = App::get();
        if (builtFrom_ == a.recent.size() && builtStamp_ == (a.recent.empty() ? "" : a.recent[0].playedAt)) return;
        builtFrom_ = a.recent.size();
        builtStamp_ = a.recent.empty() ? "" : a.recent[0].playedAt;
        tiles_.clear();
        std::set<std::string> seen;
        for (auto& h : a.recent) {
            std::string key = h.contextUri.empty() ? h.track.uri : h.contextUri;
            if (!seen.insert(key).second) continue;
            RecentTile rt;
            rt.track = h.track;
            rt.contextUri = h.contextUri;
            rt.contextType = h.contextType;
            rt.trackUri = h.track.uri;
            rt.art = h.track.images.best(128);
            rt.seed = key;
            if (h.contextType == "album") { rt.title = h.track.albumName; rt.subtitle = "Album"; }
            else if (h.contextType == "artist") { rt.title = h.track.artistLine(); rt.subtitle = "Artist"; }
            else if (h.contextType == "playlist") { rt.title = h.track.name; rt.subtitle = "From a playlist"; }
            else { rt.title = h.track.name; rt.subtitle = h.track.artistLine(); }
            tiles_.push_back(rt);
            if (tiles_.size() >= 16) break;
        }
    }

    void activate(int f, bool playNow)
    {
        App& a = App::get();
        switch (f) {
        case 0: a.goSearch(); return;
        case 1: a.goLibrary(); return;
        case 2: a.goLyrics(); return;
        case 3: a.goQueue(); return;
        case 4: a.goDevices(); return;
        default: break;
        }
        int i = f - 5;
        if (i < 0 || i >= (int)tiles_.size()) return;
        const RecentTile& rt = tiles_[i];
        if (playNow || rt.contextUri.empty()) {
            if (!rt.contextUri.empty()) a.player.playContext(rt.contextUri, rt.contextType == "artist" ? "" : rt.trackUri);
            else a.player.playTracks({rt.trackUri}, 0);
            return;
        }
        std::string id = idFromUri(rt.contextUri);
        if (rt.contextType == "album") a.push(makeAlbumById(id, rt.title));
        else if (rt.contextType == "artist") a.push(makeArtistById(id, rt.title));
        else if (rt.contextType == "playlist") {
            Playlist p;
            p.id = id;
            p.uri = rt.contextUri;
            p.name = "Playlist";
            p.images = rt.track.images;
            a.push(makePlaylist(p));
        } else {
            a.openOverlay(makeTrackActions(rt.track, "", -1));
        }
    }

    input::State* in_ = nullptr;
    std::vector<RecentTile> tiles_;
    size_t builtFrom_ = (size_t)-1;
    std::string builtStamp_;
    int focus_ = 0;
    bool keyFocus_ = false;
    float recentScroll_ = 0, recentVel_ = 0, dragStart_ = 0;
    bool dragging_ = false;
    uint64_t lastRefresh_ = 0;
};

} // namespace

std::unique_ptr<Screen> makeHome() { return std::unique_ptr<Screen>(new HomeScreen()); }

} // namespace app
