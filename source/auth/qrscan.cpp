// Waveline - QR code scanner using the 3DS outer camera and quirc
#include "auth/qrscan.h"


#include <cstdlib>
#include <cstring>

namespace auth {

namespace {
// VGA capture, decoded alternately at full and half resolution (see qrdecode.h);
// the preview is a 2x-downscaled 320x240 image.
const int W = 640, H = 480;
const int PW = W / 2, PH = H / 2;
const size_t kFrameBytes = W * H * 2;
const uint64_t kStallMs = 1500;   // restart capture if no frame arrives for this long

inline uint32_t tileOffset(int x, int y, int w)
{
    return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) +
           ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3));
}
} // namespace

bool QrScanner::start(std::string& err)
{
    if (running_) return true;
    for (auto& b : camBuf_) b = (uint16_t*)malloc(kFrameBytes);
    decodeBuf_ = (uint16_t*)malloc(kFrameBytes);
    if (!camBuf_[0] || !camBuf_[1] || !decodeBuf_ || !decoder_.init(W, H)) {
        err = "Not enough memory for the camera.";
        stop();
        return false;
    }
    if (!texInit_) {
        if (!C3D_TexInit(&tex_, 512, 256, GPU_RGB565)) { err = "Couldn't allocate the preview."; stop(); return false; }
        memset(tex_.data, 0, tex_.size);
        C3D_TexSetFilter(&tex_, GPU_LINEAR, GPU_LINEAR);
        sub_ = Tex3DS_SubTexture{PW, PH, 0.0f, 1.0f, PW / 512.0f, 1.0f - PH / 256.0f};
        img_.tex = &tex_;
        img_.subtex = &sub_;
        texInit_ = true;
    }

    // Decoder thread: lower priority than the UI; on New 3DS use the extra core.
    LightEvent_Init(&wake_, RESET_ONESHOT);
    LightLock_Init(&lock_);
    quit_ = false;
    busy_ = false;
    hasResult_ = false;
    decoder_.clearStats();
    stats_ = QrDecoder::Stats();
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    bool n3ds = false;
    APT_CheckNew3DS(&n3ds);
    if (n3ds) {
        thread_ = threadCreate(decoderMain, this, 64 * 1024, prio + 1, 2, false);
    } else {
        // Old 3DS: borrow the system core (core 1) while scanning instead of sharing
        // the UI's core. The app's share of core 1 is restored in stop().
        u32 old = 0;
        if (R_SUCCEEDED(APT_GetAppCpuTimeLimit(&old)) && R_SUCCEEDED(APT_SetAppCpuTimeLimit(80))) {
            oldCpuLimit_ = old;
            cpuLimitSet_ = true;
            thread_ = threadCreate(decoderMain, this, 64 * 1024, prio + 1, 1, false);
        }
    }
    if (!thread_) thread_ = threadCreate(decoderMain, this, 64 * 1024, prio + 1, -2, false);
    if (!thread_) { err = "Couldn't start the QR decoder."; stop(); return false; }

    Result r = camInit();
    if (R_FAILED(r)) { err = "Camera unavailable."; stop(); return false; }
    camUp_ = true;
    u32 tb = 0;
    if (R_FAILED(r = CAMU_SetSize(SELECT_OUT1, SIZE_VGA, CONTEXT_A)) ||
        R_FAILED(r = CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A)) ||
        R_FAILED(r = CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_15)) ||
        R_FAILED(r = CAMU_SetNoiseFilter(SELECT_OUT1, true)) ||
        R_FAILED(r = CAMU_SetAutoExposure(SELECT_OUT1, true)) ||
        R_FAILED(r = CAMU_SetAutoWhiteBalance(SELECT_OUT1, true)) ||
        R_FAILED(r = CAMU_SetTrimming(PORT_CAM1, false)) ||
        R_FAILED(r = CAMU_GetMaxBytes(&tb, W, H)) ||
        R_FAILED(r = CAMU_SetTransferBytes(PORT_CAM1, tb, W, H)) ||
        R_FAILED(r = CAMU_GetBufferErrorInterruptEvent(&errEvent_, PORT_CAM1)) ||
        R_FAILED(r = CAMU_Activate(SELECT_OUT1)) ||
        R_FAILED(r = CAMU_ClearBuffer(PORT_CAM1)) ||
        R_FAILED(r = CAMU_StartCapture(PORT_CAM1))) {
        err = "Couldn't start the camera.";
        stop();
        return false;
    }
    // Expose for the code, not the room: a bright phone screen in a darker room was
    // overexposed (white blooming into the black modules: "seen but unreadable").
    // "Letter" mode is the camera's high-contrast preset for text and documents; then
    // meter exposure and white balance on the viewfinder box only (camera pixels of
    // the square drawn on the top screen). Best effort: older firmware may refuse.
    CAMU_SetPhotoMode(SELECT_OUT1, PHOTO_MODE_LETTER);
    CAMU_SetAutoExposure(SELECT_OUT1, true);
    CAMU_SetAutoExposureWindow(SELECT_OUT1, 130, 50, 380, 380);
    CAMU_SetAutoWhiteBalanceWindow(SELECT_OUT1, 130, 50, 380, 380);
    transferBytes_ = tb;
    cur_ = 0;
    running_ = true;
    hasFrame_ = false;
    lastFrameMs_ = osGetTime();
    if (!arm()) {
        err = "Couldn't receive camera frames.";
        stop();
        return false;
    }
    return true;
}

