// Waveline - sign in with a phone (see phonelogin.h)
#include "spotify/phonelogin.h"

#include "core/crypto.h"
#include "core/util.h"
#include "networking/http.h"
#include "spotify/auth.h"

#include <json-c/json.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#if __has_include("buildconfig.h")
#include "buildconfig.h"
#endif
#ifndef S3DS_SETUP_PAGE_URL
#define S3DS_SETUP_PAGE_URL ""
#endif
#ifndef S3DS_DEFAULT_CLIENT_ID
#define S3DS_DEFAULT_CLIENT_ID ""
#endif

namespace spotify {
namespace phone {

namespace {
const char* kPrefix = "S3DSP1;";

bool isUrlSafe(const std::string& s, size_t minLen, size_t maxLen)
{
    if (s.size() < minLen || s.size() > maxLen) return false;
    for (char c : s)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
              c == '.' || c == '~'))
            return false;
    return true;
}

bool isClientId(const std::string& s)
{
    if (s.size() != 32) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    return true;
}

void wipeString(std::string& s)
{
    std::fill(s.begin(), s.end(), '\0');
    s.clear();
}
} // namespace

const char* configuredPageUrl() { return S3DS_SETUP_PAGE_URL; }
const char* defaultClientId() { return S3DS_DEFAULT_CLIENT_ID; }

void Session::wipe()
{
    wipeString(verifier);
    wipeString(challenge);
    wipeString(state);
    clientId.clear();
    lanHost.clear();
    pageUrl.clear();
}

bool begin(const std::string& pageUrl, const std::string& knownClientId, Session& out)
{
    out.wipe();
    uint8_t v[48], st[16];
    if (!crypto::randomBytes(v, sizeof v) || !crypto::randomBytes(st, sizeof st)) return false;
    out.verifier = util::base64Encode(v, sizeof v, true, false);   // 64 chars (RFC 7636: 43..128)
    uint8_t h[32];
    crypto::sha256((const uint8_t*)out.verifier.data(), out.verifier.size(), h);
    out.challenge = util::base64Encode(h, sizeof h, true, false);
    out.state = util::base64Encode(st, sizeof st, true, false);
    out.pageUrl = pageUrl;
    out.clientId = isClientId(knownClientId) ? knownClientId : std::string();
    memset(v, 0, sizeof v);
    return true;
}

std::string startUrl(const Session& s)
{
    // Fragment: never sent to the web server, so it doesn't end up in access logs.
    std::string u = s.pageUrl + "#v=1&c=" + s.challenge + "&s=" + s.state;
    if (!s.clientId.empty()) u += "&id=" + s.clientId;
    if (!s.lanHost.empty()) u += "&h=" + s.lanHost;
    return u;
}

bool isReply(const std::string& qr) { return qr.compare(0, strlen(kPrefix), kPrefix) == 0; }

bool parseReply(const std::string& qr, const Session& s, std::string& clientId, std::string& code, std::string& err)
{
    if (!isReply(qr)) { err = "That QR code isn't from the Waveline sign-in page."; return false; }
    if (!s.active()) { err = "Choose \"Sign in with phone\" first, then scan the code on your phone."; return false; }
    auto parts = util::split(qr.substr(strlen(kPrefix)), ';');
    if (parts.size() != 3) { err = "That QR code is damaged. Try again."; return false; }
    if (parts[0] != s.state) {
        err = "That code belongs to a different sign-in. Scan the new QR code on this 3DS with your phone again.";
        return false;
    }
    if (!isClientId(parts[1])) { err = "The Client ID in that code isn't valid."; return false; }
    if (!s.clientId.empty() && parts[1] != s.clientId) { err = "That code was made for a different Client ID."; return false; }
    if (!isUrlSafe(parts[2], 16, 1024)) { err = "That QR code is damaged. Try again."; return false; }
    clientId = parts[1];
    code = parts[2];
    return true;
}

bool ReplyAssembler::isPart(const std::string& qr) { return qr.compare(0, 4, "S3D2") == 0; }

