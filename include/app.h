// Waveline - application core: screen stack, overlays, toasts, shared models
#pragma once

#include "input/controls.h"
#include "lyrics/lrclib.h"
#include "spotify/api.h"
#include "spotify/types.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {

// ---- screens & overlays ---------------------------------------------------------------
class Screen {
public:
    virtual ~Screen() { *alive_ = false; }
    virtual const char* id() const = 0;
    virtual void onEnter() {}
    virtual void onResume() {}                    // became top of stack again
    virtual void update(input::State& in, float dt) = 0;
    virtual void drawBottom() = 0;
    virtual void drawTop();                       // default: Now Playing hero
    virtual bool miniPlayer() const { return true; }
    virtual bool fastPolling() const { return false; }  // poll playback more often
    virtual bool handlesSearchKey() const { return false; }
    virtual bool handlesLyricsKey() const { return false; }

protected:
    // Network replies can arrive after the screen was closed. Capture alive_ in
    // net::postToMain callbacks and return early when it is false.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

class Overlay {
public:
    virtual ~Overlay() = default;
    // Return false to close. Overlays get input before the screen.
    virtual bool update(input::State& in, float dt) = 0;
    virtual void drawBottom() = 0;
    virtual void drawTop() {}
    virtual bool modal() const { return true; }   // blocks input to the screen
};

enum class ToastKind { Info, Success, Error };

// ---- player model (UI thread) ------------------------------------------------------------
class PlayerModel {
public:
    spotify::PlaybackState st;
    bool loaded = false;               // got at least one response
    spotify::ErrKind lastError = spotify::ErrKind::None;
    bool liked = false;
    bool likedKnown = false;
    int volumeShown = -1;              // optimistic volume for the HUD
    uint64_t volumeHudUntil = 0;

    std::vector<spotify::Device> devices;
    bool devicesLoading = false;
    bool devicesLoaded = false;
    spotify::QueueState queue;
    bool queueLoading = false;
    bool queueLoaded = false;
    spotify::ApiError queueError;

    void update(bool fast);
    void pollSoon(int ms = 0);
    int progress() const;              // interpolated progress in ms

    void togglePlay();
    void next();
    void previous();
    void seek(int ms);
    void seekRelative(int deltaMs);
    void changeVolume(int delta);
    void setVolume(int v);
    void toggleShuffle();
    void cycleRepeat();
    void toggleLike();

    void playContext(const std::string& ctx, const std::string& offsetUri = "", int index = -1);
    void playTracks(const std::vector<std::string>& uris, int index);
    void addToQueue(const spotify::Track& t);
    void transferTo(const spotify::Device& d);
    void refreshDevices();
    void refreshQueue();

    const std::string& trackId() const { return st.track.id; }

private:
    using Cmd = std::function<bool(spotify::ApiError&)>;
    void runCommand(const char* key, Cmd cmd, std::function<void()> onOk = nullptr, bool playCommand = false);
    void onTrackChanged();

    uint64_t nextPollMs_ = 0;
    bool inFlight_ = false;
    unsigned cmdGen_ = 0;
    std::string lastTrackId_;
    int pendingVolume_ = -1;
    uint64_t volumeSendAt_ = 0;
    uint64_t trackEndPollDone_ = 0;
    // When a poll disagrees a little with where we thought the song was, ease into the new
    // position instead of jumping, so lyrics don't jitter: progress() adds corrMs_, fading
    // to 0 over kCorrFadeMs.
    int corrMs_ = 0;
    uint64_t corrAtMs_ = 0;
    static constexpr int kCorrFadeMs = 1500;
};

// ---- lyrics model ----------------------------------------------------------------------------
class LyricsModel {
public:
    lyrics::Lyrics current;
    bool loading = false;
    void request(const spotify::Track& t, bool force = false);
    bool isFor(const std::string& trackId) const { return current.trackId == trackId && !trackId.empty(); }
private:
    std::string requested_;
};

// ---- application ------------------------------------------------------------------------------
class App {
public:
    static App& get();

