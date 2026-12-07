// Waveline - Spotify Web API client core
#include "spotify/api.h"
#include "spotify/auth.h"

#include "networking/http.h"
#include "networking/network.h"

#include <json-c/json.h>

#include <atomic>

namespace spotify {

namespace {
const char kBase[] = "https://api.spotify.com/v1";
std::atomic<uint64_t> g_blockedUntilMs{0};
} // namespace

std::string describe(const ApiError& e)
{
    switch (e.kind) {
    case ErrKind::None: return "";
    case ErrKind::Offline: return "No internet connection. Check your Wi-Fi.";
    case ErrKind::Timeout: return "Spotify took too long to respond.";
    case ErrKind::SignedOut: return "Not signed in to Spotify.";
    case ErrKind::AuthRevoked: return "Spotify access was revoked. Please sign in again.";
    case ErrKind::AuthFailed: return "Couldn't refresh your Spotify login. Retrying soon.";
    case ErrKind::NoDevice: return "No active Spotify device. Open Spotify on a phone, PC or speaker, or pick a device.";
    case ErrKind::Premium: return "Spotify Premium is required for playback control.";
    case ErrKind::Restricted: return "Spotify doesn't allow that right now.";
    case ErrKind::RateLimited:
        return util::printf("Spotify is rate limiting requests. Try again in %ds.",
                            e.retryAfterSec > 0 ? e.retryAfterSec : 5);
    case ErrKind::NotFound: return "Not found on Spotify.";
    case ErrKind::Forbidden:
        return e.message.empty() ? "Spotify doesn't allow this app to access that." : e.message;
    case ErrKind::Server: return "Spotify is having problems. Try again shortly.";
    case ErrKind::Parse: return "Unexpected response from Spotify.";
    default: return e.message.empty() ? "Something went wrong." : e.message;
    }
}

namespace api {

static void fromNet(const net::HttpResponse& r, ApiError& err)
{
    err.kind = r.error == net::NetError::Timeout ? ErrKind::Timeout : ErrKind::Offline;
    if (r.error == net::NetError::Tls || r.error == net::NetError::Other || r.error == net::NetError::TooLarge)
        err.kind = ErrKind::Other;
    err.message = net::netErrorText(r.error);
}

bool call(const char* method, const std::string& path, const std::string& jsonBody, util::Json& out,
          ApiError& err, int timeoutMs)
{
    err = ApiError();
    out.reset();

    uint64_t now = util::nowMs();
    uint64_t blocked = g_blockedUntilMs.load();
    if (now < blocked) {
        err.kind = ErrKind::RateLimited;
        err.retryAfterSec = (int)((blocked - now + 999) / 1000);
        return false;
    }
    if (!net::wifiConnected()) {
        err.kind = ErrKind::Offline;
        err.message = "Wi-Fi is off or not connected.";
        return false;
    }

    for (int attempt = 0; attempt < 3; attempt++) {
        std::string token;
        TokenError te = Auth::get().accessToken(token, attempt > 0 && err.status == 401);
        if (te != TokenError::None) {
            err.kind = te == TokenError::SignedOut ? ErrKind::SignedOut
                     : te == TokenError::Revoked   ? ErrKind::AuthRevoked
                     : te == TokenError::Network   ? ErrKind::Offline
                                                   : ErrKind::AuthFailed;
            return false;
        }

        net::HttpRequest req;
        req.method = method;
        req.url = std::string(kBase) + path;
        req.timeoutMs = timeoutMs;
        req.headers.push_back("Authorization: Bearer " + token);
        req.headers.push_back("Accept: application/json");
        if (!jsonBody.empty()) {
            req.headers.push_back("Content-Type: application/json");
            req.body = jsonBody;
        }
        net::HttpResponse r = net::threadClient().perform(req);
        std::fill(token.begin(), token.end(), '\0');

        if (r.error != net::NetError::None) {
            fromNet(r, err);
            if (attempt == 0 && r.error == net::NetError::NoConnection) continue;  // stale keep-alive
            return false;
        }
        err.status = r.status;
        if (r.status >= 200 && r.status < 300) {
            err = ApiError();
            if (r.status != 204 && !r.body.empty()) {
                out.reset(util::jparse(r.body));
                if (!out && r.status == 200) {
                    // Some player endpoints answer 200 with a non-JSON body.
                    if (std::string(method) == "GET") { err.kind = ErrKind::Parse; return false; }
                }
            }
            return true;
        }

        util::Json ej(util::jparse(r.body));
        json_object* eo = util::jget(ej.get(), "error");
        err.reason = util::jstr(eo, "reason");
        err.message = util::jstr(eo, "message");

        if (r.status == 401 && attempt == 0) continue;  // token expired early: refresh and retry
        if (r.status == 401) { err.kind = ErrKind::AuthFailed; return false; }
        if (r.status == 429) {
            int ra = r.retryAfterSec > 0 ? r.retryAfterSec : 5;
            if (ra > 3600) ra = 3600;
            g_blockedUntilMs = util::nowMs() + (uint64_t)ra * 1000ULL;
            err.kind = ErrKind::RateLimited;
            err.retryAfterSec = ra;
            return false;
        }
        if (r.status >= 500) {
            if (attempt == 0 && std::string(method) == "GET") { util::sleepMs(400); continue; }
            err.kind = ErrKind::Server;
            return false;
        }
        if (r.status == 404) {
            err.kind = (err.reason == "NO_ACTIVE_DEVICE" || path.compare(0, 10, "/me/player") == 0)
                           ? ErrKind::NoDevice : ErrKind::NotFound;
            return false;
        }
        if (r.status == 403) {
            if (err.reason == "PREMIUM_REQUIRED") err.kind = ErrKind::Premium;
            else if (path.compare(0, 10, "/me/player") == 0) err.kind = ErrKind::Restricted;
            else err.kind = ErrKind::Forbidden;
            return false;
        }
        err.kind = ErrKind::Other;
        if (err.message.empty()) err.message = util::printf("Spotify error %d", r.status);
        return false;
    }
    if (err.kind == ErrKind::None) err.kind = ErrKind::Other;
    return false;
}

bool me(User& u, ApiError& err)
{
    util::Json j;
    if (!call("GET", "/me", "", j, err)) return false;
    if (!parseUser(j.get(), u)) { err.kind = ErrKind::Parse; return false; }
    return true;
}

} // namespace api
} // namespace spotify
