// Waveline - small crypto helpers on top of mbedTLS
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace crypto {

bool initRandom();   // 3DS: brings up the PS service
void exitRandom();
bool randomBytes(uint8_t* out, size_t len);

void sha256(const uint8_t* data, size_t len, uint8_t out[32]);

// AES-256-GCM with a 12-byte nonce and 16-byte tag appended to the ciphertext.
bool gcmEncrypt(const uint8_t key[32], const uint8_t nonce[12],
                const std::string& aad, const std::string& plain,
                std::vector<uint8_t>& cipherAndTag);
bool gcmDecrypt(const uint8_t key[32], const uint8_t nonce[12],
                const std::string& aad, const uint8_t* cipherAndTag, size_t len,
                std::string& plain);

// A secret unique to this console (stable across launches), used to bind the
// stored refresh token to the device. Fills 32 bytes.
void consoleSecret(uint8_t out[32]);

} // namespace crypto