    void push(std::unique_ptr<Screen> s);
    void pop();
    void popToRoot();
    void replace(std::unique_ptr<Screen> s);      // replace whole stack
    Screen* top() const { return stack_.empty() ? nullptr : stack_.back().get(); }
    // Destroys every screen. Called at shutdown while sockets, camera etc. are still
    // up, so screens can release what they hold (e.g. the sign-in Wi-Fi listener).
    void closeScreens();
    bool isTop(const char* id) const;
    void openOverlay(std::unique_ptr<Overlay> o);
    // Closed overlays are kept alive until the next frame: an overlay often closes all
    // overlays from inside its own callback (e.g. "Sign in again?" -> openSignIn), and
    // freeing it there would destroy the code that is still running.
    void closeOverlays()
    {
        for (auto& o : overlays_) overlayGraveyard_.push_back(std::move(o));
        overlays_.clear();
    }

    void toast(const std::string& msg, ToastKind kind = ToastKind::Info);
    void apiError(const spotify::ApiError& e);    // friendly toast + recovery actions

    // Global navigation helpers
    void goSearch();
    void goLyrics();
    void goPlayer();
    void goSettings();
    void goLibrary();
    void goQueue();
    void goDevices();
    void openSignIn();
    void onSignedIn();
    void requestQuit() { quit_ = true; }
    bool quitRequested() const { return quit_; }

    // Shared state
    PlayerModel player;
    LyricsModel lyrics;
    spotify::User user;
    bool userLoaded = false;
    bool wifiOk = true;
    std::vector<spotify::PlayHistoryItem> recent;
    bool recentLoaded = false;
    void refreshUser();
    void refreshRecent(bool cacheFirst);

    // Frame
    void update(input::State& in, float dt);
    void draw();

private:
    App() = default;
    void drawToasts();
    void drawTransition();

    std::vector<std::unique_ptr<Screen>> stack_;
    std::vector<std::unique_ptr<Screen>> graveyard_;   // popped screens, freed next frame
    std::vector<std::unique_ptr<Overlay>> overlays_;
    std::vector<std::unique_ptr<Overlay>> overlayGraveyard_;   // closed overlays, freed next frame
    struct Toast { std::string text; ToastKind kind; float age; };
    std::vector<Toast> toasts_;
    float transition_ = 1.0f;     // 0 -> 1 slide-in progress
    int transitionDir_ = 1;
    bool quit_ = false;
    uint64_t lastWifiCheck_ = 0;
};

// Factories (defined in the ui/*.cpp files)
std::unique_ptr<Screen> makeHome();
std::unique_ptr<Screen> makePlayer();
std::unique_ptr<Screen> makeSearch();
std::unique_ptr<Screen> makeLyrics();
std::unique_ptr<Screen> makeLibrary();
std::unique_ptr<Screen> makeQueue();
std::unique_ptr<Screen> makeDevices();
std::unique_ptr<Screen> makeSettings();
std::unique_ptr<Screen> makeSignIn();
std::unique_ptr<Screen> makePlaylist(const spotify::Playlist& p);
std::unique_ptr<Screen> makeAlbum(const spotify::Album& a);
std::unique_ptr<Screen> makeAlbumById(const std::string& id, const std::string& name);
std::unique_ptr<Screen> makeArtist(const spotify::Artist& a);
std::unique_ptr<Screen> makeArtistById(const std::string& id, const std::string& name);
std::unique_ptr<Screen> makeLikedSongs();

std::unique_ptr<Overlay> makeQuickMenu();
std::unique_ptr<Overlay> makeTrackActions(const spotify::Track& t, const std::string& contextUri, int indexInContext,
                                          std::vector<std::string> contextUris = {});
std::unique_ptr<Overlay> makeConfirm(const std::string& title, const std::string& body, const std::string& okLabel,
                                     std::function<void()> onOk);
std::unique_ptr<Overlay> makeInfo(const std::string& title, const std::vector<std::string>& lines);

} // namespace app
