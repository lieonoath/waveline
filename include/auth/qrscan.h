// Waveline - QR code scanner using the 3DS outer camera and quirc
//
// The camera streams 640x480 frames into two alternating buffers; the next
// transfer is armed as soon as a frame lands, so capture never stalls. QR
// decoding runs on a separate thread (core 2 on New 3DS, core 1 on Old 3DS)
// on a copy of the latest frame, keeping the preview smooth.
// Buffer errors and stalls restart capture automatically.
#pragma once

#include "auth/qrdecode.h"

#include <3ds.h>
#include <citro2d.h>
#include <cstdint>
#include <string>

namespace auth {

class QrScanner {
public:
    ~QrScanner() { stop(); }
    bool start(std::string& err);
    void stop();
    bool running() const { return running_; }
    // Call once per frame. Returns true when a QR code was decoded into `out`.
    bool poll(std::string& out);
    const C2D_Image* preview() const { return hasFrame_ ? &img_ : nullptr; }
    // Decoder counters for the on-screen diagnostic line.
    QrDecoder::Stats stats();

private:
    static void decoderMain(void* self);
    void decodeLoop();
    bool arm();
    void restartCapture();

    bool running_ = false;
    bool hasFrame_ = false;
    uint16_t* camBuf_[2] = {nullptr, nullptr};
    uint16_t* decodeBuf_ = nullptr;
    int cur_ = 0;
    QrDecoder decoder_;
    u32 oldCpuLimit_ = 0;
    bool cpuLimitSet_ = false;
    QrDecoder::Stats stats_;
    uint32_t transferBytes_ = 0;
    Handle recvEvent_ = 0;
    Handle errEvent_ = 0;
    uint64_t lastFrameMs_ = 0;
    bool camUp_ = false;

    // decoder thread
    Thread thread_ = nullptr;
    LightEvent wake_;
    LightLock lock_;
    volatile bool busy_ = false;
    volatile bool quit_ = false;
    bool hasResult_ = false;
    std::string result_;

    C3D_Tex tex_;
    Tex3DS_SubTexture sub_;
    C2D_Image img_;
    bool texInit_ = false;
};

} // namespace auth
