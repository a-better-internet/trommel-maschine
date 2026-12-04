#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace minijson {
inline std::vector<uint8_t> base64Decode (const std::string& b64)
{
    int8_t map[256];
    std::memset (map, -1, sizeof map);
    const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i) map[(unsigned char) a[i]] = (int8_t) i;
    std::vector<uint8_t> bytes;
    bytes.reserve (b64.size() * 3 / 4);
    uint32_t acc = 0; int bits = 0;
    for (unsigned char c : b64) {
        if (map[c] < 0) continue;
        acc = (acc << 6) | (uint32_t) map[c]; bits += 6;
        if (bits >= 8) { bits -= 8; bytes.push_back ((uint8_t) ((acc >> bits) & 0xFF)); }
    }
    return bytes;
}
inline std::vector<float> base64DecodeF32 (const std::string& b64)
{
    const auto bytes = base64Decode (b64);
    std::vector<float> out (bytes.size() / 4);
    std::memcpy (out.data(), bytes.data(), out.size() * 4);
    return out;
}
} // namespace minijson
