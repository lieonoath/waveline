// Waveline - receive the phone sign-in over the local network (see lanreceiver.h)
#include "auth/lanreceiver.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace auth {

namespace {
// Port 80 first, so the address to type is just the IP; then a fixed fallback range.
const uint16_t kPorts[] = {80, 47850, 47851, 47852, 47853, 47854, 47855, 47856, 47857, 47858, 47859};
const size_t kMaxRequest = 4096;
const int kReadTimeoutMs = 400;   // browsers sometimes open idle "preconnect" sockets

void setNonBlocking(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

bool safeValue(const std::string& v)
{
    if (v.empty() || v.size() > 1024) return false;
    for (char c : v)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
              c == '.' || c == '~'))
            return false;
    return true;
}

std::string param(const std::string& query, const char* name)
{
    std::string key = std::string(name) + "=";
    size_t pos = 0;
    while (pos < query.size()) {
        size_t end = query.find('&', pos);
        if (end == std::string::npos) end = query.size();
        if (query.compare(pos, key.size(), key) == 0) return query.substr(pos + key.size(), end - pos - key.size());
        pos = end + 1;
    }
    return "";
}

std::string page(bool ok, const std::string& msg)
{
    std::string esc;
    for (char c : msg) {
        if (c == '<') esc += "&lt;";
        else if (c == '>') esc += "&gt;";
        else if (c == '&') esc += "&amp;";
        else esc += c;
    }
    return std::string("<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
                       "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
                       "<title>Waveline</title><style>"
                       "body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;"
                       "background:#0b0b11;color:#f4f2ff;font:17px/1.5 -apple-system,system-ui,sans-serif;text-align:center}"
                       "main{max-width:420px;padding:32px 24px}h1{font-size:26px;margin:12px 0}"
                       "p{color:#b9b4d6}.i{font-size:56px}</style></head><body><main>") +
           (ok ? "<div class=\"i\">&#x2705;</div><h1>Sent to your 3DS</h1><p>Look at your 3DS: it is finishing the "
                 "sign-in. You can close this tab.</p>"
               : "<div class=\"i\">&#x26A0;&#xFE0F;</div><h1>Not signed in</h1><p>" + esc +
                     "</p><p>Go back and tap Send to my 3DS again, or start again from Sign in on your 3DS.</p>") +
           "</main></body></html>";
}

// Close after the browser has had the whole response: stop sending, let the peer
// close its side (bounded wait), then close. An immediate close() could reset the
// connection before the page arrived, and the browser would retry the request.
void closeGracefully(int fd)
{
    shutdown(fd, SHUT_WR);
    char buf[256];
    for (int waited = 0; waited < 300;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n == 0) break;          // peer closed
        if (n > 0) continue;        // discard anything else it sent
        if (errno != EAGAIN && errno != EWOULDBLOCK) break;
        struct pollfd p = {fd, POLLIN, 0};
        ::poll(&p, 1, 20);
        waited += 20;
    }
    close(fd);
}

void sendAll(int fd, const std::string& s)
{
    size_t off = 0;
    int idle = 0;
    while (off < s.size() && idle < 20) {
        ssize_t n = send(fd, s.data() + off, s.size() - off, 0);
        if (n > 0) { off += (size_t)n; idle = 0; continue; }
        struct pollfd p = {fd, POLLOUT, 0};
        poll(&p, 1, 50);
        idle++;
    }
}

void respond(int fd, int status, const std::string& body, const std::string& location = "")
{
    char head[256];
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
             "Referrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: %u\r\n",
             status,
             status == 200 ? "OK" : status == 302 ? "Found" : status == 404 ? "Not Found" : "Bad Request",
             (unsigned)body.size());
    std::string h = head;
    if (!location.empty()) h += "Location: " + location + "\r\n";
    sendAll(fd, h + "\r\n" + body);
}
} // namespace