void ReplyAssembler::reset()
{
    for (auto& p : parts_) {
        std::fill(p.begin(), p.end(), '\0');
        p.clear();
    }
    tag_.clear();
    count_ = have_ = 0;
}

ReplyAssembler::Result ReplyAssembler::add(const std::string& qr, const Session& s, std::string& full, std::string& err)
{
    if (!isPart(qr)) return Result::Ignored;
    if (!s.active()) { err = "Choose \"Sign in with phone\" first, then scan the code on your phone."; return Result::Error; }
    // S3D2 <i> <n> <tag:4> <chunk>
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : -1; };
    if (qr.size() < 11) { err = "That QR code is damaged. Try again."; return Result::Error; }
    int i = digit(qr[4]), n = digit(qr[5]);
    std::string tag = qr.substr(6, 4), chunk = qr.substr(10);
    if (n < 1 || n > kMaxParts || i < 1 || i > n || chunk.size() > 512) {
        err = "That QR code is damaged. Try again.";
        return Result::Error;
    }
    if (tag != s.state.substr(0, 4)) {
        err = "That code belongs to a different sign-in. Scan the new QR code on this 3DS with your phone again.";
        return Result::Error;
    }
    if (count_ != n || tag_ != tag) {   // first part, or the page restarted with a different split
        reset();
        tag_ = tag;
        count_ = n;
    }
    if (parts_[i - 1].empty()) {
        parts_[i - 1] = chunk;
        have_++;
    } else if (parts_[i - 1] != chunk) {   // same slot, different text: start over
        reset();
        tag_ = tag;
        count_ = n;
        parts_[i - 1] = chunk;
        have_ = 1;
    }
    if (have_ < count_) return Result::Progress;
    full.clear();
    for (int k = 0; k < count_; k++) full += parts_[k];
    reset();
    return Result::Complete;
}

bool complete(Session& s, const std::string& clientId, std::string& code, std::string& err)
{
    net::HttpRequest req;
    req.method = "POST";
    req.url = "https://accounts.spotify.com/api/token";
    req.timeoutMs = 20000;
    req.headers.push_back("Content-Type: application/x-www-form-urlencoded");
    req.body = "grant_type=authorization_code&code=" + util::urlEncode(code) +
               "&redirect_uri=" + util::urlEncode(s.pageUrl) + "&client_id=" + util::urlEncode(clientId) +
               "&code_verifier=" + util::urlEncode(s.verifier);
    net::HttpResponse resp = net::threadClient().perform(req);
    wipeString(req.body);
    wipeString(code);
    s.wipe();   // a code can only be redeemed once; start over on any failure

    if (resp.error != net::NetError::None) {
        err = "Couldn't reach Spotify. Check the Wi-Fi connection and try again.";
        return false;
    }
    util::Json j(util::jparse(resp.body));
    if (resp.status != 200) {
        std::string e = util::jstr(j.get(), "error"), d = util::jstr(j.get(), "error_description");
        if (e == "invalid_grant" && d.find("redirect") != std::string::npos)
            err = "Spotify rejected the sign-in page address. Add it exactly as a Redirect URI in your Spotify app.";
        else if (e == "invalid_grant")
            err = "That sign-in code expired or was already used. Start again.";
        else if (e == "invalid_client")
            err = "Spotify doesn't recognise that Client ID.";
        else
            err = "Spotify refused the sign-in (HTTP " + std::to_string(resp.status) + "). Try again.";
        wipeString(resp.body);
        return false;
    }
    std::string rt = util::jstr(j.get(), "refresh_token");
    wipeString(resp.body);
    if (rt.empty()) { err = "Spotify didn't return a login. Try again."; return false; }

    json_object* o = json_object_new_object();
    json_object_object_add(o, "client_id", json_object_new_string(clientId.c_str()));
    json_object_object_add(o, "refresh_token", json_object_new_string(rt.c_str()));
    std::string payload = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    json_object_put(o);
    bool ok = Auth::get().importJson(payload, err);
    wipeString(payload);
    wipeString(rt);
    return ok;
}

} // namespace phone
} // namespace spotify
