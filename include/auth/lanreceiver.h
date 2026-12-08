// Waveline - receive the phone sign-in over the local network
//
// While the sign-in screen is open the 3DS listens on the LAN. Typing
// http://<3DS ip>/ into a browser leads to the sign-in page (start link,
// which carries the 3DS's address as h=<8 hex IPv4><4 hex port>). After the
// Spotify login the page opens
//     http://<3DS ip>:<port>/c?s=<state>&id=<client id>&code=<code>
// and the 3DS signs in. It is plain HTTP inside the home network, which is fine
// for this value: the code is single-use, short-lived and worthless without the
// PKCE verifier that never leaves the 3DS.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace auth {

class LanReceiver {
public:
    ~LanReceiver() { stop(); }
    // ipNetOrder: this device's IPv4 address in network byte order (0 = unknown).
    // On success `host` is the 12-hex-digit h= value for the QR code.
    bool start(uint32_t ipNetOrder, std::string& host);
    // Why the last start() failed, for the screen (empty after success).
    const std::string& error() const { return error_; }
    void stop();
    bool listening() const { return fd_ >= 0; }
    // Where "http://<3DS address>/" sends the browser: the sign-in start link.
    void setLanding(const std::string& url) { landing_ = url; }
    uint16_t port() const { return port_; }

    // Non-blocking; call once per frame. When a sign-in request arrives it is turned
    // into the phone reply text "S3DSP1;<state>;<client id>;<code>" and passed to
    // `accept`, which validates it (returning false with an error message to
    // reject). The phone gets a matching page. Returns the reply when accepted.
    // Keep polling after that: browsers sometimes repeat the request, and the
    // accepted one gets the same "Sent to your 3DS" page again instead of an error.
    bool poll(const std::function<bool(const std::string& reply, std::string& err)>& accept, std::string& reply);

private:
    bool serve(int client, const std::function<bool(const std::string&, std::string&)>& accept, std::string& reply,
               bool& accepted);
    int fd_ = -1;
    uint16_t port_ = 0;
    std::string landing_;
    std::string acceptedTarget_;   // the request already accepted (repeats are answered, not re-run)
    std::string error_;
};

} // namespace auth
