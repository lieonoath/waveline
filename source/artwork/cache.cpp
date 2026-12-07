// Waveline - album artwork cache
#include "artwork/cache.h"

#include "core/paths.h"
#include "core/util.h"
#include "networking/http.h"
#include "networking/network.h"

#include <turbojpeg.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <dirent.h>
#include <list>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace art {

namespace {

const char kMagic[4] = {'S', '3', 'A', 'R'};
const long kDiskCap = 48L << 20;              // 48 MB on the SD card
const int kMaxLarge = 6, kMaxMedium = 40, kMaxSmall = 120;
const uint32_t kStaleFrames = 90;             // skip downloads nobody looked at for 1.5 s

enum class State { Pending, Ready, Failed };

struct Entry {
    State state = State::Pending;
    Image image;
    uint32_t lastUsed = 0;
    uint32_t failedAt = 0;
};

std::unordered_map<std::string, Entry*> g_entries;
std::atomic<uint32_t> g_frame{0};

// Shared with the art worker: frame on which each pending key was last requested.
std::mutex g_wantMtx;
std::unordered_map<std::string, uint32_t> g_want;

std::atomic<long> g_diskUsage{-1};
std::mutex g_indexMtx;
std::set<std::string> g_touched;   // names already appended to index this session

std::string keyFor(const std::string& url, Size s) { return std::to_string((int)s) + "|" + url; }

std::string fileFor(const std::string& key)
{
    return paths::artDir() + "/" + util::printf("%016llx", (unsigned long long)util::fnv1a64(key)) + ".bin";
}

void touchIndex(const std::string& file)
{
    std::lock_guard<std::mutex> lk(g_indexMtx);
    std::string name = file.substr(file.rfind('/') + 1);
    if (!g_touched.insert(name).second) return;
    FILE* f = fopen((paths::artDir() + "/index.txt").c_str(), "a");
    if (f) { fprintf(f, "%s\n", name.c_str()); fclose(f); }
}

inline uint32_t tileOffset(int x, int y, int w)
{
    return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) +
           ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3));
}

// Area-average resample of a centre-cropped square region to px x px.
void resampleSquare(const uint8_t* rgb, int w, int h, int px, std::vector<uint8_t>& out)
{
    int side = w < h ? w : h;
    int ox = (w - side) / 2, oy = (h - side) / 2;
    out.assign((size_t)px * px * 3, 0);
    for (int y = 0; y < px; y++) {
        int sy0 = oy + y * side / px, sy1 = oy + (y + 1) * side / px;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < px; x++) {
            int sx0 = ox + x * side / px, sx1 = ox + (x + 1) * side / px;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int sy = sy0; sy < sy1 && sy < h; sy++) {
                const uint8_t* row = rgb + ((size_t)sy * w + sx0) * 3;
                for (int sx = sx0; sx < sx1 && sx < w; sx++, row += 3) {
                    r += row[0]; g += row[1]; b += row[2]; n++;
                }
            }
            if (!n) n = 1;
            uint8_t* d = &out[((size_t)y * px + x) * 3];
            d[0] = (uint8_t)(r / n); d[1] = (uint8_t)(g / n); d[2] = (uint8_t)(b / n);
        }
    }
}

