// Waveline - Settings
#include "app.h"
#include "artwork/cache.h"
#include "core/settings.h"
#include "core/util.h"
#include "input/controls.h"
#include "lyrics/lrclib.h"
#include "networking/network.h"
#include "spotify/auth.h"
#include "ui/widgets.h"

#include <3ds.h>

#ifndef APP_VERSION
#define APP_VERSION "dev"
#endif

namespace app {
namespace {

using namespace ui;
using namespace spotify;

enum class Page { Root, Account, Lyrics, Interface, Controls, Storage, About };

struct Entry {
    Icon icon;
    std::string label;
    std::function<std::string()> value;
    std::function<void()> tap;
    int toggle = -1;                      // -1: not a toggle, 0/1 state
    std::function<bool()> toggleState;
    bool chevron = true;
    bool section = false;
};

class SettingsScreen : public Screen {
public:
    explicit SettingsScreen(Page p) : page_(p)
    {
        list_.y = HEADER_H;
        list_.h = SCREEN_H - HEADER_H;
        list_.rowH = 36;
    }

    const char* id() const override { return page_ == Page::Root ? "settings" : "settings-sub"; }
    bool miniPlayer() const override { return false; }

    void onEnter() override { build(); }
    void onResume() override { build(); }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        if (bindingAction_ >= 0) {
            // Waiting for a button press to assign
            uint32_t k = in.down & (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_START | KEY_SELECT);
            if (k) {
                uint32_t key = k & (~k + 1);   // lowest set bit
                input::Controls::get().bind((input::Action)bindingAction_, key);
                Settings::get().keymap = input::Controls::get().serialize();
                Settings::get().save();
                App::get().toast(std::string(input::actionName((input::Action)bindingAction_)) + " \xE2\x86\x92 " +
                                 input::keyName(key), ToastKind::Success);
                bindingAction_ = -1;
                build();
            }
            if (in.touch.tap) bindingAction_ = -1;
            in.consumed = true;
            return;
        }
        if (in.action(input::Action::Back)) { App::get().pop(); return; }
        if (page_ == Page::Lyrics || page_ == Page::Storage || page_ == Page::Account) build();  // live values
        list_.count = (int)entries_.size();
        auto ev = list_.update(in, dt);
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0 && pick < (int)entries_.size() && entries_[pick].tap) {
            entries_[pick].tap();
            build();
        }
    }

    void drawTop() override
    {
        const Theme& t = theme();
        backdropTop();
        statusBarTop();
        // brand card
        float cx = TOP_W / 2;
        circle(cx, 86, 40, withAlpha(t.accent, 0.15f));
        C2D_DrawCircle(cx, 86, 0.5f, 30, t.accent, t.accent2, t.accent2, t.accent);
        circle(cx, 86, 13, t.bg);
        icon(Icon::Play, cx + 1, 86, 12, t.text);
        text("Waveline", cx, 132, XL, t.text, Center);
        text("Version " APP_VERSION, cx, 160, S, t.textDim, Center);
        App& a = App::get();
        std::string who = a.userLoaded ? a.user.displayName : Auth::get().displayName();
        bool ok = Auth::get().state() == AuthState::Ready;
        std::string status = ok ? (who.empty() ? "Connected to Spotify" : "Connected as " + who) : "Not connected";
        circle(cx - textWidth(status, S) / 2 - 10, 190, 4, ok ? t.success : t.danger);
        text(status, cx + 4, 183, S, ok ? t.text : t.danger, Center);
        if (bindingAction_ >= 0)
            text(std::string("Press a button for: ") + input::actionName((input::Action)bindingAction_), cx, 212, M, t.accent, Center);
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();
        list_.count = (int)entries_.size();
        list_.draw([&](int i, float x, float y, float w, float h, bool sel) {
            const Entry& e = entries_[i];
            if (e.section) {
                text(e.label, x + 14, y + h - 18, XS, t.accent);
                return;
            }
            std::string v = e.value ? e.value() : "";
            bool isToggle = (bool)e.toggleState;
            menuRow(x, y, w, h, e.icon, e.label, isToggle ? "" : v, sel, e.chevron && !isToggle);
            if (isToggle) toggle(x + w - 48, y + h / 2 - 9, e.toggleState());
        });
        if (header(title(), true, in)) { App::get().pop(); return; }
        if (bindingAction_ >= 0) {
            rect(0, 0, BOT_W, SCREEN_H, rgba(0, 0, 0, 160));
            rrect(30, 80, 260, 80, 14, t.surface);
            text("Press the new button", BOT_W / 2, 92, M, t.text, Center);
            text(input::actionName((input::Action)bindingAction_), BOT_W / 2, 116, S, t.accent, Center);
            text("Tap the screen to cancel", BOT_W / 2, 138, XS, t.textDim, Center);
        }
    }

private:
    std::string title() const
    {
        switch (page_) {
        case Page::Root: return "Settings";
        case Page::Account: return "Spotify account";
        case Page::Lyrics: return "Lyrics";
        case Page::Interface: return "Interface";
        case Page::Controls: return "Button controls";
        case Page::Storage: return "Storage";
        default: return "About";
        }
    }

