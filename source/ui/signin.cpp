// Waveline - Sign-in: with a phone (QR both ways), the PC setup app's QR
// handoff, or an SD card import
#include "app.h"
#include "auth/lanreceiver.h"
#include "auth/qrscan.h"
#include "core/util.h"
#include "networking/network.h"
#include "spotify/auth.h"
#include "spotify/phonelogin.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

class SignInScreen : public Screen {
public:
    const char* id() const override { return "signin"; }
    bool miniPlayer() const override { return false; }

    ~SignInScreen() override
    {
        scanner_.stop();
        lan_.stop();
        phone_.wipe();
    }

    void update(input::State& in, float) override
    {
        in_ = &in;
        if (mode_ == Mode::Phone && phone_.active() && lan_.listening()) {
            // The phone page sends the login straight here over Wi-Fi (see auth/lanreceiver.h).
            std::string reply;
            bool got = lan_.poll(
                [this](const std::string& r, std::string& err) {
                    std::string cid, code;
                    bool ok = phone::parseReply(r, phone_, cid, code, err);
                    std::fill(code.begin(), code.end(), '\0');
                    return ok;
                },
                reply);
            if (got) {
                lan_.stop();
                handleQr(reply);
                std::fill(reply.begin(), reply.end(), '\0');
                return;
            }
        }
        if (mode_ == Mode::Scanning) {
            std::string qr;
            if (scanner_.poll(qr)) {   // PC setup code
                scanner_.stop();
                handleQr(qr);
            } else if (!scanner_.running()) {
                mode_ = Mode::Welcome;
                error_ = "The camera stopped unexpectedly.";
            }
            if (in.action(input::Action::Back)) { scanner_.stop(); mode_ = Mode::Welcome; }
            return;
        }
        if (mode_ == Mode::Working) return;
        if (mode_ == Mode::Phone) {
            if (in.key(KEY_Y)) startPhone();
            else if (in.action(input::Action::Back)) { lan_.stop(); mode_ = Mode::Welcome; }
            return;
        }
        bool phoneOn = phone::enabled();
        if (in.action(input::Action::Select)) { phoneOn ? startPhone() : startScan(); }
        else if (phoneOn && in.key(KEY_X)) startScan();
        else if (in.key(KEY_Y)) importSd();
        else if (in.key(KEY_START)) App::get().requestQuit();
    }

