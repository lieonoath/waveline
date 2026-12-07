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
    // Older versions could import a plaintext config.json made by a PC tool.
    // It is no longer read; delete any leftover copy so no token sits on the SD card.
    if (util::fileExists(paths::importConfig())) util::removeFile(paths::importConfig());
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
        err = "Missing refresh_token.";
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
