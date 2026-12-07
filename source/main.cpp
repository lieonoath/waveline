// Waveline - entry point
//
// A Spotify Connect remote for the Nintendo 3DS. Music plays on the user's
// Spotify devices; the 3DS controls playback, browses the library, searches
// the catalogue and shows synchronized lyrics from LRCLIB.
#include "app.h"
#include "artwork/cache.h"
#include "core/crypto.h"
#include "core/paths.h"
#include "core/settings.h"
#include "core/util.h"
#include "input/controls.h"
#include "networking/http.h"
#include "networking/network.h"
#include "spotify/auth.h"
#include "ui/gfx.h"

#include <3ds.h>

namespace {

aptHookCookie g_aptCookie;

void aptHook(APT_HookType hook, void*)
{
    if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) app::App::get().player.pollSoon(300);
}

void fatalScreen(const char* msg)
{
    gfxInitDefault();
    consoleInit(GFX_TOP, nullptr);
    printf("\n  Waveline couldn't start:\n\n  %s\n\n  Press START to exit.\n", msg);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
    gfxExit();
}

} // namespace

int main(int, char**)
{
    osSetSpeedupEnable(true);   // 804 MHz + L2 cache on New 3DS
    romfsInit();
    ptmuInit();
    cfguInit();
    bool sslUp = R_SUCCEEDED(sslcInit(0));   // mbedTLS entropy comes from sslc's RNG
    crypto::initRandom();

    gfxInitDefault();
    if (!ui::init()) {
        gfxExit();
        fatalScreen("Graphics initialisation failed.");
        return 0;
    }
    if (!net::initSockets()) {
        ui::exit();
        gfxExit();
        fatalScreen("Network sockets couldn't be initialised.\n  Close other network apps and try again.");
        return 0;
    }
    net::httpGlobalInit();

    paths::ensureDirs();
    Settings::get().load();
    if (!Settings::get().keymap.empty()) input::Controls::get().deserialize(Settings::get().keymap);
    ui::applyAccent(Settings::get().accent);
    SearchHistory::get().load();

    net::startWorkers();
    art::init();
    aptHook(&g_aptCookie, aptHook, nullptr);

    app::App& a = app::App::get();
    std::string authMsg = spotify::Auth::get().loadOnStartup();
    if (spotify::Auth::get().state() == spotify::AuthState::Ready) {
        a.replace(app::makeHome());
        a.player.pollSoon(0);
    } else {
        a.replace(app::makeSignIn());
    }
    if (!authMsg.empty())
        a.toast(authMsg, authMsg.find("Couldn't") == std::string::npos ? app::ToastKind::Success : app::ToastKind::Error);

    uint64_t last = util::nowMs();
    input::State in;
    while (aptMainLoop() && !a.quitRequested()) {
        uint64_t now = util::nowMs();
        float dt = (now - last) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;   // after HOME menu / sleep
        last = now;

        input::Controls::get().scan(in);
        net::drainMain();
        art::beginFrame();
        a.update(in, dt);
        a.draw();
    }

    // Shutdown: stop network work first so nothing touches freed state.
    aptUnhook(&g_aptCookie);
    net::abortAll();
    net::stopWorkers();
    a.closeOverlays();
    // Screens may hold sockets (sign-in Wi-Fi listener) or the camera: release them
    // before those services shut down. Closing a socket after socExit() crashed.
    a.closeScreens();
    art::shutdown();
    net::httpGlobalExit();
    net::exitSockets();
    ui::exit();
    gfxExit();
    crypto::exitRandom();
    if (sslUp) sslcExit();
    cfguExit();
    ptmuExit();
    romfsExit();
    return 0;
}