    void drawTop() override
    {
        const Theme& t = theme();
        if (mode_ == Mode::Scanning) {
            rect(0, 0, TOP_W, SCREEN_H, rgba(0, 0, 0));
            if (const C2D_Image* img = scanner_.preview()) C2D_DrawImageAt(*img, (TOP_W - 320) / 2, 0, 0.5f, nullptr, 1, 1);
            else spinner(TOP_W / 2, SCREEN_H / 2, 14, t.accent);
            // viewfinder
            float s = 190, x = (TOP_W - s) / 2, y = (SCREEN_H - s) / 2;
            uint32_t c = withAlpha(t.accent, 0.95f);
            float L = 28, w = 4;
            rect(x, y, L, w, c); rect(x, y, w, L, c);
            rect(x + s - L, y, L, w, c); rect(x + s - w, y, w, L, c);
            rect(x, y + s - w, L, w, c); rect(x, y + s - L, w, L, c);
            rect(x + s - L, y + s - w, L, w, c); rect(x + s - w, y + s - L, w, L, c);
            float scan = y + fmodf(ui::time() * 90, s);
            rect(x + 6, scan, s - 12, 2, withAlpha(t.accent, 0.6f));
            pill(TOP_W / 2 - 140, 6, 280, 22, rgba(0, 0, 0, 160));
            text("Point the camera at the QR code on your PC", TOP_W / 2, 9, S, t.text, Center);
            return;
        }
        if (mode_ == Mode::Phone) {
            backdropTop();
            text("Sign in with your phone", TOP_W / 2, 14, L, t.text, Center);
            if (!lan_.listening()) {
                const auto& l = wrap("Wi-Fi sign-in couldn't start (" + lan_.error() +
                                         "). Check the 3DS is connected to Wi-Fi and press Y to try again, "
                                         "or use Waveline Setup on a Windows PC.",
                                     textScale(S), 340, 6);
                for (size_t i = 0; i < l.size(); i++)
                    text(l[i], TOP_W / 2, 70 + i * lineHeight(S), S, t.danger, Center);
                return;
            }
            text("On your phone's browser, go to:", TOP_W / 2, 48, S, t.textDim, Center);
            rrect(40, 70, TOP_W - 80, 54, 14, t.surface);
            text(addr_, TOP_W / 2, 80, XXL, t.accent, Center, TOP_W - 100);
            const char* steps[] = {"Phone on the same Wi-Fi as this 3DS",
                                   "Log in to Spotify on the page that opens",
                                   "Tap \"Send to my 3DS\". Done!"};
            float yy = 140;
            for (int i = 0; i < 3; i++) {
                circle(70, yy + 8, 9, t.accent);
                text(std::to_string(i + 1), 70, yy + 1, XS, t.onAccent, Center);
                text(steps[i], 88, yy, S, t.text);
                yy += 28;
            }
            return;
        }
        backdropTop();
        statusBarTop();
        float cx = TOP_W / 2;
        float pulse = 0.5f + 0.5f * sinf(ui::time() * 2);
        circle(cx, 78, 44 + pulse * 4, withAlpha(t.accent, 0.12f));
        C2D_DrawCircle(cx, 78, 0.5f, 36, t.accent, t.accent2, t.accent2, t.accent);
        circle(cx, 78, 16, t.bg);
        icon(Icon::Play, cx + 1, 78, 15, t.text);
        text("Waveline", cx, 126, XXL, t.text, Center);
        text("Your Spotify remote, lyrics and library on 3DS", cx, 162, S, t.textDim, Center);
        if (Auth::get().state() == AuthState::Revoked)
            text("Your previous login expired or was revoked. Please sign in again.", cx, 192, S, t.warning, Center, 380);
        else
            text("No password is ever entered on this console.", cx, 192, XS, t.textFaint, Center);
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        if (mode_ == Mode::Scanning) {
            header("Scan setup QR code", false);
            const char* steps[] = {"1. Open Waveline Setup on your PC", "2. Connect your Spotify account there",
                                   "3. Show the QR code to the 3DS camera", "Keep both on the same Wi-Fi network."};
            for (int i = 0; i < 4; i++) text(steps[i], 20, 48 + i * 22, S, i == 3 ? t.textDim : t.text, Left, 290);
            if (button("Cancel", 110, 186, 100, 30, in, false)) { scanner_.stop(); mode_ = Mode::Welcome; }
            return;
        }
        if (mode_ == Mode::Working) {
            loadingState(status_, 120);
            return;
        }
        if (mode_ == Mode::Phone) {
            if (header("Sign in with phone", true, in)) { lan_.stop(); mode_ = Mode::Welcome; return; }
            const auto& l = wrap(lan_.listening()
                                     ? "Type the address on the top screen into your phone's browser (Safari, Chrome...). "
                                       "Waveline signs in as soon as you tap Send to my 3DS on your phone."
                                     : "Wi-Fi sign-in isn't available right now. Press Y to try again, or go Back and "
                                       "use a PC instead.",
                                 textScale(S), 288, 5);
            for (size_t i = 0; i < l.size(); i++) text(l[i], 16, 44 + i * lineHeight(S), S, t.textDim);
            if (button("New code  (Y)", 16, 150, 140, 32, in, false, Icon::Refresh)) { startPhone(); return; }
            if (button("Back  (B)", 164, 150, 140, 32, in, false, Icon::Back)) { lan_.stop(); mode_ = Mode::Welcome; return; }
            text(lan_.listening() ? "Not working? Check the phone isn't on mobile data or guest Wi-Fi."
                                  : "Problem: " + lan_.error(),
                 160, 200, XS, lan_.listening() ? t.textFaint : t.danger, Center, 300);
            return;
        }

        bool phoneOn = phone::enabled();
        text("Sign in to Spotify", 16, 10, L, t.text);
        const char* introText = phoneOn ? "Use your phone, or Waveline Setup on a Windows PC."
                                        : "On your Windows PC, run Waveline Setup and click Connect Spotify. Then choose one:";
        const auto& intro = wrap(introText, textScale(S), 290, 3);
        for (size_t i = 0; i < intro.size(); i++) text(intro[i], 16, 36 + i * lineHeight(S), S, t.textDim);

        if (phoneOn) {
            if (button("Sign in with phone  (A)", 16, 70, 288, 36, in, true, Icon::Phone, true)) { startPhone(); return; }
            if (button("Scan PC setup code  (X)", 16, 112, 288, 32, in, false, Icon::Computer, true)) { startScan(); return; }
            if (button("Import from SD card  (Y)", 16, 150, 288, 32, in, false, Icon::SdCard, true)) { importSd(); return; }
        } else {
            if (button("Scan QR code  (A)", 16, 92, 288, 36, in, true, Icon::Qr, true)) { startScan(); return; }
            if (button("Import from SD card  (Y)", 16, 136, 288, 36, in, false, Icon::SdCard, true)) { importSd(); return; }
            text("SD import reads SD:/3ds/Waveline/config.json", 160, 178, XS, t.textFaint, Center);
        }

        if (!error_.empty()) {
            const auto& el = wrap(error_, textScale(XS), 290, 3);
            float ey = 196;
            rrect(10, ey - 4, 300, 8 + el.size() * 12, 8, mix(t.surface, t.danger, 0.25f));
            for (size_t i = 0; i < el.size(); i++) text(el[i], 160, ey + i * 12, XS, t.text, Center);
        } else {
            text("START: exit", 160, 214, XS, t.textFaint, Center);
        }
    }

private:
    enum class Mode { Welcome, Phone, Scanning, Working };

