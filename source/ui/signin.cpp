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
        if ((mode_ == Mode::Phone || mode_ == Mode::Scanning) && phone_.active() && lan_.listening()) {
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
                scanner_.stop();
                lan_.stop();
                handleQr(reply);
                std::fill(reply.begin(), reply.end(), '\0');
                return;
            }
        }
        if (mode_ == Mode::Scanning) {
            std::string qr;
            if (scanner_.poll(qr)) {
                if (phone::ReplyAssembler::isPart(qr)) {
                    // The phone cycles through several small codes; keep scanning until all arrive.
                    std::string full, err;
                    switch (parts_.add(qr, phone_, full, err)) {
                    case phone::ReplyAssembler::Result::Complete:
                        scanner_.stop();
                        handleQr(full);
                        std::fill(full.begin(), full.end(), '\0');
                        break;
                    case phone::ReplyAssembler::Result::Error:
                        scanner_.stop();
                        parts_.reset();
                        error_ = err;
                        mode_ = Mode::Welcome;
                        break;
                    default:
                        break;
                    }
                } else {
                    scanner_.stop();
                    handleQr(qr);
                }
            } else if (!scanner_.running()) {
                mode_ = Mode::Welcome;
                error_ = "The camera stopped unexpectedly.";
            }
            if (in.action(input::Action::Back)) { scanner_.stop(); mode_ = phone_.active() ? Mode::Phone : Mode::Welcome; }
            return;
        }
        if (mode_ == Mode::Working) return;
        if (mode_ == Mode::Phone) {
            if (in.action(input::Action::Select)) startScan();
            else if (in.key(KEY_Y)) startPhone();
            else if (in.action(input::Action::Back)) { mode_ = Mode::Welcome; }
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
            text(phone_.active() ? "Point the camera at the code on your phone" : "Point the camera at the QR code on your PC",
                 TOP_W / 2, 9, S, t.text, Center);
            return;
        }
        if (mode_ == Mode::Phone) {
            backdropTop();
            float qs = 216;
            rrect(8, 8, qs + 8, qs + 8, 10, rgba(255, 255, 255));
            if (!qrCode(qrText_, 12, 12, qs))
                text("Couldn't create the QR code", 12 + qs / 2, 12 + qs / 2, S, rgba(0, 0, 0), Center);
            float tx = qs + 30, tw = TOP_W - tx - 10;
            text("Sign in with", tx, 18, M, t.textDim);
            text("your phone", tx, 38, L, t.text);
            const char* steps[] = {lan_.listening() ? "Scan this code, or type the address below into your phone's browser."
                                                    : "Scan this code with your phone's camera.",
                                   "Log in to Spotify on the page that opens.",
                                   lan_.listening() ? "Tap \"Send to my 3DS\" on your phone. Done!"
                                                    : "Press A here and scan the code your phone shows."};
            float yy = 76;
            for (int i = 0; i < 3; i++) {
                circle(tx + 8, yy + 8, 8, t.accent);
                text(std::to_string(i + 1), tx + 8, yy + 1, XS, t.onAccent, Center);
                const auto& lines = wrap(steps[i], textScale(XS), tw - 22, 3);
                for (size_t k = 0; k < lines.size(); k++) text(lines[k], tx + 22, yy + k * 13, XS, t.text);
                yy += 18 + lines.size() * 13;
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
            header(phone_.active() ? "Scan the code on your phone" : "Scan setup QR code", false);
            const char* pc[] = {"1. Open Waveline Setup on your PC", "2. Connect your Spotify account there",
                                "3. Show the QR code to the 3DS camera", "Keep both on the same Wi-Fi network."};
            const char* ph[] = {"1. Finish logging in on your phone", "2. Your phone shows changing QR codes",
                                "3. Hold it 20-30 cm away, keep it still", "Unreadable? Lower the phone's brightness."};
            const char** steps = phone_.active() ? ph : pc;
            for (int i = 0; i < 4; i++) text(steps[i], 20, 48 + i * 22, S, i == 3 ? t.textDim : t.text, Left, 290);
            if (parts_.total() == 0) {
                // Diagnostic line: tells the user (and us) what the decoder is seeing.
                auto st = scanner_.stats();
                char buf[96];
                if (st.frames == 0) snprintf(buf, sizeof buf, "Starting the camera\xE2\x80\xA6");
                else if (st.seen == 0) snprintf(buf, sizeof buf, "No code in view yet (%lu frames checked)", (unsigned long)st.frames);
                else snprintf(buf, sizeof buf, "Seen %lu/%lu, unreadable %lu: lower phone brightness, move back",
                              (unsigned long)st.seen, (unsigned long)st.frames, (unsigned long)st.unreadable);
                text(buf, 20, 142, XS, t.textDim, Left, 290);
            }
            if (parts_.total() > 0) {
                // Progress through the phone's cycling codes.
                char buf[64];
                snprintf(buf, sizeof buf, "Got %d of %d parts. Keep holding steady\xE2\x80\xA6", parts_.have(), parts_.total());
                text(buf, 20, 142, S, t.accent, Left, 290);
                rect(20, 164, 280, 6, t.surface);
                rectGradH(20, 164, 280.f * parts_.have() / parts_.total(), 6, t.accent, t.accent2);
            }
            if (button("Cancel", 110, 186, 100, 30, in, false)) { scanner_.stop(); mode_ = phone_.active() ? Mode::Phone : Mode::Welcome; }
            return;
        }
        if (mode_ == Mode::Working) {
            loadingState(status_, 120);
            return;
        }
        if (mode_ == Mode::Phone) {
            if (header("Sign in with phone", true, in)) { mode_ = Mode::Welcome; return; }
            if (lan_.listening()) {
                // No camera needed: type the address, log in, tap "Send to my 3DS".
                text("On your phone's browser, go to:", 160, 40, S, t.textDim, Center);
                rrect(16, 60, 288, 40, 10, t.surface);
                text(addr_, 160, 68, L, t.accent, Center, 280);
                const auto& l = wrap("Log in to Spotify, then tap Send to my 3DS. Phone and 3DS must be on the same "
                                     "Wi-Fi. (Or scan the QR code above with the phone's camera.)",
                                     textScale(XS), 288, 3);
                for (size_t i = 0; i < l.size(); i++) text(l[i], 16, 106 + i * 13, XS, t.textDim);
                if (button("Scan phone's code  (A)", 16, 148, 140, 30, in, false, Icon::Qr)) { startScan(); return; }
                if (button("New code  (Y)", 164, 148, 140, 30, in, false, Icon::Refresh)) { startPhone(); return; }
                if (button("Back  (B)", 16, 186, 288, 28, in, false, Icon::Back)) { mode_ = Mode::Welcome; return; }
                return;
            }
            const auto& l = wrap("Scan the QR code on the top screen with your phone. When your phone shows a code, "
                                 "press the button below and point the 3DS camera at it.",
                                 textScale(S), 290, 4);
            for (size_t i = 0; i < l.size(); i++) text(l[i], 16, 44 + i * lineHeight(S), S, t.textDim);
            if (button("Scan phone's code  (A)", 16, 128, 288, 36, in, true, Icon::Qr, true)) { startScan(); return; }
            if (button("New QR code  (Y)", 16, 172, 140, 30, in, false, Icon::Refresh)) { startPhone(); return; }
            if (button("Back  (B)", 164, 172, 140, 30, in, false, Icon::Back)) { mode_ = Mode::Welcome; return; }
            if (!lan_.error().empty())   // shows why the no-camera Wi-Fi sign-in isn't offered
                text("Wi-Fi sign-in unavailable: " + lan_.error(), 160, 214, XS, t.danger, Center, 300);
            else
                text("No phone app needed - just the camera and a browser.", 160, 214, XS, t.textFaint, Center);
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
        qrText_ = phone::startUrl(phone_);
        lan_.setLanding(qrText_);   // typing the address leads to the same start link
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
        parts_.reset();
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
            qrText_.clear();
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
                         ? "That QR code isn't from Waveline. Scan the code shown on your phone or in the PC setup app."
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
    phone::ReplyAssembler parts_;
    auth::LanReceiver lan_;
    std::string addr_;   // what to type in the phone's browser
    phone::Session phone_;
    std::string qrText_;
    std::string error_, status_;
};

} // namespace

std::unique_ptr<Screen> makeSignIn() { return std::unique_ptr<Screen>(new SignInScreen()); }

} // namespace app
