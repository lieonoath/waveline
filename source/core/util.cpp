// Waveline - shared utilities
#include "core/util.h"

#include <json-c/json.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __3DS__
#include <3ds.h>
#else
#include <chrono>
#include <thread>
#endif

namespace util {

// ---- time -------------------------------------------------------------------
uint64_t nowMs()
{
#ifdef __3DS__
    return osGetTime();  // ms since 1900, monotonic enough for our deltas
#else
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

int64_t unixTime() { return (int64_t)time(nullptr); }

void sleepMs(int ms)
{
#ifdef __3DS__
    svcSleepThread((s64)ms * 1000000LL);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
}

// ---- strings ------------------------------------------------------------------
std::string urlEncode(const std::string& s)
{
    static const char* hexd = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hexd[c >> 4];
            out += hexd[c & 15];
        }
    }
    return out;
}

std::string formatDuration(int ms)
{
    if (ms < 0) ms = 0;
    int s = ms / 1000;
    int h = s / 3600, m = (s / 60) % 60, sec = s % 60;
    char buf[32];
    if (h > 0) snprintf(buf, sizeof buf, "%d:%02d:%02d", h, m, sec);
    else snprintf(buf, sizeof buf, "%d:%02d", m, sec);
    return buf;
}

std::string toLower(const std::string& s)
{
    std::string o = s;
    for (auto& c : o)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return o;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

bool startsWith(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && memcmp(s.data(), p.data(), p.size()) == 0;
}

bool containsCI(const std::string& hay, const std::string& needle)
{
    if (needle.empty()) return true;
    return toLower(hay).find(toLower(needle)) != std::string::npos;
}

std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(sep, start);
        if (p == std::string::npos) { out.push_back(s.substr(start)); break; }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

std::string joinNames(const std::vector<std::string>& v, const char* sep)
{
    std::string o;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) o += sep;
        o += v[i];
    }
    return o;
}

std::string printf(const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < (int)sizeof buf) return std::string(buf, n > 0 ? n : 0);
    std::string big((size_t)n + 1, '\0');
    va_start(ap, fmt);
    vsnprintf(&big[0], big.size(), fmt, ap);
    va_end(ap);
    big.resize((size_t)n);
    return big;
}

size_t utf8Next(const std::string& s, size_t i)
{
    if (i >= s.size()) return s.size();
    i++;
    while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
    return i;
}

size_t utf8Prev(const std::string& s, size_t i)
{
    if (i == 0) return 0;
    i--;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

// ---- encoding -----------------------------------------------------------------
std::string base64Encode(const uint8_t* d, size_t len, bool urlSafe, bool pad)
{
    const char* tbl = urlSafe ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                              : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < len) {
        uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];  out += tbl[v & 63];
        i += 3;
    }
    if (i < len) {
        uint32_t v = d[i] << 16;
        if (i + 1 < len) v |= d[i + 1] << 8;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        if (i + 1 < len) out += tbl[(v >> 6) & 63];
        else if (pad) out += '=';
        if (pad) out += '=';
    }
    return out;
}

bool base64Decode(const std::string& in, std::vector<uint8_t>& out)
{
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        else return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)((acc >> bits) & 0xFF));
        }
    }
    return true;
}

std::string hex(const uint8_t* d, size_t len)
{
    static const char* h = "0123456789abcdef";
    std::string o;
    o.reserve(len * 2);
    for (size_t i = 0; i < len; i++) { o += h[d[i] >> 4]; o += h[d[i] & 15]; }
    return o;
}

uint64_t fnv1a64(const std::string& s)
{
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

// ---- files --------------------------------------------------------------------
bool readFile(const std::string& path, std::string& out, size_t maxBytes)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        out.append(buf, n);
        if (out.size() > maxBytes) { fclose(f); out.clear(); return false; }
    }
    fclose(f);
    return true;
}

