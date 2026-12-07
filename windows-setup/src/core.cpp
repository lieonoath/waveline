// Waveline Setup - core logic: PKCE OAuth, WinHTTP, CNG crypto, LAN handoff, SD card
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include "core.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace setup {

// ---- strings -----------------------------------------------------------------------------
std::wstring widen(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::string base64(const uint8_t* d, size_t n, bool url, bool pad)
{
    const char* t = url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                        : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63];
    }
    if (i < n) {
        uint32_t v = d[i] << 16;
        if (i + 1 < n) v |= d[i + 1] << 8;
        o += t[v >> 18];
        o += t[(v >> 12) & 63];
        if (i + 1 < n) o += t[(v >> 6) & 63];
        else if (pad) o += '=';
        if (pad) o += '=';
    }
    return o;
}

std::string urlEncode(const std::string& s)
{
    static const char* h = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += h[c >> 4]; o += h[c & 15]; }
    }
    return o;
}

std::string jsonEscape(const std::string& s)
{
    std::string o;
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o;
}

// Minimal string-value extractor for flat JSON responses from Spotify.
std::string jsonGetString(const std::string& json, const std::string& key)
{
    std::string pat = "\"" + key + "\"";
    size_t p = json.find(pat);
    while (p != std::string::npos) {
        size_t c = p + pat.size();
        while (c < json.size() && isspace((unsigned char)json[c])) c++;
        if (c < json.size() && json[c] == ':') {
            c++;
            while (c < json.size() && isspace((unsigned char)json[c])) c++;
            if (c < json.size() && json[c] == '"') {
                std::string out;
                for (size_t i = c + 1; i < json.size(); i++) {
                    char ch = json[i];
                    if (ch == '"') return out;
                    if (ch == '\\' && i + 1 < json.size()) {
                        char e = json[++i];
                        if (e == 'n') out += '\n';
                        else if (e == 't') out += '\t';
                        else if (e == 'u' && i + 4 < json.size()) {
                            unsigned cp = (unsigned)strtoul(json.substr(i + 1, 4).c_str(), nullptr, 16);
                            i += 4;
                            if (cp < 0x80) out += (char)cp;
                            else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
                            else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
                        } else out += e;
                    } else {
                        out += ch;
                    }
                }
                return out;
            }
            return "";
        }
        p = json.find(pat, p + 1);
    }
    return "";
}

// ---- crypto ----------------------------------------------------------------------------------
bool randomBytes(uint8_t* out, size_t len)
{
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

bool sha256(const void* data, size_t len, uint8_t out[32])
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) return false;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0)) &&
              BCRYPT_SUCCESS(BCryptHashData(h, (PUCHAR)data, (ULONG)len, 0)) &&
              BCRYPT_SUCCESS(BCryptFinishHash(h, out, 32, 0));
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool aesGcmEncrypt(const uint8_t key[32], const uint8_t nonce[12], const std::string& aad, const std::string& plain,
                   std::string& out)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    bool ok = false;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0))) return false;
    if (BCRYPT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                                         sizeof(BCRYPT_CHAIN_MODE_GCM), 0)) &&
        BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, (PUCHAR)key, 32, 0))) {
        uint8_t tag[16];
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce;
        info.cbNonce = 12;
        info.pbAuthData = (PUCHAR)aad.data();
        info.cbAuthData = (ULONG)aad.size();
        info.pbTag = tag;
        info.cbTag = 16;
        std::string ct(plain.size(), '\0');
        ULONG outLen = 0;
        if (BCRYPT_SUCCESS(BCryptEncrypt(k, (PUCHAR)plain.data(), (ULONG)plain.size(), &info, nullptr, 0,
                                         (PUCHAR)&ct[0], (ULONG)ct.size(), &outLen, 0))) {
            out = ct + std::string((const char*)tag, 16);
            ok = true;
        }
        SecureZeroMemory(&ct[0], ct.size());
        BCryptDestroyKey(k);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

std::string randomUrlSafe(size_t bytes)
{
    std::vector<uint8_t> b(bytes);
    randomBytes(b.data(), b.size());
    return base64(b.data(), b.size(), true, false);
}

std::string pkceChallenge(const std::string& verifier)
{
    uint8_t h[32];
    sha256(verifier.data(), verifier.size(), h);
    return base64(h, 32, true, false);
}

// ---- HTTPS ----------------------------------------------------------------------------------------
HttpResult httpsRequest(const std::wstring& host, const std::wstring& path, const wchar_t* method,
                        const std::string& body, const std::vector<std::wstring>& headers)
{
    HttpResult r;
    HINTERNET s = WinHttpOpen(L"Waveline-Setup/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"Waveline-Setup/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { r.error = "WinHTTP unavailable"; return r; }
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 20000);
    HINTERNET c = WinHttpConnect(s, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET q = c ? WinHttpOpenRequest(c, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (q) {
        std::wstring hdr;
        for (auto& h : headers) hdr += h + L"\r\n";
        BOOL ok = WinHttpSendRequest(q, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), (DWORD)-1L,
                                     (LPVOID)(body.empty() ? nullptr : body.data()), (DWORD)body.size(),
                                     (DWORD)body.size(), 0) &&
                  WinHttpReceiveResponse(q, nullptr);
        if (ok) {
            DWORD code = 0, sz = sizeof code;
            WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &code, &sz, WINHTTP_NO_HEADER_INDEX);
            r.status = (int)code;
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(q, &avail) && avail > 0) {
                std::string buf(avail, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(q, &buf[0], avail, &read) || read == 0) break;
                r.body.append(buf.data(), read);
                if (r.body.size() > (4u << 20)) break;
            }
        } else {
            r.error = "Couldn't reach " + narrow(host) + " (error " + std::to_string(GetLastError()) + ")";
        }
    } else {
        r.error = "Couldn't open a connection to " + narrow(host);
    }
    if (q) WinHttpCloseHandle(q);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return r;
}