    void section(const std::string& s) { Entry e; e.section = true; e.label = s; e.icon = Icon::Info; entries_.push_back(e); }
    void row(Icon ic, const std::string& label, std::function<std::string()> value, std::function<void()> tap, bool chevron = true)
    {
        Entry e;
        e.icon = ic;
        e.label = label;
        e.value = std::move(value);
        e.tap = std::move(tap);
        e.chevron = chevron;
        entries_.push_back(e);
    }
    void toggleRow(Icon ic, const std::string& label, bool* flag)
    {
        Entry e;
        e.icon = ic;
        e.label = label;
        e.toggleState = [flag] { return *flag; };
        e.tap = [flag] { *flag = !*flag; Settings::get().save(); };
        entries_.push_back(e);
    }

    void build()
    {
        entries_.clear();
        Settings& s = Settings::get();
        App& a = App::get();
        switch (page_) {
        case Page::Root: {
            section("ACCOUNT");
            row(Icon::User, "Spotify account", [&a] {
                return Auth::get().state() == AuthState::Ready ? (a.userLoaded ? a.user.displayName : std::string("Connected"))
                                                               : std::string("Not connected");
            }, [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::Account))); });
            row(Icon::Devices, "Playback device", [&a] { return a.player.st.hasPlayback ? a.player.st.device.name : std::string("None"); },
                [] { App::get().goDevices(); });
            section("PREFERENCES");
            row(Icon::Lyrics, "Lyrics", nullptr, [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::Lyrics))); });
            row(Icon::Palette, "Interface", [&s] { return std::string(kAccents[s.accent].name); },
                [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::Interface))); });
            row(Icon::Gamepad, "Button controls", nullptr, [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::Controls))); });
            row(Icon::SdCard, "Storage & cache", nullptr, [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::Storage))); });
            section("INFO");
            row(Icon::Info, "About Waveline", [] { return std::string(APP_VERSION); },
                [] { App::get().push(std::unique_ptr<Screen>(new SettingsScreen(Page::About))); });
            break;
        }
        case Page::Account: {
            bool ok = Auth::get().state() == AuthState::Ready;
            section("STATUS");
            row(Icon::User, "Signed in as", [&a] { return a.userLoaded ? a.user.displayName : Auth::get().displayName(); }, nullptr, false);
            row(ok ? Icon::Check : Icon::Close, "Connection", [ok, &a] {
                if (!ok) return std::string(Auth::get().state() == AuthState::Revoked ? "Access revoked" : "Signed out");
                if (!a.wifiOk) return std::string("Wi-Fi off");
                return a.player.lastError == ErrKind::None ? std::string("Connected") : describe(ApiError{a.player.lastError});
            }, nullptr, false);
            row(Icon::Info, "Client ID", [] {
                std::string c = Auth::get().clientId();
                return c.size() > 8 ? c.substr(0, 4) + "\xE2\x80\xA6" + c.substr(c.size() - 4) : c;
            }, nullptr, false);
            section("ACTIONS");
            row(Icon::Refresh, "Re-authenticate", nullptr, [] {
                App::get().openOverlay(makeConfirm("Sign in again?",
                    "You'll sign in again from a browser on the same Wi-Fi.", "Continue",
                    [] { App::get().openSignIn(); }));
            });
            row(Icon::Logout, "Disconnect Spotify", nullptr, [] {
                App::get().openOverlay(makeConfirm("Disconnect Spotify?",
                    "This deletes the saved login from this 3DS. To fully revoke access, also remove the app at "
                    "spotify.com/account/apps.", "Disconnect", [] {
                        Auth::get().signOut();
                        spotify::api::cacheClear();
                        App::get().openSignIn();
                    }));
            });
            row(Icon::Info, "How to revoke access", nullptr, [] {
                App::get().openOverlay(makeInfo("Revoking access", {
                    "On a phone or PC, open:", "  spotify.com/account/apps", "Find your Waveline app and choose",
                    "\"Remove access\". The 3DS login stops", "working immediately. You can also delete",
                    "the app in developer.spotify.com/dashboard."}));
            });
            break;
        }
        case Page::Lyrics:
            section("SOURCE");
            toggleRow(Icon::Clock, "Prefer synced lyrics", &s.lyricsPreferSynced);
            toggleRow(Icon::Refresh, "Fetch lyrics in advance", &s.lyricsPrefetch);
            section("DISPLAY");
            row(Icon::Lyrics, "Text size", [&s] { return std::string(s.lyricsSize == 0 ? "Small" : s.lyricsSize == 1 ? "Medium" : "Large"); },
                [&s] { s.lyricsSize = (s.lyricsSize + 1) % 3; s.save(); });
            row(Icon::Lyrics, "Style", [&s] { return std::string(s.lyricsWordSync ? "Word by word" : "Line by line"); },
                [&s] { s.lyricsWordSync = !s.lyricsWordSync; s.save(); });
            row(Icon::Lyrics, "Font", [&s] { return std::string(s.lyricsBoldFont ? "Bold" : "Classic"); },
                [&s] { s.lyricsBoldFont = !s.lyricsBoldFont; s.save(); });
            toggleRow(Icon::Filter, "Dim lines already sung", &s.lyricsDimPast);
            row(Icon::Clock, "Timing offset", [&s] { return util::printf("%+.1f s", s.lyricsOffsetMs / 1000.0); },
                [&s] { s.lyricsOffsetMs += 250; if (s.lyricsOffsetMs > 2000) s.lyricsOffsetMs = -2000; s.save(); });
            row(Icon::Close, "Reset offset", nullptr, [&s] { s.lyricsOffsetMs = 0; s.save(); }, false);
            section("PRIVACY");
            row(Icon::Info, "Lyrics come from LRCLIB.net", nullptr, [] {
                App::get().openOverlay(makeInfo("About lyrics", {
                    "Lyrics are provided by LRCLIB, a free", "community database. Only the song title,",
                    "artist, album and length are sent.", "Your Spotify login is never shared."}));
            });
            break;
        case Page::Interface:
            section("LOOK");
            row(Icon::Palette, "Accent colour", [&s] { return std::string(kAccents[s.accent].name); },
                [&s] { s.accent = (s.accent + 1) % kAccentCount; applyAccent(s.accent); s.save(); });
            toggleRow(Icon::Album, "Colours from album art", &s.dynamicColor);
            toggleRow(Icon::Refresh, "Animations", &s.animations);
            toggleRow(Icon::Clock, "Show clock", &s.showClock);
            section("PLAYBACK");
            row(Icon::Volume, "Volume step", [&s] { return util::printf("%d%%", s.volumeStep); },
                [&s] { s.volumeStep = s.volumeStep >= 20 ? 2 : s.volumeStep < 5 ? 5 : s.volumeStep + 5; s.save(); });
            break;
        case Page::Controls: {
            section("TAP AN ACTION, THEN PRESS A BUTTON");
            for (int i = 0; i < (int)input::Action::Count; i++) {
                input::Action act = (input::Action)i;
                row(Icon::Gamepad, input::actionName(act), [act] { return std::string(input::keyName(input::Controls::get().binding(act))); },
                    [this, i] { bindingAction_ = i; });
            }
            row(Icon::Refresh, "Reset to defaults", nullptr, [] {
                input::Controls::get().resetDefaults();
                Settings::get().keymap = input::Controls::get().serialize();
                Settings::get().save();
                App::get().toast("Controls reset", ToastKind::Success);
            }, false);
            section("FIXED");
            row(Icon::Info, "D-pad / Circle Pad", [] { return std::string("Navigate"); }, nullptr, false);
            row(Icon::Info, "Player: D-pad left/right", [] { return std::string("Seek 10 s"); }, nullptr, false);
            row(Icon::Info, "Player: D-pad up/down", [] { return std::string("Volume"); }, nullptr, false);
            break;
        }
        case Page::Storage: {
            section("CACHE");
            row(Icon::Album, "Artwork cache", [] {
                long b = art::diskUsageBytes();
                return b < 0 ? std::string("Calculating\xE2\x80\xA6") : util::printf("%.1f MB", b / 1048576.0);
            }, nullptr, false);
            row(Icon::Trash, "Clear artwork cache", nullptr, [] {
                art::purgeMemory();
                art::clearDiskCache();
                App::get().toast("Artwork cache cleared", ToastKind::Success);
            }, false);
            row(Icon::Trash, "Clear lyrics cache", nullptr, [] {
                net::submit(net::Lane::Content, [] { lyrics::clearCache(); });
                App::get().toast("Lyrics cache cleared", ToastKind::Success);
            }, false);
            row(Icon::Trash, "Clear library cache", nullptr, [] {
                net::submit(net::Lane::Content, [] { spotify::api::cacheClear(); spotify::api::clearSearchCache(); });
                App::get().toast("Library cache cleared", ToastKind::Success);
            }, false);
            row(Icon::Trash, "Clear search history", [] { return util::printf("%d items", (int)SearchHistory::get().items().size()); },
                [] { SearchHistory::get().clear(); App::get().toast("Search history cleared", ToastKind::Success); }, false);
            section("LOCATION");
            row(Icon::SdCard, "SD:/3ds/Waveline/", nullptr, nullptr, false);
            break;
        }
        case Page::About:
            section("WAVELINE " APP_VERSION);
            row(Icon::Info, "A Spotify Connect remote", nullptr, nullptr, false);
            row(Icon::Devices, "Music plays on your Spotify devices", nullptr, nullptr, false);
            row(Icon::Lyrics, "Lyrics by LRCLIB.net", nullptr, nullptr, false);
            section("CREDITS");
            row(Icon::Note, "libctru, citro2d \xC2\xB7 devkitPro", nullptr, nullptr, false);
            row(Icon::Note, "curl, mbedTLS, json-c, libjpeg-turbo", nullptr, nullptr, false);
            row(Icon::Info, "Inspired by avncharlie/spotify3ds", nullptr, nullptr, false);
            section("NOTICE");
            row(Icon::Info, "Not affiliated with Spotify AB", nullptr, nullptr, false);
            row(Icon::Info, "Spotify Premium required for control", nullptr, nullptr, false);
            break;
        }
    }

    Page page_;
    std::vector<Entry> entries_;
    ListView list_;
    input::State* in_ = nullptr;
    int bindingAction_ = -1;
};

} // namespace

std::unique_ptr<Screen> makeSettings() { return std::unique_ptr<Screen>(new SettingsScreen(Page::Root)); }

} // namespace app
