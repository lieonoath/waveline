// Waveline - Sign-in from any browser on the same Wi-Fi (see auth/lanreceiver.h and
// spotify/phonelogin.h)
#include "app.h"
#include "auth/lanreceiver.h"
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
        lan_.stop();
        phone_.wipe();
    }

    void update(input::State& in, float) override
    {
        in_ = &in;
        // Keep listening while signing in too: a browser may repeat its request, and it
        // should get "Sent to your 3DS" again rather than "refused to connect".
        if ((mode_ == Mode::Phone || mode_ == Mode::Working) && lan_.listening()) {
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
            if (got && mode_ == Mode::Phone) {
                handleReply(reply);
                std::fill(reply.begin(), reply.end(), '\0');
                return;
            }
        }
        if (mode_ == Mode::Working) return;
        if (mode_ == Mode::Phone) {
            // If the Wi-Fi receiver couldn't start (e.g. Wi-Fi still connecting), retry on its own.
            if (!lan_.listening() && util::nowMs() >= retryAtMs_) startPhone();
            if (in.action(input::Action::Back)) { lan_.stop(); mode_ = Mode::Welcome; }
            return;
        }
        if (phone::enabled() && in.action(input::Action::Select)) startPhone();
        else if (in.key(KEY_START)) App::get().requestQuit();
    }

    void drawTop() override
    {
        const Theme& t = theme();
        if (mode_ == Mode::Phone) {
            backdropTop();
            text("Sign in", TOP_W / 2, 14, L, t.text, Center);
            if (!lan_.listening()) {
                const auto& l = wrap("Wi-Fi sign-in couldn't start (" + lan_.error() +
                                         "). Check the 3DS is connected to Wi-Fi. Trying again automatically\xE2\x80\xA6",
                                     textScale(S), 340, 6);
                for (size_t i = 0; i < l.size(); i++)
                    text(l[i], TOP_W / 2, 70 + i * lineHeight(S), S, t.danger, Center);
                return;
            }
            text("In any web browser, go to:", TOP_W / 2, 48, S, t.textDim, Center);
            rrect(40, 70, TOP_W - 80, 54, 14, t.surface);
            text(addr_, TOP_W / 2, 80, XXL, t.accent, Center, TOP_W - 100);
            const char* steps[] = {"Phone, tablet or PC on the same Wi-Fi",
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

        if (mode_ == Mode::Working) {
            loadingState(status_, 120);
            return;
        }
        if (mode_ == Mode::Phone) {
            if (header("Sign in", true, in)) { lan_.stop(); mode_ = Mode::Welcome; return; }
            const auto& l = wrap(lan_.listening()
                                     ? "Type the address on the top screen into a browser on your phone, tablet or computer. "
                                       "Waveline signs in as soon as you tap Send to my 3DS on your phone."
                                     : "Wi-Fi sign-in isn't available right now. Check the 3DS is connected to "
                                       "Wi-Fi. Waveline keeps trying automatically.",
                                 textScale(S), 288, 5);
            for (size_t i = 0; i < l.size(); i++) text(l[i], 16, 44 + i * lineHeight(S), S, t.textDim);
            if (button("Back  (B)", 90, 150, 140, 32, in, false, Icon::Back)) { lan_.stop(); mode_ = Mode::Welcome; return; }
            text(lan_.listening() ? "Not working? Check the phone isn't on mobile data or guest Wi-Fi."
                                  : "Problem: " + lan_.error(),
                 160, 200, XS, lan_.listening() ? t.textFaint : t.danger, Center, 300);
            return;
        }

        text("Sign in to Spotify", 16, 10, L, t.text);
        if (phone::enabled()) {
            const auto& intro = wrap("Use a browser on any phone, tablet or computer on the same Wi-Fi as this 3DS.",
                                     textScale(S), 290, 3);
            for (size_t i = 0; i < intro.size(); i++) text(intro[i], 16, 36 + i * lineHeight(S), S, t.textDim);
            if (button("Sign in  (A)", 16, 96, 288, 44, in, true, Icon::Phone, true)) { startPhone(); return; }
        } else {
            const auto& intro = wrap("This build has no sign-in page set. Rebuild it with SETUP_PAGE_URL "
                                     "(see the README).", textScale(S), 290, 4);
            for (size_t i = 0; i < intro.size(); i++) text(intro[i], 16, 40 + i * lineHeight(S), S, t.warning);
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
    enum class Mode { Welcome, Phone, Working };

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
        retryAtMs_ = util::nowMs() + 3000;
        startLink_ = phone::startUrl(phone_);
        lan_.setLanding(startLink_);   // typing the address leads to the same start link
        mode_ = Mode::Phone;
    }

    void handleReply(const std::string& reply)
    {
        std::string cid, code, err;
        if (!phone::parseReply(reply, phone_, cid, code, err)) {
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
        net::submit(net::Lane::Content, [this, alive = alive_, s, cid, code]() mutable {
            std::string e;
            bool ok = phone::complete(s, cid, code, e);
            net::postToMain([this, alive, ok, e] { if (!*alive) return;  finish(ok, e); });
        });
    }

    void finish(bool ok, const std::string& err)
    {
        if (!ok) {
            lan_.stop();
            mode_ = Mode::Welcome;
            error_ = err;
            return;
        }
        status_ = "Checking your Spotify account\xE2\x80\xA6";
        // Validate the credentials with a real API call before continuing.
        net::submit(net::Lane::Content, [this, alive = alive_] {
            User u;
            ApiError e;
            bool good = api::me(u, e);
            net::postToMain([this, alive, good, e, u] {
                if (!*alive) return;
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
    auth::LanReceiver lan_;
    std::string addr_;   // what to type in the browser
    uint64_t retryAtMs_ = 0;   // when to retry starting the Wi-Fi receiver
    phone::Session phone_;
    std::string startLink_;
    std::string error_, status_;
};

} // namespace

std::unique_ptr<Screen> makeSignIn() { return std::unique_ptr<Screen>(new SignInScreen()); }

} // namespace app
