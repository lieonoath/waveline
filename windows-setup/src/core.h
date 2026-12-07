// Waveline Setup - Windows companion utility (core logic, no UI)
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace setup {

constexpr const char* kRedirectUri = "http://127.0.0.1:8888/callback";
constexpr const char* kScopes =
    "user-read-playback-state user-modify-playback-state user-read-currently-playing "
    "user-read-recently-played user-library-read user-library-modify playlist-read-private "
    "playlist-read-collaborative user-follow-read";

// ---- crypto (Windows CNG) ------------------------------------------------------------
bool randomBytes(uint8_t* out, size_t len);
bool sha256(const void* data, size_t len, uint8_t out[32]);
bool aesGcmEncrypt(const uint8_t key[32], const uint8_t nonce[12], const std::string& aad,
                   const std::string& plain, std::string& cipherAndTag);
std::string base64(const uint8_t* d, size_t n, bool url, bool pad);
std::string randomUrlSafe(size_t bytes);
std::string pkceChallenge(const std::string& verifier);
std::string urlEncode(const std::string& s);
std::string jsonEscape(const std::string& s);
std::string jsonGetString(const std::string& json, const std::string& key);   // tiny extractor

// ---- HTTPS (WinHTTP) -------------------------------------------------------------------
struct HttpResult {
    int status = 0;
    std::string body;
    std::string error;
};
HttpResult httpsRequest(const std::wstring& host, const std::wstring& path, const wchar_t* method,
                        const std::string& body, const std::vector<std::wstring>& headers);

// ---- OAuth PKCE ----------------------------------------------------------------------------
struct Account {
    std::string clientId;
    std::string refreshToken;
    std::string displayName;
    std::string userId;
};

// Runs the full browser flow. status() receives progress text. cancel stops waiting.
bool authorize(const std::string& clientId, std::function<void(const std::wstring&)> status,
               std::atomic<bool>& cancel, Account& out, std::wstring& err);

// ---- config + handoff -------------------------------------------------------------------------
std::string configJson(const Account& a);

struct HandoffInfo {
    std::string qrText;
    std::string ip;
    int port = 0;
    int64_t expiresAt = 0;   // unix seconds
};

class HandoffServer {
public:
    ~HandoffServer() { stop(); }
    // Encrypts the account and starts listening on the chosen LAN address.
    bool start(const Account& a, const std::string& ip, HandoffInfo& info, std::wstring& err);
    void stop();
    bool running() const { return running_; }
    bool delivered() const { return delivered_; }
    std::string lastPeer() const { return peer_; }
private:
    void loop();
    uintptr_t sock_ = ~(uintptr_t)0;
    std::atomic<bool> running_{false};
    std::atomic<bool> delivered_{false};
    std::string sid_, body_, peer_;
    int64_t expiresAt_ = 0;
    void* thread_ = nullptr;
};

std::vector<std::string> lanAddresses();   // best first

// SD card helpers
std::vector<std::wstring> removableDrives();   // "E:\\" ... (3DS cards first)
bool writeConfigTo(const std::wstring& root, const std::string& json, std::wstring& writtenPath, std::wstring& err);

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);

} // namespace setup