// ---- OAuth PKCE -------------------------------------------------------------------------------------
namespace {

struct WsaInit {
    WsaInit() { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); }
    ~WsaInit() { WSACleanup(); }
};

std::string queryParam(const std::string& target, const std::string& key)
{
    size_t q = target.find('?');
    if (q == std::string::npos) return "";
    std::string qs = target.substr(q + 1);
    size_t pos = 0;
    while (pos <= qs.size()) {
        size_t amp = qs.find('&', pos);
        std::string kv = qs.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        size_t eq = kv.find('=');
        if (eq != std::string::npos && kv.substr(0, eq) == key) {
            std::string v = kv.substr(eq + 1), out;
            for (size_t i = 0; i < v.size(); i++) {
                if (v[i] == '%' && i + 2 < v.size()) { out += (char)strtol(v.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
                else if (v[i] == '+') out += ' ';
                else out += v[i];
            }
            return out;
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return "";
}

void sendPage(SOCKET c, int code, const std::string& title, const std::string& msg, bool ok)
{
    std::string html =
        "<!doctype html><html><head><meta charset=utf-8><title>Waveline Setup</title><style>"
        "body{margin:0;height:100vh;display:flex;align-items:center;justify-content:center;"
        "background:linear-gradient(160deg,#1c1530,#0b0b11);font-family:Segoe UI,system-ui,sans-serif;color:#f4f4fa}"
        ".c{max-width:460px;padding:40px;border-radius:20px;background:#1a1a26;box-shadow:0 20px 60px #0008;text-align:center}"
        "h1{font-size:26px;margin:0 0 12px}p{color:#aab;line-height:1.5}.b{width:64px;height:64px;border-radius:50%;margin:0 auto 18px;"
        "background:" + std::string(ok ? "linear-gradient(135deg,#ff5c7a,#7c5cff)" : "#ff5656") +
        ";display:flex;align-items:center;justify-content:center;font-size:32px}</style></head><body><div class=c>"
        "<div class=b>" + std::string(ok ? "&#10003;" : "!") + "</div><h1>" + title + "</h1><p>" + msg +
        "</p></div></body></html>";
    std::string resp = "HTTP/1.1 " + std::to_string(code) + (code == 200 ? " OK" : " Bad Request") +
                       "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'"
                       "\r\nConnection: close\r\nContent-Length: " + std::to_string(html.size()) + "\r\n\r\n" + html;
    send(c, resp.data(), (int)resp.size(), 0);
}

} // namespace

bool authorize(const std::string& clientIdIn, std::function<void(const std::wstring&)> status,
               std::atomic<bool>& cancel, Account& out, std::wstring& err)
{
    std::string clientId = clientIdIn;
    clientId.erase(std::remove_if(clientId.begin(), clientId.end(), [](char c) { return isspace((unsigned char)c); }),
                   clientId.end());
    if (clientId.size() != 32 || !std::all_of(clientId.begin(), clientId.end(), [](char c) { return isxdigit((unsigned char)c); })) {
        err = L"That doesn't look like a Spotify Client ID. It is 32 letters and numbers, shown on your app's page in the "
              L"Spotify Developer Dashboard.";
        return false;
    }
    WsaInit wsa;
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8888);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    BOOL excl = TRUE;
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
    if (ls == INVALID_SOCKET || bind(ls, (sockaddr*)&addr, sizeof addr) != 0 || listen(ls, 4) != 0) {
        err = L"Port 8888 on this PC is busy, so Spotify can't send the login back. Close other programs using it "
              L"(or another copy of this setup app) and try again.";
        if (ls != INVALID_SOCKET) closesocket(ls);
        return false;
    }

    std::string verifier = randomUrlSafe(64);
    std::string state = randomUrlSafe(16);
    std::string url = "https://accounts.spotify.com/authorize?response_type=code&client_id=" + clientId +
                      "&scope=" + urlEncode(kScopes) + "&redirect_uri=" + urlEncode(kRedirectUri) +
                      "&code_challenge_method=S256&code_challenge=" + pkceChallenge(verifier) + "&state=" + state +
                      "&show_dialog=true";
    status(L"Opening Spotify in your browser…");
    if ((INT_PTR)ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
        err = L"Couldn't open your web browser.";
        closesocket(ls);
        return false;
    }
    status(L"Waiting for you to approve Waveline in the browser…");

    std::string code;
    time_t deadline = time(nullptr) + 300;
    while (!cancel.load() && time(nullptr) < deadline && code.empty()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET c = accept(ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        DWORD to = 5000;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
        char buf[8192];
        int n = recv(c, buf, sizeof buf - 1, 0);
        std::string req = n > 0 ? std::string(buf, n) : "";
        size_t sp1 = req.find(' '), sp2 = req.find(' ', sp1 + 1);
        std::string target = (sp1 != std::string::npos && sp2 != std::string::npos) ? req.substr(sp1 + 1, sp2 - sp1 - 1) : "";
        if (target.rfind("/callback", 0) != 0) {
            std::string nf = "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
            send(c, nf.data(), (int)nf.size(), 0);
            closesocket(c);
            continue;
        }
        std::string e = queryParam(target, "error");
        if (!e.empty()) {
            sendPage(c, 400, "Not connected", "Spotify reported: " + e + ". Return to Waveline Setup to try again.", false);
            closesocket(c);
            err = e == "access_denied" ? L"You declined the request in the browser." : L"Spotify returned an error: " + widen(e);
            closesocket(ls);
            return false;
        }
        if (queryParam(target, "state") != state) {
            sendPage(c, 400, "Security check failed", "The response didn't match this login attempt. Please try again.", false);
            closesocket(c);
            continue;
        }
        code = queryParam(target, "code");
        sendPage(c, 200, "Spotify connected!", "You can close this tab and return to Waveline Setup.", true);
        closesocket(c);
    }
    closesocket(ls);
    if (code.empty()) {
        err = cancel.load() ? L"Cancelled." : L"Timed out waiting for the browser login.";
        return false;
    }

    status(L"Finishing sign-in…");
    std::string body = "grant_type=authorization_code&code=" + urlEncode(code) + "&redirect_uri=" +
                       urlEncode(kRedirectUri) + "&client_id=" + clientId + "&code_verifier=" + verifier;
    HttpResult tr = httpsRequest(L"accounts.spotify.com", L"/api/token", L"POST", body,
                                 {L"Content-Type: application/x-www-form-urlencoded"});
    SecureZeroMemory(&body[0], body.size());
    if (!tr.error.empty()) { err = widen(tr.error); return false; }
    std::string access = jsonGetString(tr.body, "access_token");
    std::string refresh = jsonGetString(tr.body, "refresh_token");
    if (tr.status != 200 || access.empty() || refresh.empty()) {
        std::string desc = jsonGetString(tr.body, "error_description");
        err = L"Spotify rejected the login: " + widen(desc.empty() ? jsonGetString(tr.body, "error") : desc) +
              L"\nCheck that the redirect URI in your Spotify app is exactly http://127.0.0.1:8888/callback";
        return false;
    }

    status(L"Checking your account…");
    HttpResult me = httpsRequest(L"api.spotify.com", L"/v1/me", L"GET", "", {L"Authorization: Bearer " + widen(access)});
    SecureZeroMemory(&access[0], access.size());
    if (me.status == 403) {
        err = L"Spotify refused access for this account. In the Developer Dashboard, open your app → User Management "
              L"and add the email of the Spotify account you're signing in with. Development-mode apps also need the "
              L"app owner to have Spotify Premium.";
        return false;
    }
    if (me.status != 200) {
        err = L"Couldn't verify the account (HTTP " + std::to_wstring(me.status) + L"). " + widen(me.error);
        return false;
    }
    out.clientId = clientId;
    out.refreshToken = refresh;
    out.userId = jsonGetString(me.body, "id");
    out.displayName = jsonGetString(me.body, "display_name");
    if (out.displayName.empty()) out.displayName = out.userId;
    SecureZeroMemory(&refresh[0], refresh.size());
    return true;
}

// ---- config + handoff ------------------------------------------------------------------------------
std::string configJson(const Account& a)
{
    char when[32];
    time_t now = time(nullptr);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", gmtime(&now));
    return "{\n  \"_note\": \"Waveline login. Keep private. Waveline imports this file, stores it encrypted for this "
           "console and deletes it.\",\n"
           "  \"version\": 1,\n"
           "  \"client_id\": \"" + jsonEscape(a.clientId) + "\",\n"
           "  \"refresh_token\": \"" + jsonEscape(a.refreshToken) + "\",\n"
           "  \"display_name\": \"" + jsonEscape(a.displayName) + "\",\n"
           "  \"created\": \"" + when + "\"\n}\n";
}

std::vector<std::string> lanAddresses()
{
    std::vector<std::pair<int, std::string>> cands;
    ULONG size = 32 * 1024;
    std::vector<uint8_t> buf(size);
    auto* aa = (IP_ADAPTER_ADDRESSES*)buf.data();
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa, &size) ==
        ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        aa = (IP_ADAPTER_ADDRESSES*)buf.data();
        if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa, &size) != NO_ERROR)
            aa = nullptr;
    }
    for (auto* a = aa; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::wstring desc = a->Description ? a->Description : L"";
        bool virt = desc.find(L"Virtual") != std::wstring::npos || desc.find(L"VMware") != std::wstring::npos ||
                    desc.find(L"Hyper-V") != std::wstring::npos || desc.find(L"VirtualBox") != std::wstring::npos ||
                    desc.find(L"TAP") != std::wstring::npos || desc.find(L"WSL") != std::wstring::npos;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            auto* sin = (sockaddr_in*)u->Address.lpSockaddr;
            char ip[32];
            inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
            std::string s = ip;
            if (s.rfind("127.", 0) == 0 || s.rfind("169.254.", 0) == 0) continue;
            int score = 0;
            if (a->FirstGatewayAddress) score += 10;
            if (a->IfType == IF_TYPE_IEEE80211) score += 3;
            if (s.rfind("192.168.", 0) == 0 || s.rfind("10.", 0) == 0 || s.rfind("172.", 0) == 0) score += 2;
            if (virt) score -= 20;
            cands.push_back({-score, s});
        }
    }
    std::sort(cands.begin(), cands.end());
    std::vector<std::string> out;
    for (auto& c : cands) out.push_back(c.second);
    return out;
}

