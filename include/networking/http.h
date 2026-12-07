// Waveline - HTTPS client (libcurl + mbedTLS, one instance per worker thread)
#pragma once

#include <string>
#include <vector>

namespace net {

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::vector<std::string> headers;   // "Name: value"
    std::string body;
    int  timeoutMs = 15000;
    bool hasBody = false;               // send body even if empty (PUT with no content)
    size_t maxBytes = 4u << 20;         // response size guard
};

enum class NetError {
    None,
    NoConnection,   // DNS / connect failure (Wi-Fi down, no route)
    Timeout,
    Tls,            // handshake / certificate failure
    TooLarge,
    Other,
};

struct HttpResponse {
    int status = 0;                 // HTTP status, 0 when the transfer failed
    std::string body;
    std::string contentType;
    int retryAfterSec = -1;         // parsed Retry-After header, -1 if absent
    NetError error = NetError::None;
    std::string errorText;          // curl's description (never contains tokens)
    bool ok() const { return error == NetError::None && status >= 200 && status < 300; }
};

class HttpClient {
public:
    HttpClient();
    ~HttpClient();
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    HttpResponse perform(const HttpRequest& req);

private:
    void* curl_ = nullptr;
};

// Abort every in-flight transfer (used on exit so workers join quickly).
void abortAll();

// Global init/teardown of libcurl (call once from the main thread).
bool httpGlobalInit();
void httpGlobalExit();

// Client bound to the calling worker thread (created lazily).
HttpClient& threadClient();
void releaseThreadClient();

const char* netErrorText(NetError e);

} // namespace net
