// Waveline - QR decoding shared by the 3DS camera scanner and the host tests
#include "auth/qrdecode.h"

#include "quirc.h"

namespace auth {

bool QrDecoder::init(int w, int h)
{
    reset();
    struct quirc* f = quirc_new();
    struct quirc* s = quirc_new();
    full_ = f;
    half_ = s;
    if (!f || !s || quirc_resize(f, w, h) < 0 || quirc_resize(s, w / 2, h / 2) < 0) {
        reset();
        return false;
    }
    w_ = w;
    h_ = h;
    return true;
}

void QrDecoder::reset()
{
    if (full_) quirc_destroy((struct quirc*)full_);
    if (half_) quirc_destroy((struct quirc*)half_);
    full_ = half_ = nullptr;
    w_ = h_ = 0;
}

bool QrDecoder::decode(const uint8_t* gray, bool half, std::string& out)
{
    if (!full_) return false;
    struct quirc* q = (struct quirc*)(half ? half_ : full_);
    int qw = 0, qh = 0;
    uint8_t* img = quirc_begin(q, &qw, &qh);
    if (half) {
        // 2x2 box filter: averages away sensor noise as well as halving the size.
        for (int y = 0; y < qh; y++) {
            const uint8_t* r0 = gray + (2 * y) * w_;
            const uint8_t* r1 = r0 + w_;
            uint8_t* d = img + y * qw;
            for (int x = 0; x < qw; x++) d[x] = (uint8_t)((r0[2 * x] + r0[2 * x + 1] + r1[2 * x] + r1[2 * x + 1] + 2) >> 2);
        }
    } else {
        for (int i = 0; i < qw * qh; i++) img[i] = gray[i];
    }
    return finish(q, out);
}

namespace {
// BT.601 luma from RGB565, scaled to 0..255.
inline int luma565(uint16_t p)
{
    return (((p >> 11) & 0x1F) * 616 + ((p >> 5) & 0x3F) * 600 + (p & 0x1F) * 232) >> 8;
}
} // namespace

bool QrDecoder::decodeRgb565(const uint16_t* px, bool half, std::string& out)
{
    if (!full_) return false;
    struct quirc* q = (struct quirc*)(half ? half_ : full_);
    int qw = 0, qh = 0;
    uint8_t* img = quirc_begin(q, &qw, &qh);
    if (half) {
        for (int y = 0; y < qh; y++) {
            const uint16_t* r0 = px + (2 * y) * w_;
            const uint16_t* r1 = r0 + w_;
            uint8_t* d = img + y * qw;
            for (int x = 0; x < qw; x++)
                d[x] = (uint8_t)((luma565(r0[2 * x]) + luma565(r0[2 * x + 1]) + luma565(r1[2 * x]) +
                                  luma565(r1[2 * x + 1]) + 2) >> 2);
        }
    } else {
        for (int i = 0; i < qw * qh; i++) img[i] = (uint8_t)luma565(px[i]);
    }
    return finish(q, out);
}

bool QrDecoder::finish(void* qp, std::string& out)
{
    struct quirc* q = (struct quirc*)qp;
    quirc_end(q);
    stats_.frames++;
    int n = quirc_count(q);
    if (n > 0) stats_.seen++;
    for (int i = 0; i < n; i++) {
        struct quirc_code code;
        struct quirc_data data;
        quirc_extract(q, i, &code);
        quirc_decode_error_t de = quirc_decode(&code, &data);
        if (de == QUIRC_ERROR_DATA_ECC) {   // mirrored capture
            quirc_flip(&code);
            de = quirc_decode(&code, &data);
        }
        if (de == QUIRC_SUCCESS) {
            out.assign((const char*)data.payload, (size_t)data.payload_len);
            return true;
        }
    }
    if (n > 0) stats_.unreadable++;
    return false;
}

} // namespace auth