bool HandoffServer::start(const Account& a, const std::string& ip, HandoffInfo& info, std::wstring& err)
{
    stop();
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    uint8_t key[32], nonce[12], sidb[16];
    if (!randomBytes(key, 32) || !randomBytes(nonce, 12) || !randomBytes(sidb, 16)) { err = L"Random generator failed."; return false; }
    sid_ = base64(sidb, 16, true, false);
    std::string plain = "{\"client_id\":\"" + jsonEscape(a.clientId) + "\",\"refresh_token\":\"" +
                        jsonEscape(a.refreshToken) + "\",\"display_name\":\"" + jsonEscape(a.displayName) + "\"}";
    std::string ct;
    bool ok = aesGcmEncrypt(key, nonce, "S3DS-handoff-v1|" + sid_, plain, ct);
    SecureZeroMemory(&plain[0], plain.size());
    if (!ok) { err = L"Encryption failed."; return false; }
    body_ = "{\"v\":1,\"nonce\":\"" + base64(nonce, 12, false, true) + "\",\"data\":\"" +
            base64((const uint8_t*)ct.data(), ct.size(), false, true) + "\"}";

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);
    int port = 0;
    for (int p = 47830; p < 47850; p++) {
        addr.sin_port = htons((u_short)p);
        if (bind(s, (sockaddr*)&addr, sizeof addr) == 0) { port = p; break; }
    }
    if (!port || listen(s, 4) != 0) {
        closesocket(s);
        err = L"Couldn't open a network port for the 3DS to connect to.";
        return false;
    }
    sock_ = (uintptr_t)s;
    expiresAt_ = (int64_t)time(nullptr) + 600;
    delivered_ = false;
    running_ = true;
    info.ip = ip;
    info.port = port;
    info.expiresAt = expiresAt_;
    info.qrText = "S3DS1;" + ip + ":" + std::to_string(port) + ";" + sid_ + ";" + base64(key, 32, true, false);
    SecureZeroMemory(key, sizeof key);
    thread_ = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { ((HandoffServer*)p)->loop(); return 0; }, this, 0, nullptr);
    return true;
}