// A pleasant accent from the artwork: average colour, saturation pushed up and
// lightness clamped so text on top of it stays readable.
uint32_t accentFrom(const std::vector<uint8_t>& rgb, int px)
{
    uint64_t r = 0, g = 0, b = 0, wsum = 0;
    for (int i = 0; i < px * px; i++) {
        int R = rgb[i * 3], G = rgb[i * 3 + 1], B = rgb[i * 3 + 2];
        int mx = R > G ? (R > B ? R : B) : (G > B ? G : B);
        int mn = R < G ? (R < B ? R : B) : (G < B ? G : B);
        uint32_t wgt = 1 + (uint32_t)(mx - mn);   // favour colourful pixels
        r += R * wgt; g += G * wgt; b += B * wgt; wsum += wgt;
    }
    float R = r / (float)wsum, G = g / (float)wsum, B = b / (float)wsum;
    float mean = (R + G + B) / 3.f;
    R = mean + (R - mean) * 1.5f; G = mean + (G - mean) * 1.5f; B = mean + (B - mean) * 1.5f;
    float mx = R > G ? (R > B ? R : B) : (G > B ? G : B);
    float scale = mx > 1 ? 200.f / mx : 1.f;
    if (mx * scale < 90) scale = 90.f / (mx > 1 ? mx : 1);
    auto clamp = [](float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; };
    int cr = clamp(R * scale), cg = clamp(G * scale), cb = clamp(B * scale);
    return (uint32_t)cr | ((uint32_t)cg << 8) | ((uint32_t)cb << 16) | (0xFFu << 24);
}

#ifdef __3DS__
bool makeTexture(Image& im, int px, const std::string& tiles)
{
    if (!C3D_TexInit(&im.tex, (u16)px, (u16)px, GPU_RGB565)) return false;
    memcpy(im.tex.data, tiles.data(), tiles.size() < im.tex.size ? tiles.size() : im.tex.size);
    GSPGPU_FlushDataCache(im.tex.data, im.tex.size);
    C3D_TexSetFilter(&im.tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&im.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    im.sub = Tex3DS_SubTexture{(u16)px, (u16)px, 0.0f, 1.0f, 1.0f, 0.0f};
    im.img.tex = &im.tex;
    im.img.subtex = &im.sub;
    return true;
}

void freeEntry(Entry* e)
{
    if (e->state == State::Ready) C3D_TexDelete(&e->image.tex);
    delete e;
}
#else
bool makeTexture(Image&, int, const std::string&) { return true; }
void freeEntry(Entry* e) { delete e; }
#endif

void evict(Size size, int cap)
{
    std::vector<std::pair<uint32_t, std::string>> ready;
    for (auto& kv : g_entries)
        if (kv.second->state == State::Ready && kv.second->image.px == (int)size)
            ready.push_back({kv.second->lastUsed, kv.first});
    if ((int)ready.size() <= cap) return;
    std::sort(ready.begin(), ready.end());
    uint32_t now = g_frame.load();
    for (size_t i = 0; i + cap < ready.size(); i++) {
        if (now - ready[i].first < 2) break;   // still on screen
        auto it = g_entries.find(ready[i].second);
        freeEntry(it->second);
        g_entries.erase(it);
    }
}

void cleanupDisk()
{
    // Build recency from index.txt (later lines = more recent).
    std::string idx;
    util::readFile(paths::artDir() + "/index.txt", idx, 4u << 20);
    std::unordered_map<std::string, size_t> recency;
    size_t order = 0;
    for (auto& line : util::split(idx, '\n'))
        if (!line.empty()) recency[line] = ++order;

    struct F { std::string name; long size; size_t rank; };
    std::vector<F> files;
    long total = 0;
    DIR* d = opendir(paths::artDir().c_str());
    if (d) {
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            if (n.size() < 5 || n.compare(n.size() - 4, 4, ".bin") != 0) continue;
            long sz = util::fileSize(paths::artDir() + "/" + n);
            if (sz < 0) continue;
            auto it = recency.find(n);
            files.push_back({n, sz, it == recency.end() ? 0 : it->second});
            total += sz;
        }
        closedir(d);
    }
    if (total > kDiskCap) {
        std::sort(files.begin(), files.end(), [](const F& a, const F& b) { return a.rank < b.rank; });
        std::lock_guard<std::mutex> lk(g_indexMtx);
        std::string keep;
        size_t i = 0;
        for (; i < files.size() && total > kDiskCap * 3 / 4; i++) {
            util::removeFile(paths::artDir() + "/" + files[i].name);
            total -= files[i].size;
        }
        for (; i < files.size(); i++) keep += files[i].name + "\n";
        util::writeFileAtomic(paths::artDir() + "/index.txt", keep);
        g_touched.clear();
    } else if (idx.size() > (512u << 10)) {
        // Compact an index that has grown large.
        std::vector<std::pair<size_t, std::string>> v;
        for (auto& kv : recency) v.push_back({kv.second, kv.first});
        std::sort(v.begin(), v.end());
        std::string keep;
        for (auto& p : v) keep += p.second + "\n";
        std::lock_guard<std::mutex> lk(g_indexMtx);
        util::writeFileAtomic(paths::artDir() + "/index.txt", keep);
    }
    g_diskUsage = total;
}

