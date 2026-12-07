// Waveline - shared utilities (portable: builds for 3DS and for host tests)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct json_object;

namespace util {

// ---- time -------------------------------------------------------------------
uint64_t nowMs();          // monotonic milliseconds
int64_t  unixTime();       // wall clock seconds since epoch
void     sleepMs(int ms);

// ---- strings ------------------------------------------------------------------
std::string urlEncode(const std::string& s);
std::string formatDuration(int ms);              // "3:07" / "1:02:33"
std::string toLower(const std::string& s);
std::string trim(const std::string& s);
bool        startsWith(const std::string& s, const std::string& p);
bool        containsCI(const std::string& hay, const std::string& needle);
std::vector<std::string> split(const std::string& s, char sep);
std::string joinNames(const std::vector<std::string>& v, const char* sep = ", ");
std::string printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// UTF-8 helpers
size_t utf8Next(const std::string& s, size_t i);   // index of next code point
size_t utf8Prev(const std::string& s, size_t i);   // index of previous code point

// ---- encoding -----------------------------------------------------------------
std::string base64Encode(const uint8_t* data, size_t len, bool urlSafe = false, bool pad = true);
bool        base64Decode(const std::string& in, std::vector<uint8_t>& out);  // accepts url-safe too
std::string hex(const uint8_t* data, size_t len);
uint64_t    fnv1a64(const std::string& s);

// ---- files --------------------------------------------------------------------
bool readFile(const std::string& path, std::string& out, size_t maxBytes = 8u << 20);
bool writeFileAtomic(const std::string& path, const void* data, size_t len);
bool writeFileAtomic(const std::string& path, const std::string& data);
bool fileExists(const std::string& path);
bool removeFile(const std::string& path);
bool mkdirs(const std::string& path);
long fileSize(const std::string& path);

// ---- json (json-c) ------------------------------------------------------------
json_object* jget(json_object* o, const char* key);          // nullptr if missing / null
json_object* jpath(json_object* o, const char* dotted);       // "a.b.c"
std::string  jstr(json_object* o, const char* key, const char* def = "");
int64_t      jint(json_object* o, const char* key, int64_t def = 0);
bool         jbool(json_object* o, const char* key, bool def = false);
double       jdouble(json_object* o, const char* key, double def = 0.0);
size_t       jlen(json_object* arr);                          // 0 if not an array
json_object* jat(json_object* arr, size_t i);
json_object* jparse(const std::string& text);                 // nullptr on error; caller json_object_put()

// RAII holder for json_object*
class Json {
public:
    Json() = default;
    explicit Json(json_object* o) : o_(o) {}
    ~Json();
    Json(const Json&) = delete;
    Json& operator=(const Json&) = delete;
    Json(Json&& other) noexcept : o_(other.o_) { other.o_ = nullptr; }
    Json& operator=(Json&& other) noexcept;
    json_object* get() const { return o_; }
    explicit operator bool() const { return o_ != nullptr; }
    void reset(json_object* o = nullptr);
private:
    json_object* o_ = nullptr;
};

} // namespace util