void HandoffServer::loop()
{
    SOCKET ls = (SOCKET)sock_;
    while (running_) {
        if ((int64_t)time(nullptr) > expiresAt_) break;
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sockaddr_in peer{};
        int plen = sizeof peer;
        SOCKET c = accept(ls, (sockaddr*)&peer, &plen);
        if (c == INVALID_SOCKET) continue;
        DWORD to = 4000;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
        char buf[2048];
        int n = recv(c, buf, sizeof buf - 1, 0);
        std::string req = n > 0 ? std::string(buf, n) : "";
        std::string want = "GET /handoff/" + sid_ + " ";
        std::string resp;
        if (req.rfind(want, 0) == 0 && !delivered_) {
            resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n"
                   "Content-Length: " + std::to_string(body_.size()) + "\r\n\r\n" + body_;
            delivered_ = true;
            char ip[32];
            inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
            peer_ = ip;
        } else if (req.rfind("GET /handoff/", 0) == 0) {
            resp = "HTTP/1.1 410 Gone\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        } else {
            resp = "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        }
        send(c, resp.data(), (int)resp.size(), 0);
        shutdown(c, SD_SEND);
        closesocket(c);
        if (delivered_) {
            SecureZeroMemory(&body_[0], body_.size());
            break;   // one-time use
        }
    }
    running_ = false;
    closesocket(ls);
    sock_ = ~(uintptr_t)0;
}

void HandoffServer::stop()
{
    running_ = false;
    if (thread_) {
        WaitForSingleObject((HANDLE)thread_, 2000);
        CloseHandle((HANDLE)thread_);
        thread_ = nullptr;
    }
    if (!body_.empty()) SecureZeroMemory(&body_[0], body_.size());
    body_.clear();
}

// ---- SD card ---------------------------------------------------------------------------------------
std::vector<std::wstring> removableDrives()
{
    std::vector<std::wstring> with3ds, other;
    DWORD mask = GetLogicalDrives();
    for (int i = 2; i < 26; i++) {   // skip A: and B:
        if (!(mask & (1u << i))) continue;
        std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        if (GetDriveTypeW(root.c_str()) != DRIVE_REMOVABLE) continue;
        DWORD attr = GetFileAttributesW((root + L"Nintendo 3DS").c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) with3ds.push_back(root);
        else other.push_back(root);
    }
    with3ds.insert(with3ds.end(), other.begin(), other.end());
    return with3ds;
}

bool writeConfigTo(const std::wstring& rootIn, const std::string& json, std::wstring& written, std::wstring& err)
{
    std::wstring root = rootIn;
    if (!root.empty() && root.back() != L'\\') root += L'\\';
    CreateDirectoryW((root + L"3ds").c_str(), nullptr);
    CreateDirectoryW((root + L"3ds\\Waveline").c_str(), nullptr);
    written = root + L"3ds\\Waveline\\config.json";
    HANDLE f = CreateFileW(written.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        err = L"Couldn't write to " + written + L". Is the SD card write-protected?";
        return false;
    }
    DWORD w = 0;
    BOOL ok = WriteFile(f, json.data(), (DWORD)json.size(), &w, nullptr) && w == json.size();
    FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok) err = L"Writing the file failed.";
    return ok;
}

} // namespace setup