bool QrScanner::arm()
{
    if (recvEvent_) { svcCloseHandle(recvEvent_); recvEvent_ = 0; }
    Handle ev = 0;
    if (R_FAILED(CAMU_SetReceiving(&ev, camBuf_[cur_], PORT_CAM1, kFrameBytes, (s16)transferBytes_))) return false;
    recvEvent_ = ev;
    return true;
}

void QrScanner::restartCapture()
{
    if (recvEvent_) { svcCloseHandle(recvEvent_); recvEvent_ = 0; }
    CAMU_StopCapture(PORT_CAM1);
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_StartCapture(PORT_CAM1);
    lastFrameMs_ = osGetTime();
    if (!arm()) running_ = false;
}

void QrScanner::stop()
{
    if (thread_) {
        quit_ = true;
        LightEvent_Signal(&wake_);
        threadJoin(thread_, U64_MAX);
        threadFree(thread_);
        thread_ = nullptr;
    }
    if (camUp_) {
        CAMU_StopCapture(PORT_CAM1);
        CAMU_Activate(SELECT_NONE);
        if (recvEvent_) { svcCloseHandle(recvEvent_); recvEvent_ = 0; }
        if (errEvent_) { svcCloseHandle(errEvent_); errEvent_ = 0; }
        camExit();
        camUp_ = false;
    }
    running_ = false;
    decoder_.reset();
    if (cpuLimitSet_) {
        APT_SetAppCpuTimeLimit(oldCpuLimit_);
        cpuLimitSet_ = false;
    }
    for (auto& b : camBuf_) { free(b); b = nullptr; }
    free(decodeBuf_);
    decodeBuf_ = nullptr;
    if (texInit_) { C3D_TexDelete(&tex_); texInit_ = false; }
    hasFrame_ = false;
}

void QrScanner::decoderMain(void* self) { static_cast<QrScanner*>(self)->decodeLoop(); }

void QrScanner::decodeLoop()
{
    // Mostly half resolution (fast, noise-averaging); every 4th frame at full
    // resolution for small or distant codes (see qrdecode.h).
    unsigned n = 0;
    for (;;) {
        LightEvent_Wait(&wake_);
        if (quit_) break;
        std::string found;
        decoder_.decodeRgb565(decodeBuf_, (n++ & 3) != 3, found);
        LightLock_Lock(&lock_);
        if (!found.empty() && !hasResult_) {
            result_ = found;
            hasResult_ = true;
        }
        stats_ = decoder_.stats();
        busy_ = false;
        LightLock_Unlock(&lock_);
    }
}

QrDecoder::Stats QrScanner::stats()
{
    LightLock_Lock(&lock_);
    QrDecoder::Stats s = stats_;
    LightLock_Unlock(&lock_);
    return s;
}

bool QrScanner::poll(std::string& out)
{
    if (!running_) return false;

    LightLock_Lock(&lock_);
    bool got = hasResult_;
    if (got) {
        out.swap(result_);
        result_.clear();
        hasResult_ = false;
    }
    LightLock_Unlock(&lock_);
    if (got) return true;

    uint64_t now = osGetTime();
    // The camera stops when a frame arrives with nowhere to go; recover from that and from stalls.
    if (errEvent_ && svcWaitSynchronization(errEvent_, 0) == 0) {
        svcClearEvent(errEvent_);
        restartCapture();
        return false;
    }
    if (now - lastFrameMs_ > kStallMs) {
        restartCapture();
        return false;
    }
    if (!recvEvent_ || svcWaitSynchronization(recvEvent_, 0) != 0) return false;   // no new frame yet

    // A frame landed: immediately receive the next one into the other buffer.
    int done = cur_;
    cur_ ^= 1;
    if (!arm()) { restartCapture(); return false; }
    lastFrameMs_ = now;
    const uint16_t* frame = camBuf_[done];

    // Preview (2x downscale)
    uint16_t* dst = (uint16_t*)tex_.data;
    for (int y = 0; y < PH; y++) {
        const uint16_t* row = frame + (y * 2) * W;
        for (int x = 0; x < PW; x++) dst[tileOffset(x, y, 512)] = row[x * 2];
    }
    GSPGPU_FlushDataCache(tex_.data, tex_.size);
    hasFrame_ = true;

    // Hand the frame to the decoder if it's idle; otherwise skip this one.
    if (!busy_) {
        memcpy(decodeBuf_, frame, kFrameBytes);
        busy_ = true;
        LightEvent_Signal(&wake_);
    }
    return false;
}

} // namespace auth
