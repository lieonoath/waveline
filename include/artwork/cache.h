// Waveline - album artwork: download, decode, resize, SD cache, GPU textures
//
// Images come only from the URLs the Spotify Web API returns (i.scdn.co).
// Each image is decoded once, resized to a power-of-two square, converted to
// the GPU's tiled RGB565 layout and written to the SD card, so later launches
// load it with a single file read and no JPEG decode.
#pragma once

#include <cstdint>
#include <string>

#ifdef __3DS__
#include <citro2d.h>
#endif

namespace art {

enum class Size { Small = 64, Medium = 128, Large = 256 };

struct Image {
#ifdef __3DS__
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    C2D_Image img;
#endif
    int px = 0;
    uint32_t avgColor = 0;    // RGBA8 (C2D color layout) average, for theming
    uint32_t loadedAtMs = 0;  // for fade-in
};

void init();
void shutdown();
void beginFrame();   // advance the LRU clock; call once per frame

// Returns the image if ready, otherwise schedules loading and returns nullptr.
const Image* get(const std::string& url, Size size);

// Evict everything from memory (textures) and/or disk.
void purgeMemory();
void clearDiskCache();
long diskUsageBytes();   // computed asynchronously; -1 if unknown yet

// Exposed for tests: decode a JPEG into a square RGB565 tiled buffer.
bool decodeToTiles(const uint8_t* jpeg, size_t len, int px, std::string& tiles, uint32_t& avg);

} // namespace art
