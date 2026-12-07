// Waveline - receive the phone sign-in over the local network
//
// While the 3DS shows its sign-in QR code it also listens on the LAN. The QR
// code carries the 3DS's address (h=<8 hex IPv4><4 hex port>), so after the
// Spotify login the phone page simply opens
//     http://<3DS ip>:<port>/c?s=<state>&id=<client id>&code=<code>
// and the 3DS signs in at once, with no second QR code to scan. Opening
// http://<3DS ip>/ (typed in the phone's browser) leads to the same start link
// as the QR code, so no QR code is needed at all. It is plain HTTP
// inside the home network, which is fine for this value: the code is single-use,
// short-lived and worthless without the PKCE verifier that never leaves the 3DS
// (the same reason it may be shown as a QR code). If the phone is not on the same
// network, the page falls back to the cycling QR codes.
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
    // Where "http://<3DS address>/" sends the phone: the same start link as the QR code,
    // so the user can type the address instead of scanning anything.
    void setLanding(const std::string& url) { landing_ = url; }
    uint16_t port() const { return port_; }

    // Non-blocking; call once per frame. When a sign-in request arrives it is turned
    // into the phone reply text "S3DSP1;<state>;<client id>;<code>" and passed to
    // `accept`, which validates it (returning false with an error message to
    // reject). The phone gets a matching page. Returns the reply when accepted.
    bool poll(const std::function<bool(const std::string& reply, std::string& err)>& accept, std::string& reply);

private:
    void serve(int client, const std::function<bool(const std::string&, std::string&)>& accept, std::string& reply,
               bool& accepted);
    int fd_ = -1;
    uint16_t port_ = 0;
    std::string landing_;
    std::string error_;
};

} // namespace auth
