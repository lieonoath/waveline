// Waveline - Spotify account / OAuth token management
//
// The 3DS never sees a password or client secret. Sign-in is Authorization
// Code + PKCE through the user's phone browser (spotify/phonelogin.h); the
// resulting client ID and refresh token are stored encrypted with a key bound
// to this console (account.dat).
#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace spotify {

enum class AuthState {
    SignedOut,   // no credentials stored
    Ready,       // credentials present (token may still need a refresh)
    Revoked,     // Spotify rejected the refresh token (invalid_grant)
};

struct Credentials {
    std::string clientId;
    std::string refreshToken;
    std::string displayName;   // informational, from the setup utility
};

enum class TokenError {
    None,
    SignedOut,
    Revoked,      // must re-authenticate
    Network,      // transient: no Wi-Fi / timeout
    Server,       // Spotify accounts service error
};

class Auth {
public:
    static Auth& get();

    // Load account.dat. Returns a short status for the UI (empty = nothing notable).
    std::string loadOnStartup();

    AuthState state();
    std::string clientId();
    std::string displayName();
    bool importedThisLaunch() const { return imported_; }

    // Thread-safe; refreshes when the cached token is within 60 s of expiry.
    TokenError accessToken(std::string& out, bool forceRefresh = false);

    // Store new credentials from JSON ({"client_id","refresh_token",...}).
    bool importJson(const std::string& json, std::string& err);

    void signOut();       // wipe stored credentials
    void setDisplayName(const std::string& name);

private:
    Auth() = default;
    bool saveLocked();
    bool loadLocked();
    TokenError refreshLocked();

    std::mutex mtx_;
    Credentials creds_;
    AuthState state_ = AuthState::SignedOut;
    std::string access_;
    uint64_t expiresAtMs_ = 0;
    bool imported_ = false;
};

} // namespace spotify
