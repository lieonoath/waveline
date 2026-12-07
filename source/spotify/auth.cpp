// Waveline - Spotify account / OAuth token management
#include "spotify/auth.h"

#include "core/crypto.h"
#include "core/paths.h"
#include "core/util.h"
#include "networking/http.h"
#include "networking/network.h"

#include <json-c/json.h>

#include <cstring>
#include <vector>

namespace spotify {

namespace {

const char kTokenUrl[] = "https://accounts.spotify.com/api/token";
const char kAccountMagic[4] = {'S', '3', 'D', 'A'};
const uint8_t kAccountVersion = 1;
const char kHandoffAad[] = "S3DS-handoff-v1|";

bool validToken(const std::string& s, size_t maxLen)
{
    if (s.empty() || s.size() > maxLen) return false;
    for (unsigned char c : s)
        if (c < 0x21 || c > 0x7e) return false;
    return true;
}

void deriveAccountKey(const uint8_t salt[16], uint8_t key[32])
{
    uint8_t secret[32];
    crypto::consoleSecret(secret);
    std::string m = "Spotify3DS/account-key/v1";
    m.append((const char*)secret, 32);
    m.append((const char*)salt, 16);
    crypto::sha256((const uint8_t*)m.data(), m.size(), key);
    memset(secret, 0, sizeof secret);
}

} // namespace

Auth& Auth::get()
{
    static Auth a;
    return a;
}

std::string Auth::loadOnStartup()
{
    std::string msg;
    if (util::fileExists(paths::importConfig())) {
        std::string err;
        if (importFromSd(err)) msg = "Spotify account imported from SD card.";
        else msg = "Couldn't import config.json: " + err;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    if (state_ == AuthState::SignedOut) loadLocked();
    return msg;
}

AuthState Auth::state()
{
    std::lock_guard<std::mutex> lk(mtx_);
    return state_;
}

std::string Auth::clientId()
{
    std::lock_guard<std::mutex> lk(mtx_);
    return creds_.clientId;
}

std::string Auth::displayName()
{
    std::lock_guard<std::mutex> lk(mtx_);
    return creds_.displayName;
}

void Auth::setDisplayName(const std::string& name)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (name.empty() || name == creds_.displayName) return;
    creds_.displayName = name;
    saveLocked();
}

bool Auth::loadLocked()
{
    std::string raw;
    if (!util::readFile(paths::account(), raw, 64 * 1024)) return false;
    const size_t hdr = 4 + 1 + 16 + 12;
    if (raw.size() < hdr + 16 || memcmp(raw.data(), kAccountMagic, 4) != 0 ||
        (uint8_t)raw[4] != kAccountVersion)
        return false;
    const uint8_t* p = (const uint8_t*)raw.data();
    uint8_t key[32];
    deriveAccountKey(p + 5, key);
    std::string plain;
    bool ok = crypto::gcmDecrypt(key, p + 21, "S3DS-account", p + hdr, raw.size() - hdr, plain);
    memset(key, 0, sizeof key);
    if (!ok) return false;  // different console, or corrupted
    util::Json j(util::jparse(plain));
    Credentials c;
    c.clientId = util::jstr(j.get(), "client_id");
    c.refreshToken = util::jstr(j.get(), "refresh_token");
    c.displayName = util::jstr(j.get(), "display_name");
    bool revoked = util::jbool(j.get(), "revoked");
    std::fill(plain.begin(), plain.end(), '\0');
    if (!validToken(c.clientId, 64) || !validToken(c.refreshToken, 1024)) return false;
    creds_ = c;
    state_ = revoked ? AuthState::Revoked : AuthState::Ready;
    return true;
}

bool Auth::saveLocked()
{
    json_object* o = json_object_new_object();
    json_object_object_add(o, "client_id", json_object_new_string(creds_.clientId.c_str()));
    json_object_object_add(o, "refresh_token", json_object_new_string(creds_.refreshToken.c_str()));
    json_object_object_add(o, "display_name", json_object_new_string(creds_.displayName.c_str()));
    json_object_object_add(o, "revoked", json_object_new_boolean(state_ == AuthState::Revoked));
    std::string plain = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    json_object_put(o);

    uint8_t salt[16], nonce[12], key[32];
    if (!crypto::randomBytes(salt, sizeof salt) || !crypto::randomBytes(nonce, sizeof nonce))
        return false;
    deriveAccountKey(salt, key);
    std::vector<uint8_t> ct;
    bool ok = crypto::gcmEncrypt(key, nonce, "S3DS-account", plain, ct);
    memset(key, 0, sizeof key);
    std::fill(plain.begin(), plain.end(), '\0');
    if (!ok) return false;
    std::string file(kAccountMagic, 4);
    file += (char)kAccountVersion;
    file.append((const char*)salt, 16);
    file.append((const char*)nonce, 12);
    file.append((const char*)ct.data(), ct.size());
    paths::ensureDirs();
    return util::writeFileAtomic(paths::account(), file);
}

bool Auth::importJson(const std::string& json, std::string& err)
{
    util::Json j(util::jparse(json));
    if (!j) { err = "The file is not valid JSON."; return false; }
    Credentials c;
    c.clientId = util::trim(util::jstr(j.get(), "client_id"));
    c.refreshToken = util::trim(util::jstr(j.get(), "refresh_token"));
    c.displayName = util::jstr(j.get(), "display_name");
    if (!validToken(c.clientId, 64)) { err = "Missing or invalid client_id."; return false; }
    if (!validToken(c.refreshToken, 1024) || c.refreshToken == "REPLACE_ME") {
        err = "Missing refresh_token. Run Waveline Setup on your PC first.";
        return false;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    creds_ = c;
    state_ = AuthState::Ready;
    access_.clear();
    expiresAtMs_ = 0;
    if (!saveLocked()) { err = "Couldn't write account.dat to the SD card."; return false; }
    imported_ = true;
    return true;
}

bool Auth::importFromSd(std::string& err)
{
    std::string raw;
    if (!util::readFile(paths::importConfig(), raw, 64 * 1024)) {
        err = "No config.json found in SD:/3ds/Waveline/";
        return false;
    }
    bool ok = importJson(raw, err);
    std::fill(raw.begin(), raw.end(), '\0');
    // The plaintext file has served its purpose: the token now lives only in
    // the console-bound account.dat.
    if (ok) util::removeFile(paths::importConfig());
    return ok;
}

bool Auth::parseHandoffQr(const std::string& qr, std::string& url, std::string& sid, uint8_t key[32])
{
    // S3DS1;<ipv4>:<port>;<session-id>;<base64url key>
    auto parts = util::split(util::trim(qr), ';');
    if (parts.size() != 4 || parts[0] != "S3DS1") return false;
    const std::string& hostPort = parts[1];
    auto colon = hostPort.find(':');
    if (colon == std::string::npos || colon == 0) return false;
    for (char c : hostPort)
        if (!((c >= '0' && c <= '9') || c == '.' || c == ':')) return false;
    sid = parts[2];
    if (sid.size() < 16 || sid.size() > 64) return false;
    for (char c : sid)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    std::vector<uint8_t> k;
    if (!util::base64Decode(parts[3], k) || k.size() != 32) return false;
    memcpy(key, k.data(), 32);
    url = "http://" + hostPort + "/handoff/" + sid;
    return true;
}

bool Auth::decryptHandoff(const std::string& body, const std::string& sid, const uint8_t key[32],
                          std::string& plain)
{
    util::Json j(util::jparse(body));
    if (!j || util::jint(j.get(), "v") != 1) return false;
    std::vector<uint8_t> nonce, data;
    if (!util::base64Decode(util::jstr(j.get(), "nonce"), nonce) || nonce.size() != 12) return false;
    if (!util::base64Decode(util::jstr(j.get(), "data"), data) || data.size() < 17) return false;
    return crypto::gcmDecrypt(key, nonce.data(), std::string(kHandoffAad) + sid, data.data(),
                              data.size(), plain);
}

bool Auth::importFromHandoff(const std::string& qrText, std::string& err)
{
    std::string url, sid;
    uint8_t key[32];
    if (!parseHandoffQr(qrText, url, sid, key)) {
        err = "That QR code isn't a Waveline Setup code.";
        return false;
    }
    net::HttpRequest req;
    req.url = url;
    req.timeoutMs = 10000;
    req.maxBytes = 16 * 1024;
    net::HttpResponse resp = net::threadClient().perform(req);
    if (resp.error != net::NetError::None) {
        err = "Couldn't reach your PC. Make sure both are on the same Wi-Fi and the "
              "setup app is still open (allow it through Windows Firewall).";
        memset(key, 0, sizeof key);
        return false;
    }
    if (resp.status == 410 || resp.status == 404) {
        err = "This QR code has expired or was already used. Generate a new one on your PC.";
        memset(key, 0, sizeof key);
        return false;
    }
    std::string plain;
    bool ok = resp.status == 200 && decryptHandoff(resp.body, sid, key, plain);
    memset(key, 0, sizeof key);
    if (!ok) { err = "The setup data couldn't be decrypted."; return false; }
    ok = importJson(plain, err);
    std::fill(plain.begin(), plain.end(), '\0');
    return ok;
}

void Auth::signOut()
{
    std::lock_guard<std::mutex> lk(mtx_);
    std::fill(creds_.refreshToken.begin(), creds_.refreshToken.end(), '\0');
    std::fill(access_.begin(), access_.end(), '\0');
    creds_ = Credentials();
    access_.clear();
    expiresAtMs_ = 0;
    state_ = AuthState::SignedOut;
    util::removeFile(paths::account());
    util::removeFile(paths::importConfig());
}

TokenError Auth::refreshLocked()
{
    net::HttpRequest req;
    req.method = "POST";
    req.url = kTokenUrl;
    req.headers.push_back("Content-Type: application/x-www-form-urlencoded");
    req.body = "grant_type=refresh_token&refresh_token=" + util::urlEncode(creds_.refreshToken) +
               "&client_id=" + util::urlEncode(creds_.clientId);
    req.timeoutMs = 12000;
    net::HttpResponse resp = net::threadClient().perform(req);
    std::fill(req.body.begin(), req.body.end(), '\0');
    if (resp.error != net::NetError::None) return TokenError::Network;

    util::Json j(util::jparse(resp.body));
    if (resp.status == 200) {
        std::string at = util::jstr(j.get(), "access_token");
        int64_t exp = util::jint(j.get(), "expires_in", 3600);
        if (at.empty()) return TokenError::Server;
        access_ = at;
        expiresAtMs_ = util::nowMs() + (uint64_t)(exp > 120 ? exp - 60 : exp) * 1000ULL;
        // PKCE refresh tokens rotate: persist the replacement immediately.
        std::string rt = util::jstr(j.get(), "refresh_token");
        if (!rt.empty() && rt != creds_.refreshToken && validToken(rt, 1024)) {
            creds_.refreshToken = rt;
            saveLocked();
        }
        return TokenError::None;
    }
    std::string e = util::jstr(j.get(), "error");
    if (resp.status == 400 && (e == "invalid_grant" || e == "invalid_client")) {
        state_ = AuthState::Revoked;
        access_.clear();
        saveLocked();
        return TokenError::Revoked;
    }
    return TokenError::Server;
}

TokenError Auth::accessToken(std::string& out, bool forceRefresh)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (state_ == AuthState::SignedOut) return TokenError::SignedOut;
    if (state_ == AuthState::Revoked) return TokenError::Revoked;
    if (forceRefresh || access_.empty() || util::nowMs() >= expiresAtMs_) {
        TokenError e = refreshLocked();
        if (e != TokenError::None) return e;
    }
    out = access_;
    return TokenError::None;
}

} // namespace spotify