void loadJob(const std::string& key, const std::string& url, int px)
{
    {
        std::lock_guard<std::mutex> lk(g_wantMtx);
        auto it = g_want.find(key);
        if (it == g_want.end() || g_frame.load() - it->second > kStaleFrames) {
            if (it != g_want.end()) g_want.erase(it);
            net::postToMain([key] {
                auto e = g_entries.find(key);
                if (e != g_entries.end() && e->second->state == State::Pending) {
                    freeEntry(e->second);
                    g_entries.erase(e);   // will be re-requested if it scrolls back in
                }
            });
            return;
        }
    }

    std::string file = fileFor(key);
    std::string tiles;
    uint32_t avg = 0;
    bool ok = false;

    std::string raw;
    const size_t want = (size_t)px * px * 2;
    if (util::readFile(file, raw, want + 64) && raw.size() == 12 + want && memcmp(raw.data(), kMagic, 4) == 0 &&
        *(const uint32_t*)(raw.data() + 4) == (uint32_t)px) {
        avg = *(const uint32_t*)(raw.data() + 8);
        tiles = raw.substr(12);
        ok = true;
        touchIndex(file);
    } else {
        net::HttpRequest req;
        req.url = url;
        req.timeoutMs = 15000;
        req.maxBytes = 2u << 20;
        net::HttpResponse r = net::threadClient().perform(req);
        if (r.ok() && decodeToTiles((const uint8_t*)r.body.data(), r.body.size(), px, tiles, avg)) {
            ok = true;
            std::string out(kMagic, 4);
            uint32_t hdr[2] = {(uint32_t)px, avg};
            out.append((const char*)hdr, sizeof hdr);
            out += tiles;
            if (util::writeFileAtomic(file, out)) {
                touchIndex(file);
                long du = g_diskUsage.load();
                if (du >= 0) g_diskUsage = du + (long)out.size();
            }
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_wantMtx);
        g_want.erase(key);
    }
    net::postToMain([key, px, ok, avg, tiles = std::move(tiles)] {
        auto it = g_entries.find(key);
        if (it == g_entries.end()) return;
        Entry* e = it->second;
        if (ok && makeTexture(e->image, px, tiles)) {
            e->state = State::Ready;
            e->image.px = px;
            e->image.avgColor = avg;
            e->image.loadedAtMs = (uint32_t)util::nowMs();
        } else {
            e->state = State::Failed;
            e->failedAt = g_frame.load();
        }
    });
}

} // namespace

