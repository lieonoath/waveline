// Waveline - HTTPS client (libcurl + mbedTLS)
//
// The 3DS system SSL service only negotiates up to TLS 1.1, which Spotify and
// LRCLIB refuse, so all HTTPS goes through the libcurl/mbedTLS portlibs with a
// bundled root store. Each worker thread owns one CURL easy handle so
// keep-alive connections (and their expensive TLS handshakes) are reused.
#include "networking/http.h"
#include "core/paths.h"

#include <curl/curl.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace net {

namespace {

std::atomic<bool> g_abort{false};

int progressCb(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return g_abort.load() ? 1 : 0;
}

struct Sink {
    std::string* body;
    size_t max;
    bool overflow = false;
};

size_t writeCb(char* ptr, size_t size, size_t nmemb, void* ud)
{
    Sink* s = (Sink*)ud;
    size_t n = size * nmemb;
    if (s->body->size() + n > s->max) { s->overflow = true; return 0; }
    s->body->append(ptr, n);
    return n;
}

struct HeaderSink {
    HttpResponse* resp;
};

size_t headerCb(char* buf, size_t size, size_t nitems, void* ud)
{
    HeaderSink* hs = (HeaderSink*)ud;
    size_t n = size * nitems;
    std::string line(buf, n);
    auto colon = line.find(':');
    if (colon != std::string::npos) {
        std::string name = line.substr(0, colon);
        for (auto& c : name) c = (char)tolower((unsigned char)c);
        std::string value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == ' ')) value.erase(0, 1);
        while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) value.pop_back();
        if (name == "retry-after") hs->resp->retryAfterSec = atoi(value.c_str());
        else if (name == "content-type") hs->resp->contentType = value;
    }
    return n;
}

NetError classify(CURLcode c)
{
    switch (c) {
    case CURLE_OK: return NetError::None;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
        return NetError::NoConnection;
    case CURLE_OPERATION_TIMEDOUT: return NetError::Timeout;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_CERTPROBLEM:
        return NetError::Tls;
    case CURLE_WRITE_ERROR: return NetError::TooLarge;
    default: return NetError::Other;
    }
}

} // namespace

void abortAll() { g_abort = true; }

bool httpGlobalInit() { return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; }
void httpGlobalExit() { curl_global_cleanup(); }

HttpClient::HttpClient() { curl_ = curl_easy_init(); }

HttpClient::~HttpClient()
{
    if (curl_) curl_easy_cleanup((CURL*)curl_);
}

HttpResponse HttpClient::perform(const HttpRequest& req)
{
    HttpResponse resp;
    CURL* c = (CURL*)curl_;
    if (!c || g_abort.load()) {
        resp.error = NetError::Other;
        resp.errorText = "HTTP client unavailable";
        return resp;
    }
    curl_easy_reset(c);

    Sink sink{&resp.body, req.maxBytes};
    HeaderSink hs{&resp};
    curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, headerCb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &hs);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Waveline/1.0 (Nintendo 3DS; +https://github.com/)");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");  // gzip/deflate via zlib
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)req.timeoutMs);
    curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progressCb);
#ifdef __3DS__
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 64L * 1024);
#endif
    if (const char* ca = paths::caBundle()) curl_easy_setopt(c, CURLOPT_CAINFO, ca);

    if (req.method == "GET") {
        curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
    } else if (req.method == "POST") {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)req.body.size());
    } else {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, req.method.c_str());
        if (!req.body.empty() || req.hasBody) {
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
            curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)req.body.size());
        }
    }

    struct curl_slist* hdrs = nullptr;
    for (const auto& h : req.headers) hdrs = curl_slist_append(hdrs, h.c_str());
    // Spotify rejects body-less PUT/POST without a Content-Length.
    if (req.method != "GET" && req.body.empty()) hdrs = curl_slist_append(hdrs, "Content-Length: 0");
    hdrs = curl_slist_append(hdrs, "Expect:");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);

    CURLcode rc = curl_easy_perform(c);
    curl_slist_free_all(hdrs);
    // Never keep auth headers around in the handle (reset also clears them).
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, nullptr);

    if (rc != CURLE_OK) {
        resp.error = sink.overflow ? NetError::TooLarge : classify(rc);
        resp.errorText = curl_easy_strerror(rc);
        resp.status = 0;
        return resp;
    }
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    resp.status = (int)code;
    return resp;
}

namespace {
thread_local HttpClient* t_client = nullptr;
}

HttpClient& threadClient()
{
    if (!t_client) t_client = new HttpClient();
    return *t_client;
}

void releaseThreadClient()
{
    delete t_client;
    t_client = nullptr;
}

const char* netErrorText(NetError e)
{
    switch (e) {
    case NetError::None: return "OK";
    case NetError::NoConnection: return "Can't reach the internet. Check Wi-Fi.";
    case NetError::Timeout: return "The connection timed out.";
    case NetError::Tls: return "Secure connection failed (check the console clock).";
    case NetError::TooLarge: return "Response was too large.";
    default: return "Network error.";
    }
}

} // namespace net