    void startPhone()
    {
        error_.clear();
        // Re-authenticating keeps the same Client ID, so the page can skip that step.
        std::string known = phone::defaultClientId();
        if (known.empty()) known = Auth::get().clientId();
        if (!phone::begin(phone::configuredPageUrl(), known, phone_)) {
            error_ = "Couldn't generate a secure sign-in code.";
            mode_ = Mode::Welcome;
            return;
        }
        std::string host;
        addr_.clear();
        uint32_t ip = (uint32_t)gethostid();
        if (lan_.start(ip, host)) {
            phone_.lanHost = host;
            const uint8_t* o = (const uint8_t*)&ip;
            char buf[32];
            if (lan_.port() == 80) snprintf(buf, sizeof buf, "%u.%u.%u.%u", o[0], o[1], o[2], o[3]);
            else snprintf(buf, sizeof buf, "%u.%u.%u.%u:%u", o[0], o[1], o[2], o[3], lan_.port());
            addr_ = buf;
        }
        startLink_ = phone::startUrl(phone_);
        lan_.setLanding(startLink_);   // typing the address leads to the same start link
        mode_ = Mode::Phone;
    }

    void startScan()
    {
        error_.clear();
        std::string err;
        if (!scanner_.start(err)) {
            error_ = err + " Use Import from SD card instead.";
            mode_ = Mode::Welcome;
            return;
        }
        mode_ = Mode::Scanning;
    }

    void handleQr(const std::string& qr)
    {
        if (phone::isReply(qr)) {
            std::string cid, code, err;
            if (!phone::parseReply(qr, phone_, cid, code, err)) {
                error_ = err;
                mode_ = Mode::Welcome;
                return;
            }
            // Hand the session to the worker; the code can only be redeemed once.
            phone::Session s = phone_;
            phone_.wipe();
            startLink_.clear();
            mode_ = Mode::Working;
            status_ = "Signing in to Spotify\xE2\x80\xA6";
            net::submit(net::Lane::Content, [this, s, cid, code]() mutable {
                std::string e;
                bool ok = phone::complete(s, cid, code, e);
                net::postToMain([this, ok, e] { finish(ok, e); });
            });
            return;
        }
        std::string url, sid;
        uint8_t key[32];
        if (!Auth::parseHandoffQr(qr, url, sid, key)) {
            error_ = phone::enabled()
                         ? "That QR code isn't from Waveline Setup. Scan the code shown in the PC setup app."
                         : "That QR code isn't from Waveline Setup. Make sure you scan the code shown after connecting.";
            mode_ = Mode::Welcome;
            return;
        }
        memset(key, 0, sizeof key);
        mode_ = Mode::Working;
        status_ = "Receiving your login from the PC\xE2\x80\xA6";
        net::submit(net::Lane::Content, [this, qr] {
            std::string err;
            bool ok = Auth::get().importFromHandoff(qr, err);
            net::postToMain([this, ok, err] { finish(ok, err); });
        });
    }

    void importSd()
    {
        error_.clear();
        mode_ = Mode::Working;
        status_ = "Reading config from SD card\xE2\x80\xA6";
        net::submit(net::Lane::Content, [this] {
            std::string err;
            bool ok = Auth::get().importFromSd(err);
            net::postToMain([this, ok, err] { finish(ok, err); });
        });
    }

    void finish(bool ok, const std::string& err)
    {
        if (!ok) {
            mode_ = Mode::Welcome;
            error_ = err;
            return;
        }
        status_ = "Checking your Spotify account\xE2\x80\xA6";
        // Validate the credentials with a real API call before continuing.
        net::submit(net::Lane::Content, [this] {
            User u;
            ApiError e;
            bool good = api::me(u, e);
            net::postToMain([this, good, e, u] {
                if (good || e.kind == ErrKind::Offline || e.kind == ErrKind::Timeout || e.kind == ErrKind::RateLimited) {
                    if (good) { App::get().user = u; App::get().userLoaded = true; Auth::get().setDisplayName(u.displayName); }
                    App::get().onSignedIn();
                    return;
                }
                mode_ = Mode::Welcome;
                error_ = describe(e) + " Make sure your account is added under User Management in the Spotify app.";
            });
        });
    }

    input::State* in_ = nullptr;
    Mode mode_ = Mode::Welcome;
    auth::QrScanner scanner_;
    auth::LanReceiver lan_;
    std::string addr_;   // what to type in the phone's browser
    phone::Session phone_;
    std::string startLink_;
    std::string error_, status_;
};

} // namespace

std::unique_ptr<Screen> makeSignIn() { return std::unique_ptr<Screen>(new SignInScreen()); }

} // namespace app