bool writeFileAtomic(const std::string& path, const void* data, size_t len)
{
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    remove(path.c_str());  // FAT rename does not overwrite
    if (rename(tmp.c_str(), path.c_str()) != 0) { remove(tmp.c_str()); return false; }
    return true;
}

bool writeFileAtomic(const std::string& path, const std::string& data)
{
    return writeFileAtomic(path, data.data(), data.size());
}

bool fileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool removeFile(const std::string& path) { return remove(path.c_str()) == 0; }

bool mkdirs(const std::string& path)
{
    for (size_t i = 1; i < path.size(); i++) {
        if (path[i] != '/') continue;
        std::string prefix = path.substr(0, i);
        if (prefix.empty() || prefix.back() == ':') continue;  // "sdmc:" root
        mkdir(prefix.c_str(), 0777);
    }
    mkdir(path.c_str(), 0777);
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

long fileSize(const std::string& path)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return -1;
    return (long)st.st_size;
}

// ---- json ---------------------------------------------------------------------
json_object* jget(json_object* o, const char* key)
{
    if (!o || !json_object_is_type(o, json_type_object)) return nullptr;
    json_object* v = nullptr;
    if (!json_object_object_get_ex(o, key, &v)) return nullptr;
    if (!v || json_object_is_type(v, json_type_null)) return nullptr;
    return v;
}

json_object* jpath(json_object* o, const char* dotted)
{
    std::string key;
    for (const char* p = dotted;; p++) {
        if (*p == '.' || *p == '\0') {
            o = jget(o, key.c_str());
            if (!o) return nullptr;
            key.clear();
            if (*p == '\0') break;
        } else {
            key += *p;
        }
    }
    return o;
}

std::string jstr(json_object* o, const char* key, const char* def)
{
    json_object* v = jget(o, key);
    if (!v || !json_object_is_type(v, json_type_string)) return def;
    return std::string(json_object_get_string(v), (size_t)json_object_get_string_len(v));
}

int64_t jint(json_object* o, const char* key, int64_t def)
{
    json_object* v = jget(o, key);
    if (!v) return def;
    if (json_object_is_type(v, json_type_int) || json_object_is_type(v, json_type_double))
        return json_object_get_int64(v);
    return def;
}

bool jbool(json_object* o, const char* key, bool def)
{
    json_object* v = jget(o, key);
    if (!v || !json_object_is_type(v, json_type_boolean)) return def;
    return json_object_get_boolean(v) != 0;
}

double jdouble(json_object* o, const char* key, double def)
{
    json_object* v = jget(o, key);
    if (!v) return def;
    if (json_object_is_type(v, json_type_int) || json_object_is_type(v, json_type_double))
        return json_object_get_double(v);
    return def;
}

size_t jlen(json_object* arr)
{
    if (!arr || !json_object_is_type(arr, json_type_array)) return 0;
    return json_object_array_length(arr);
}

json_object* jat(json_object* arr, size_t i)
{
    if (i >= jlen(arr)) return nullptr;
    json_object* v = json_object_array_get_idx(arr, i);
    if (v && json_object_is_type(v, json_type_null)) return nullptr;
    return v;
}

json_object* jparse(const std::string& text)
{
    if (text.empty()) return nullptr;
    json_tokener* tok = json_tokener_new_ex(64);
    if (!tok) return nullptr;
    json_object* o = json_tokener_parse_ex(tok, text.data(), (int)text.size());
    if (json_tokener_get_error(tok) != json_tokener_success) {
        if (o) json_object_put(o);
        o = nullptr;
    }
    json_tokener_free(tok);
    return o;
}

Json::~Json() { if (o_) json_object_put(o_); }

Json& Json::operator=(Json&& other) noexcept
{
    if (this != &other) {
        reset(other.o_);
        other.o_ = nullptr;
    }
    return *this;
}

void Json::reset(json_object* o)
{
    if (o_) json_object_put(o_);
    o_ = o;
}

} // namespace util
