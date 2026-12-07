// Waveline - small crypto helpers on top of mbedTLS
#include "core/crypto.h"

#include <mbedtls/gcm.h>
#include <mbedtls/sha256.h>

#include <cstdio>
#include <cstring>

#ifdef __3DS__
#include <3ds.h>
#endif

namespace crypto {

#ifdef __3DS__
static bool g_psUp = false;
#endif

bool initRandom()
{
#ifdef __3DS__
    if (!g_psUp) g_psUp = R_SUCCEEDED(psInit());
    return g_psUp;
#else
    return true;
#endif
}

void exitRandom()
{
#ifdef __3DS__
    if (g_psUp) { psExit(); g_psUp = false; }
#endif
}

bool randomBytes(uint8_t* out, size_t len)
{
#ifdef __3DS__
    if (g_psUp && R_SUCCEEDED(PS_GenerateRandomBytes(out, len))) return true;
    // Fallback: hardware SSL RNG (sslc is initialised for curl's entropy source).
    return R_SUCCEEDED(sslcGenerateRandomData(out, len));
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = fread(out, 1, len, f) == len;
    fclose(f);
    return ok;
#endif
}

void sha256(const uint8_t* data, size_t len, uint8_t out[32])
{
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts_ret(&ctx, 0);
    mbedtls_sha256_update_ret(&ctx, data, len);
    mbedtls_sha256_finish_ret(&ctx, out);
    mbedtls_sha256_free(&ctx);
}

bool gcmEncrypt(const uint8_t key[32], const uint8_t nonce[12], const std::string& aad,
                const std::string& plain, std::vector<uint8_t>& out)
{
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    bool ok = false;
    out.assign(plain.size() + 16, 0);
    if (mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
        mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, plain.size(), nonce, 12,
                                  (const uint8_t*)aad.data(), aad.size(),
                                  (const uint8_t*)plain.data(), out.data(), 16,
                                  out.data() + plain.size()) == 0)
        ok = true;
    mbedtls_gcm_free(&g);
    if (!ok) out.clear();
    return ok;
}

bool gcmDecrypt(const uint8_t key[32], const uint8_t nonce[12], const std::string& aad,
                const uint8_t* ct, size_t len, std::string& plain)
{
    if (len < 16) return false;
    size_t n = len - 16;
    std::vector<uint8_t> buf(n ? n : 1);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
              mbedtls_gcm_auth_decrypt(&g, n, nonce, 12, (const uint8_t*)aad.data(), aad.size(),
                                       ct + n, 16, ct, buf.data()) == 0;
    mbedtls_gcm_free(&g);
    if (ok) plain.assign((const char*)buf.data(), n);
    memset(buf.data(), 0, buf.size());
    return ok;
}

void consoleSecret(uint8_t out[32])
{
    std::string material = "Spotify3DS/console-secret/v1";
#ifdef __3DS__
    // cfg:u derives a hash from the console-unique ID with an app-chosen salt.
    u64 hash = 0;
    if (R_SUCCEEDED(cfguInit())) {
        CFGU_GenHashConsoleUnique(0x53334453u, &hash);
        cfguExit();
    }
    material.append((const char*)&hash, sizeof hash);
    u64 seed = 0;
    if (g_psUp && R_SUCCEEDED(PS_GetLocalFriendCodeSeed(&seed)))
        material.append((const char*)&seed, sizeof seed);
#else
    material += "host-build";
#endif
    sha256((const uint8_t*)material.data(), material.size(), out);
}

} // namespace crypto
