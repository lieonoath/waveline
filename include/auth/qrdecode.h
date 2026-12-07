// Waveline - QR decoding shared by the 3DS camera scanner and the host tests
//
// Wraps two quirc instances: one at full camera resolution and one at half
// resolution. The scanner alternates between them: half resolution is about
// 4x faster (important on Old 3DS) and copes better with soft focus and large
// modules; full resolution reads smaller codes from further away.
// Built with QUIRC_MAX_REGIONS=65534: with quirc's default of 254, a busy
// background (text, patterns) used up all region labels before the scan
// reached the QR code, so it was never found.
#pragma once

#include <cstdint>
#include <string>

namespace auth {

class QrDecoder {
public:
    struct Stats {
        uint32_t frames = 0;     // frames decoded
        uint32_t seen = 0;       // frames where a QR code was located
        uint32_t unreadable = 0; // located but could not be read (blur, glare, too small)
    };

    ~QrDecoder() { reset(); }
    bool init(int w, int h);
    void reset();
    // gray: w*h luma. Decodes at full or half resolution.
    bool decode(const uint8_t* gray, bool half, std::string& out);
    // Same, straight from the camera's RGB565 frame (w*h pixels): converts to luma
    // directly into quirc's buffer, without an intermediate grayscale copy.
    bool decodeRgb565(const uint16_t* px, bool half, std::string& out);
    const Stats& stats() const { return stats_; }
    void clearStats() { stats_ = Stats(); }

private:
    bool finish(void* q, std::string& out);
    void* full_ = nullptr;
    void* half_ = nullptr;
    int w_ = 0, h_ = 0;
    Stats stats_;
};

} // namespace auth
