// Waveline - Spotify account / OAuth token management
//
// The 3DS never sees a password or client secret. The Windows setup utility
// performs Authorization Code + PKCE in the user's browser and hands the 3DS a
// client ID and refresh token, either through an encrypted one-time LAN
// handoff (QR code) or an SD card file. The 3DS re-encrypts them with a key
// bound to this console (account.dat) and deletes the plaintext import file.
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

    // Load account.dat; if a plaintext config.json import exists, migrate it.
    // Returns a short status for the UI (empty = nothing notable).
    std::string loadOnStartup();

    AuthState state();
    std::string clientId();
    std::string displayName();
    bool importedThisLaunch() const { return imported_; }

    // Thread-safe; refreshes when the cached token is within 60 s of expiry.
    TokenError accessToken(std::string& out, bool forceRefresh = false);

    // Import from the setup utility's JSON ({"client_id","refresh_token",...}).
    bool importJson(const std::string& json, std::string& err);
    // Look for SD:/3ds/Waveline/config.json and import it.
    bool importFromSd(std::string& err);
    // Fetch credentials from the PC through the QR-code handoff.
    bool importFromHandoff(const std::string& qrText, std::string& err);

    void signOut();       // wipe stored credentials
    void setDisplayName(const std::string& name);

    // Exposed for host tests.
    static bool parseHandoffQr(const std::string& qr, std::string& url, std::string& sid,
                               uint8_t key[32]);
    static bool decryptHandoff(const std::string& body, const std::string& sid,
                               const uint8_t key[32], std::string& plain);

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