bool decodeToTiles(const uint8_t* jpeg, size_t len, int px, std::string& tiles, uint32_t& avg)
{
    tjhandle tj = tjInitDecompress();
    if (!tj) return false;
    int w = 0, h = 0, subsamp = 0, cs = 0;
    bool ok = false;
    if (tjDecompressHeader3(tj, jpeg, (unsigned long)len, &w, &h, &subsamp, &cs) == 0 && w > 0 && h > 0) {
        // Use libjpeg's DCT scaling to get close to the target cheaply.
        int num = 1, denom = 1;
        int nsf = 0;
        tjscalingfactor* sf = tjGetScalingFactors(&nsf);
        int bestArea = 1 << 30;
        for (int i = 0; i < nsf; i++) {
            int sw = TJSCALED(w, sf[i]), sh = TJSCALED(h, sf[i]);
            int side = sw < sh ? sw : sh;
            if (side >= px && sw * sh < bestArea) { bestArea = sw * sh; num = sf[i].num; denom = sf[i].denom; }
        }
        tjscalingfactor chosen{num, denom};
        int sw = TJSCALED(w, chosen), sh = TJSCALED(h, chosen);
        std::vector<uint8_t> rgb((size_t)sw * sh * 3);
        if (tjDecompress2(tj, jpeg, (unsigned long)len, rgb.data(), sw, 0, sh, TJPF_RGB, TJFLAG_FASTDCT) == 0) {
            std::vector<uint8_t> sq;
            resampleSquare(rgb.data(), sw, sh, px, sq);
            avg = accentFrom(sq, px);
            tiles.assign((size_t)px * px * 2, '\0');
            uint16_t* dst = (uint16_t*)&tiles[0];
            for (int y = 0; y < px; y++) {
                for (int x = 0; x < px; x++) {
                    const uint8_t* s = &sq[((size_t)y * px + x) * 3];
                    dst[tileOffset(x, y, px)] = (uint16_t)(((s[0] >> 3) << 11) | ((s[1] >> 2) << 5) | (s[2] >> 3));
                }
            }
            ok = true;
        }
    }
    tjDestroy(tj);
    return ok;
}

void init()
{
    util::mkdirs(paths::artDir());
    net::submit(net::Lane::Art, [] { cleanupDisk(); }, "art-cleanup");
}

void shutdown()
{
    purgeMemory();
}

void beginFrame()
{
    g_frame++;
    // Retry failures after ~10 s; evict over budget occasionally.
    if ((g_frame.load() & 31) == 0) {
        for (auto it = g_entries.begin(); it != g_entries.end();) {
            if (it->second->state == State::Failed && g_frame.load() - it->second->failedAt > 600) {
                freeEntry(it->second);
                it = g_entries.erase(it);
            } else {
                ++it;
            }
        }
        evict(Size::Large, kMaxLarge);
        evict(Size::Medium, kMaxMedium);
        evict(Size::Small, kMaxSmall);
    }
}

const Image* get(const std::string& url, Size size)
{
    if (url.empty()) return nullptr;
    std::string key = keyFor(url, size);
    uint32_t now = g_frame.load();
    auto it = g_entries.find(key);
    if (it != g_entries.end()) {
        Entry* e = it->second;
        e->lastUsed = now;
        if (e->state == State::Ready) return &e->image;
        if (e->state == State::Pending) {
            std::lock_guard<std::mutex> lk(g_wantMtx);
            g_want[key] = now;
        }
        return nullptr;
    }
    Entry* e = new Entry();
    e->lastUsed = now;
    g_entries[key] = e;
    {
        std::lock_guard<std::mutex> lk(g_wantMtx);
        g_want[key] = now;
    }
    int px = (int)size;
    net::submit(net::Lane::Art, [key, url, px] { loadJob(key, url, px); }, "art:" + key, true);
    return nullptr;
}

void purgeMemory()
{
    for (auto& kv : g_entries) {
        if (kv.second->state == State::Pending) continue;  // worker will post back
        freeEntry(kv.second);
        kv.second = nullptr;
    }
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        if (!it->second) it = g_entries.erase(it);
        else ++it;
    }
}

void clearDiskCache()
{
    net::submit(net::Lane::Art, [] {
        DIR* d = opendir(paths::artDir().c_str());
        std::vector<std::string> names;
        if (d) {
            while (dirent* e = readdir(d)) {
                std::string n = e->d_name;
                if (n != "." && n != "..") names.push_back(n);
            }
            closedir(d);
        }
        for (auto& n : names) util::removeFile(paths::artDir() + "/" + n);
        std::lock_guard<std::mutex> lk(g_indexMtx);
        g_touched.clear();
        g_diskUsage = 0;
    });
}

long diskUsageBytes() { return g_diskUsage.load(); }

} // namespace art
