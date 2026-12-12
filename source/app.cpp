// Waveline - application core
#include "app.h"

#include "artwork/cache.h"
#include "core/settings.h"
#include "core/util.h"
#include "networking/network.h"
#include "spotify/auth.h"
#include "ui/gfx.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <cmath>
#include <cstring>

namespace app {

using namespace spotify;

void Screen::drawTop() { ui::nowPlayingTop(false); }

// =================================================================================
// PlayerModel
// =================================================================================
int PlayerModel::progress() const
{
    uint64_t now = util::nowMs();
    int p = st.progressNow(now);
    if (corrMs_ && st.isPlaying && now < corrAtMs_ + kCorrFadeMs)
        p += (int)((int64_t)corrMs_ * (int64_t)(corrAtMs_ + kCorrFadeMs - now) / kCorrFadeMs);
    return p < 0 ? 0 : p;
}

void PlayerModel::pollSoon(int ms)
{
    uint64_t t = util::nowMs() + (uint64_t)ms;
    if (t < nextPollMs_) nextPollMs_ = t;
}

void PlayerModel::update(bool fast)
{
    uint64_t now = util::nowMs();

    // Debounced volume changes
    if (pendingVolume_ >= 0 && now >= volumeSendAt_) {
        int v = pendingVolume_;
        pendingVolume_ = -1;
        runCommand("volume", [v](ApiError& e) { return api::setVolume(v, e); });
    }

    // Poll near the end of the track so the next song appears promptly.
    if (st.hasPlayback && st.isPlaying && st.track.durationMs > 0) {
        int left = st.track.durationMs - progress();
        if (left < 300 && trackEndPollDone_ != st.sampledAtMs) {
            trackEndPollDone_ = st.sampledAtMs;
            pollSoon(700);
        }
    }

    if (inFlight_ || now < nextPollMs_ || Auth::get().state() != AuthState::Ready) return;
    inFlight_ = true;
    unsigned gen = cmdGen_;
    net::submit(net::Lane::Player, [this, gen, fast] {
        PlaybackState s;
        ApiError e;
        bool ok = api::playback(s, e);
        net::postToMain([this, gen, s, e, ok, fast] {
            inFlight_ = false;
            uint64_t now2 = util::nowMs();
            int interval;
            if (!ok) {
                lastError = e.kind;
                interval = e.kind == ErrKind::RateLimited ? e.retryAfterSec * 1000 + 500
                         : e.kind == ErrKind::AuthRevoked ? 60000
                         : 5000;
                if (e.kind == ErrKind::AuthRevoked) App::get().apiError(e);
            } else {
                lastError = ErrKind::None;
                loaded = true;
                if (gen == cmdGen_) {  // ignore results that raced with a command
                    bool changed = s.track.id != lastTrackId_;
                    bool glide = !changed && st.isPlaying && s.isPlaying;
                    int shown = progress();
                    st = s;
                    // Small disagreements are eased in (always still moving forward);
                    // big ones (a seek on another device) jump.
                    uint64_t t = util::nowMs();
                    int err = shown - st.progressNow(t);
                    corrMs_ = glide && err > -1200 && err < 1000 ? err : 0;
                    corrAtMs_ = t;
                    if (volumeShown >= 0 && util::nowMs() > volumeHudUntil) volumeShown = -1;
                    if (changed) onTrackChanged();
                }
                // The lyrics and now-playing screens check every second, so a pause or
                // seek made on another device shows up (and the lyrics stop) almost at once.
                interval = !st.hasPlayback ? 6000 : st.isPlaying ? (fast ? 1000 : 3000) : (fast ? 1500 : 5000);
            }
            nextPollMs_ = now2 + (uint64_t)interval;
        });
    }, "poll");
}

void PlayerModel::onTrackChanged()
{
    lastTrackId_ = st.track.id;
    likedKnown = false;
    queueLoaded = false;
    std::string uri = st.track.uri;
    if (!uri.empty() && !st.track.isLocal) {
        net::submit(net::Lane::Content, [this, uri] {
            bool saved = false;
            ApiError e;
            bool ok = api::isSaved(uri, saved, e);
            net::postToMain([this, uri, saved, ok] {
                if (ok && st.track.uri == uri) { liked = saved; likedKnown = true; }
            });
        }, "liked");
    }
    if (Settings::get().lyricsPrefetch || App::get().isTop("lyrics")) App::get().lyrics.request(st.track);
}

void PlayerModel::runCommand(const char* key, Cmd cmd, std::function<void()> onOk, bool playCommand)
{
    cmdGen_++;
    std::string lastDevice = Settings::get().lastDeviceId;
    net::submit(net::Lane::Player, [this, cmd, onOk, playCommand, lastDevice] {
        ApiError e;
        bool ok = cmd(e);
        // No active device: wake the last used (or any available) device and retry.
        if (!ok && e.kind == ErrKind::NoDevice && playCommand) {
            std::vector<Device> devs;
            ApiError de;
            if (api::devices(devs, de) && !devs.empty()) {
                const Device* pick = &devs[0];
                for (auto& d : devs)
                    if (d.id == lastDevice) pick = &d;
                ApiError te;
                if (api::transfer(pick->id, false, te)) {
                    util::sleepMs(600);
                    ok = cmd(e);
                }
            }
        }
        net::postToMain([this, ok, e, onOk] {
            if (ok) {
                if (onOk) onOk();
            } else {
                App::get().apiError(e);
            }
            pollSoon(ok ? 450 : 0);
        });
    }, key);
}

void PlayerModel::togglePlay()
{
    if (!st.hasPlayback) {
        runCommand("play", [](ApiError& e) { return api::play(e); }, nullptr, true);
        return;
    }
    bool wasPlaying = st.isPlaying;
    if (wasPlaying && !st.canPause) return;
    // optimistic
    st.progressMs = progress();
    corrMs_ = 0;
    st.sampledAtMs = util::nowMs();
    st.isPlaying = !wasPlaying;
    if (wasPlaying) runCommand("play", [](ApiError& e) { return api::pause(e); });
    else runCommand("play", [](ApiError& e) { return api::play(e); }, nullptr, true);
}

void PlayerModel::next()
{
    if (st.hasPlayback && !st.canSkipNext) { App::get().toast("Skipping isn't allowed here."); return; }
    runCommand("skip", [](ApiError& e) { return api::next(e); });
}

void PlayerModel::previous()
{
    // Like most players: restart the song if we're more than 3 s in.
    if (st.hasPlayback && progress() > 3000 && st.canSeek) {
        seek(0);
        return;
    }
    runCommand("skip", [](ApiError& e) { return api::previous(e); });
}

void PlayerModel::seek(int ms)
{
    if (!st.hasPlayback) return;
    if (!st.canSeek) { App::get().toast("Seeking isn't allowed for this item."); return; }
    if (ms < 0) ms = 0;
    if (st.track.durationMs > 0 && ms > st.track.durationMs - 500) ms = st.track.durationMs - 500;
    st.progressMs = ms;
    st.sampledAtMs = util::nowMs();
    corrMs_ = 0;
    runCommand("seek", [ms](ApiError& e) { return api::seek(ms, e); });
}

void PlayerModel::seekRelative(int deltaMs) { seek(progress() + deltaMs); }

void PlayerModel::setVolume(int v)
{
    if (!st.hasPlayback) return;
    if (!st.device.supportsVolume) {
        App::get().toast(st.device.name + " doesn't support remote volume.");
        return;
    }
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    volumeShown = v;
    st.device.volume = v;
    volumeHudUntil = util::nowMs() + 1500;
    pendingVolume_ = v;
    volumeSendAt_ = util::nowMs() + 250;
}

void PlayerModel::changeVolume(int delta)
{
    int base = volumeShown >= 0 ? volumeShown : st.device.volume >= 0 ? st.device.volume : 50;
    setVolume(base + delta);
}

void PlayerModel::toggleShuffle()
{
    if (!st.hasPlayback) return;
    bool on = !st.shuffle;
    st.shuffle = on;
    runCommand("shuffle", [on](ApiError& e) { return api::setShuffle(on, e); },
               [on] { App::get().toast(on ? "Shuffle on" : "Shuffle off"); });
}

void PlayerModel::cycleRepeat()
{
    if (!st.hasPlayback) return;
    std::string m = st.repeat == "off" ? "context" : st.repeat == "context" ? "track" : "off";
    st.repeat = m;
    runCommand("repeat", [m](ApiError& e) { return api::setRepeat(m, e); },
               [m] { App::get().toast(m == "off" ? "Repeat off" : m == "track" ? "Repeating this song" : "Repeat on"); });
}

void PlayerModel::toggleLike()
{
    if (!st.hasPlayback || st.track.uri.empty() || st.track.isLocal) return;
    bool save = !liked;
    liked = save;
    likedKnown = true;
    std::string uri = st.track.uri;
    net::submit(net::Lane::Content, [this, uri, save] {
        ApiError e;
        bool ok = api::setSaved(uri, save, e);
        net::postToMain([this, ok, e, save, uri] {
            if (ok) {
                App::get().toast(save ? "Added to Liked Songs" : "Removed from Liked Songs", ToastKind::Success);
            } else {
                if (st.track.uri == uri) liked = !save;
                App::get().apiError(e);
            }
        });
    });
}

void PlayerModel::playContext(const std::string& ctx, const std::string& offsetUri, int index)
{
    runCommand("playctx",
               [ctx, offsetUri, index](ApiError& e) { return api::playContext(ctx, offsetUri, index, e); },
               nullptr, true);
}

void PlayerModel::playTracks(const std::vector<std::string>& uris, int index)
{
    if (uris.empty()) return;
    runCommand("playctx", [uris, index](ApiError& e) { return api::playUris(uris, index, e); }, nullptr, true);
}

void PlayerModel::addToQueue(const Track& t)
{
    std::string uri = t.uri, name = t.name;
    runCommand("queue",
               [uri](ApiError& e) { return api::addToQueue(uri, e); },
               [this, name] {
                   App::get().toast("Added to queue: " + name, ToastKind::Success);
                   queueLoaded = false;
               },
               true);
}

void PlayerModel::transferTo(const Device& d)
{
    std::string id = d.id, name = d.name;
    bool play = st.isPlaying || !st.hasPlayback;
    Settings::get().lastDeviceId = id;
    Settings::get().save();
    runCommand("transfer", [id, play](ApiError& e) { return api::transfer(id, play, e); },
               [this, name] {
                   App::get().toast("Playing on " + name, ToastKind::Success);
                   refreshDevices();
               });
}

void PlayerModel::refreshDevices()
{
    devicesLoading = true;
    net::submit(net::Lane::Content, [this] {
        std::vector<Device> d;
        ApiError e;
        bool ok = api::devices(d, e);
        net::postToMain([this, d, e, ok] {
            devicesLoading = false;
            if (ok) { devices = d; devicesLoaded = true; }
            else App::get().apiError(e);
        });
    }, "devices");
}

void PlayerModel::refreshQueue()
{
    queueLoading = true;
    net::submit(net::Lane::Content, [this] {
        QueueState q;
        ApiError e;
        bool ok = api::queue(q, e);
        net::postToMain([this, q, e, ok] {
            queueLoading = false;
            queueError = e;
            if (ok) { queue = q; queueLoaded = true; }
        });
    }, "queue");
}

// =================================================================================
// LyricsModel
// =================================================================================
void LyricsModel::request(const Track& t, bool force)
{
    if (t.id.empty() || t.isEpisode) return;
    if (!force && (requested_ == t.id)) return;
    requested_ = t.id;
    loading = true;
    lyrics::Query q{t.id, t.name, t.artistLine(), t.albumName, t.durationMs};
    bool synced = Settings::get().lyricsPreferSynced;
    net::submit(net::Lane::Content, [this, q, synced] {
        lyrics::Lyrics l = lyrics::fetch(q, synced);
        net::postToMain([this, l] {
            if (l.trackId != requested_) return;   // track changed meanwhile
            current = l;
            loading = false;
        });
    }, "lyrics");
}

// =================================================================================
// App
// =================================================================================
App& App::get()
{
    static App a;
    return a;
}

bool App::isTop(const char* id) const
{
    return top() && strcmp(top()->id(), id) == 0;
}

void App::push(std::unique_ptr<Screen> s)
{
    if (!s) return;
    if (top() && strcmp(top()->id(), s->id()) == 0 && strcmp(s->id(), "collection") != 0) return;
    stack_.push_back(std::move(s));
    stack_.back()->onEnter();
    transition_ = 0;
    transitionDir_ = 1;
}

void App::pop()
{
    if (stack_.size() <= 1) return;
    graveyard_.push_back(std::move(stack_.back()));
    stack_.pop_back();
    if (top()) top()->onResume();
    transition_ = 0;
    transitionDir_ = -1;
}

void App::popToRoot()
{
    while (stack_.size() > 1) {
        graveyard_.push_back(std::move(stack_.back()));
        stack_.pop_back();
    }
    if (top()) top()->onResume();
    transition_ = 0;
    transitionDir_ = -1;
}

void App::replace(std::unique_ptr<Screen> s)
{
    for (auto& x : stack_) graveyard_.push_back(std::move(x));
    stack_.clear();
    stack_.push_back(std::move(s));
    stack_.back()->onEnter();
    transition_ = 0;
    transitionDir_ = 1;
}

void App::closeScreens()
{
    overlays_.clear();
    overlayGraveyard_.clear();
    while (!stack_.empty()) stack_.pop_back();   // newest first
    graveyard_.clear();
}

void App::openOverlay(std::unique_ptr<Overlay> o) { overlays_.push_back(std::move(o)); }

void App::toast(const std::string& msg, ToastKind kind)
{
    if (!toasts_.empty() && toasts_.back().text == msg) { toasts_.back().age = 0; return; }
    toasts_.push_back(Toast{msg, kind, 0});
    if (toasts_.size() > 3) toasts_.erase(toasts_.begin());
}

void App::apiError(const ApiError& e)
{
    if (e.kind == ErrKind::None) return;
    toast(describe(e), ToastKind::Error);
    if (e.kind == ErrKind::AuthRevoked && !isTop("signin")) openSignIn();
}

void App::goSearch()
{
    if (isTop("search")) return;
    for (size_t i = 0; i < stack_.size(); i++) {
        if (strcmp(stack_[i]->id(), "search") == 0) {
            while (stack_.size() > i + 1) pop();
            return;
        }
    }
    push(makeSearch());
}

void App::goLyrics()
{
    if (isTop("lyrics")) { pop(); return; }
    push(makeLyrics());
}

void App::goPlayer()
{
    if (isTop("player")) return;
    push(makePlayer());
}

void App::goSettings()
{
    if (isTop("settings")) return;
    push(makeSettings());
}

void App::goLibrary()
{
    if (isTop("library")) return;
    push(makeLibrary());
}

void App::goQueue()
{
    if (isTop("queue")) return;
    push(makeQueue());
}

void App::goDevices()
{
    if (isTop("devices")) return;
    push(makeDevices());
}

void App::openSignIn()
{
    closeOverlays();
    replace(makeSignIn());
}

void App::onSignedIn()
{
    replace(makeHome());
    player.loaded = false;
    player.pollSoon(0);
    userLoaded = false;
    recentLoaded = false;
    refreshUser();
    refreshRecent(false);
    toast("Connected to Spotify", ToastKind::Success);
}

void App::refreshUser()
{
    net::submit(net::Lane::Content, [this] {
        User u;
        ApiError e;
        bool ok = api::me(u, e);
        net::postToMain([this, u, ok] {
            if (!ok) return;
            user = u;
            userLoaded = true;
            Auth::get().setDisplayName(u.displayName);
        });
    }, "me");
}

void App::refreshRecent(bool cacheFirst)
{
    if (cacheFirst) {
        std::vector<PlayHistoryItem> v;
        ApiError e;
        if (api::recentlyPlayed(v, e, true)) { recent = v; recentLoaded = true; }
    }
    net::submit(net::Lane::Content, [this] {
        std::vector<PlayHistoryItem> v;
        ApiError e;
        bool ok = api::recentlyPlayed(v, e);
        net::postToMain([this, v, ok] {
            if (ok) { recent = v; recentLoaded = true; }
        });
    }, "recent");
}

void App::update(input::State& in, float dt)
{
    graveyard_.clear();
    overlayGraveyard_.clear();
    ui::tickTheme(dt);
    if (transition_ < 1) transition_ = fminf(1, transition_ + dt * (Settings::get().animations ? 5.5f : 100.f));
    for (auto& t : toasts_) t.age += dt;
    while (!toasts_.empty() && toasts_.front().age > 3.2f) toasts_.erase(toasts_.begin());

    uint64_t now = util::nowMs();
    if (now - lastWifiCheck_ > 1000) {
        lastWifiCheck_ = now;
        bool ok = net::wifiConnected();
        if (ok != wifiOk) toast(ok ? "Wi-Fi connected" : "Wi-Fi disconnected", ok ? ToastKind::Success : ToastKind::Error);
        if (ok && !wifiOk) player.pollSoon(500);
        wifiOk = ok;
    }

    bool signedIn = Auth::get().state() == AuthState::Ready;
    if (signedIn) player.update(top() && top()->fastPolling());

    // Overlays first (topmost gets input)
    if (!overlays_.empty()) {
        Overlay* o = overlays_.back().get();
        bool keep = o->update(in, dt);
        bool modal = o->modal();
        if (!keep) {
            // overlays may have opened another overlay; remove this one specifically
            // (it may already be gone if its callback closed all overlays)
            for (auto it = overlays_.begin(); it != overlays_.end(); ++it)
                if (it->get() == o) { overlayGraveyard_.push_back(std::move(*it)); overlays_.erase(it); break; }
        }
        if (modal) in.consumed = true;
    }

    // Global actions (not while signed out)
    if (!in.consumed && signedIn && !isTop("signin")) {
        using input::Action;
        if (in.action(Action::QuickMenu)) { openOverlay(makeQuickMenu()); in.consumed = true; }
        else if (in.action(Action::Settings)) { goSettings(); in.consumed = true; }
        else if (in.action(Action::Search) && !(top() && top()->handlesSearchKey())) { goSearch(); in.consumed = true; }
        else if (in.action(Action::Lyrics) && !(top() && top()->handlesLyricsKey())) { goLyrics(); in.consumed = true; }
        else if (in.action(Action::PrevTrack)) { player.previous(); }
        else if (in.action(Action::NextTrack)) { player.next(); }
        else if (in.action(Action::VolumeDown)) { player.changeVolume(-Settings::get().volumeStep); }
        else if (in.action(Action::VolumeUp)) { player.changeVolume(Settings::get().volumeStep); }
        else if (in.action(Action::PlayPause)) { player.togglePlay(); }
    }
    // Held volume keys repeat
    if (!in.consumed && signedIn) {
        static uint64_t volRepeat = 0;
        uint32_t vd = input::Controls::get().binding(input::Action::VolumeDown);
        uint32_t vu = input::Controls::get().binding(input::Action::VolumeUp);
        if (((vd && (in.held & vd)) || (vu && (in.held & vu))) && !(in.down & (vd | vu))) {
            if (now - volRepeat > 140 && now - player.volumeHudUntil + 1500 > 350) {
                volRepeat = now;
                player.changeVolume((in.held & vu) ? Settings::get().volumeStep : -Settings::get().volumeStep);
            }
        }
    }

    if (top()) top()->update(in, dt);
}

void App::drawToasts()
{
    const ui::Theme& t = ui::theme();
    float y = ui::HEADER_H + 6;
    for (auto& ts : toasts_) {
        float a = ts.age < 0.2f ? ts.age / 0.2f : ts.age > 2.8f ? (3.2f - ts.age) / 0.4f : 1.f;
        a = fmaxf(0, fminf(1, a));
        const auto& lines = ui::wrap(ts.text, ui::textScale(ui::S), 270, 3);
        float h = 12 + lines.size() * ui::lineHeight(ui::S);
        float slide = (1 - a) * -8;
        uint32_t bg = ts.kind == ToastKind::Error ? ui::mix(t.surface2, t.danger, 0.35f)
                    : ts.kind == ToastKind::Success ? ui::mix(t.surface2, t.success, 0.25f) : t.surface2;
        ui::shadow(14, y + slide, 292, h, 6, 0.35f * a);
        ui::rrect(14, y + slide, 292, h, 10, ui::withAlpha(bg, 0.97f * a));
        ui::Icon ic = ts.kind == ToastKind::Error ? ui::Icon::Info : ts.kind == ToastKind::Success ? ui::Icon::Check : ui::Icon::Note;
        ui::icon(ic, 28, y + slide + h / 2, 12, ui::withAlpha(t.text, a));
        for (size_t i = 0; i < lines.size(); i++)
            ui::text(lines[i], 42, y + slide + 6 + i * ui::lineHeight(ui::S), ui::S, ui::withAlpha(t.text, a));
        y += h + 6;
    }
}

void App::draw()
{
    ui::beginFrame();
    ui::beginTop();
    Overlay* ov = overlays_.empty() ? nullptr : overlays_.back().get();
    if (top()) top()->drawTop();
    if (ov) ov->drawTop();

    // Volume HUD on the top screen
    if (player.volumeShown >= 0 && util::nowMs() < player.volumeHudUntil) {
        const ui::Theme& t = ui::theme();
        float x = ui::TOP_W / 2 - 90, y = 200;
        ui::rrect(x, y, 180, 28, 14, ui::withAlpha(t.surface2, 0.95f));
        ui::icon(player.volumeShown == 0 ? ui::Icon::VolumeMute : ui::Icon::Volume, x + 18, y + 14, 14, t.text);
        ui::progressBar(x + 34, y + 12, 108, 4, player.volumeShown / 100.f, t.accent, ui::withAlpha(t.text, 0.2f));
        ui::text(util::printf("%d", player.volumeShown), x + 166, y + 6, ui::S, t.text, ui::Right);
    }

    ui::beginBottom();
    float e = 1 - powf(1 - transition_, 3);   // ease-out cubic
    float off = (1 - e) * 26 * transitionDir_;
    if (top()) {
        ui::pushOffset(off, 0);
        top()->drawBottom();
        ui::popOffset();
        if (transition_ < 1) ui::rect(0, 0, ui::BOT_W, ui::SCREEN_H, ui::withAlpha(ui::theme().bg, (1 - e) * 0.6f));
    }
    // By index: an overlay's button may open or close overlays while it is drawn.
    for (size_t i = 0; i < overlays_.size(); i++) {
        Overlay* o = overlays_[i].get();
        if (o->modal()) ui::rect(0, 0, ui::BOT_W, ui::SCREEN_H, ui::rgba(0, 0, 0, 120));
        o->drawBottom();
    }
    drawToasts();
    ui::endFrame();
}

} // namespace app