bool LanReceiver::start(uint32_t ipNetOrder, std::string& host)
{
    stop();
    error_.clear();
    char eb[64];
    if (ipNetOrder == 0) { error_ = "no IP address (is Wi-Fi connected?)"; return false; }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { snprintf(eb, sizeof eb, "socket failed (errno %d)", errno); error_ = eb; return false; }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    for (uint16_t p : kPorts) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(p);
        a.sin_addr.s_addr = INADDR_ANY;
        if (bind(fd, (struct sockaddr*)&a, sizeof a) == 0 && listen(fd, 4) == 0) {
            port_ = p;
            fd_ = fd;
            setNonBlocking(fd_);
            const uint8_t* ip = (const uint8_t*)&ipNetOrder;
            char buf[16];
            snprintf(buf, sizeof buf, "%02x%02x%02x%02x%04x", ip[0], ip[1], ip[2], ip[3], port_);
            host = buf;
            return true;
        }
    }
    snprintf(eb, sizeof eb, "no free port (errno %d)", errno);
    error_ = eb;
    close(fd);
    return false;
}

void LanReceiver::stop()
{
    std::fill(acceptedTarget_.begin(), acceptedTarget_.end(), '\0');
    acceptedTarget_.clear();
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    port_ = 0;
}

bool LanReceiver::poll(const std::function<bool(const std::string&, std::string&)>& accept, std::string& reply)
{
    if (fd_ < 0) return false;
    bool accepted = false;
    for (int i = 0; i < 4 && !accepted; i++) {   // a few queued connections per frame at most
        int c = ::accept(fd_, nullptr, nullptr);
        if (c < 0) break;
        setNonBlocking(c);
        if (serve(c, accept, reply, accepted)) closeGracefully(c);   // a page was sent
        else close(c);                                                 // idle or not HTTP
    }
    return accepted;
}

bool LanReceiver::serve(int c, const std::function<bool(const std::string&, std::string&)>& accept, std::string& reply,
                        bool& accepted)
{
    std::string req;
    char buf[512];
    int waited = 0;
    while (req.find("\r\n\r\n") == std::string::npos && req.size() < kMaxRequest && waited < kReadTimeoutMs) {
        ssize_t n = recv(c, buf, sizeof buf, 0);
        if (n > 0) { req.append(buf, (size_t)n); continue; }
        if (n == 0) break;   // closed
        struct pollfd p = {c, POLLIN, 0};
        ::poll(&p, 1, 20);
        waited += 20;
    }
    if (req.compare(0, 4, "GET ") != 0) return false;   // idle or not HTTP: just close
    size_t sp = req.find(' ', 4);
    std::string target = req.substr(4, sp == std::string::npos ? std::string::npos : sp - 4);
    if ((target == "/" || target.compare(0, 2, "/?") == 0) && !landing_.empty()) {
        // Typed into a browser: continue to the sign-in page.
        respond(c, 302,
                "<!DOCTYPE html><meta charset=\"utf-8\"><a href=\"" + landing_ + "\">Continue to Waveline sign-in</a>",
                landing_);
        return true;
    }
    if (!acceptedTarget_.empty() && target == acceptedTarget_) {
        respond(c, 200, page(true, ""));   // the browser repeated a request we already took
        return true;
    }
    if (target.compare(0, 3, "/c?") != 0) {
        respond(c, 404, page(false, "This address is only used by the Waveline sign-in page."));
        return true;
    }
    std::string q = target.substr(3), s = param(q, "s"), id = param(q, "id"), code = param(q, "code");
    if (!safeValue(s) || !safeValue(id) || !safeValue(code)) {
        respond(c, 400, page(false, "The sign-in data was incomplete."));
        return true;
    }
    std::string r = "S3DSP1;" + s + ";" + id + ";" + code, err;
    if (!accept(r, err)) {
        respond(c, 400, page(false, err));
        return true;
    }
    respond(c, 200, page(true, ""));
    acceptedTarget_ = target;
    reply = r;
    accepted = true;
    return true;
}

} // namespace auth
