// Seeded gradient noise (2D/3D Perlin), fractal sums and integer hashes for world generation.
#pragma once
#include <cmath>
#include <cstdint>

namespace elf {

inline std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
inline std::uint32_t hash3i(int x, int y, int z, std::uint32_t seed) {
    return hash32(static_cast<std::uint32_t>(x) * 0x8da6b343U ^ static_cast<std::uint32_t>(y) * 0xd8163841U ^
                  static_cast<std::uint32_t>(z) * 0xcb1ab31fU ^ seed * 0x9e3779b9U);
}
// Uniform float in [0, 1) from integer coordinates.
inline float rand3(int x, int y, int z, std::uint32_t seed) {
    return static_cast<float>(hash3i(x, y, z, seed) >> 8) / 16777216.0f;
}

class Noise {
public:
    explicit Noise(std::uint32_t seed = 1) { reseed(seed); }

    void reseed(std::uint32_t seed) {
        for (int i = 0; i < 256; ++i) perm_[i] = static_cast<std::uint8_t>(i);
        std::uint32_t s = seed ? seed : 1;
        for (int i = 255; i > 0; --i) {
            s = hash32(s + static_cast<std::uint32_t>(i));
            int j = static_cast<int>(s % static_cast<std::uint32_t>(i + 1));
            std::uint8_t t = perm_[i];
            perm_[i] = perm_[j];
            perm_[j] = t;
        }
        for (int i = 0; i < 256; ++i) perm_[256 + i] = perm_[i];
    }

    // Roughly in [-1, 1].
    float noise2(float x, float y) const {
        int xi = fastFloor(x), yi = fastFloor(y);
        float xf = x - static_cast<float>(xi), yf = y - static_cast<float>(yi);
        xi &= 255;
        yi &= 255;
        float u = fade(xf), v = fade(yf);
        int aa = perm_[perm_[xi] + yi], ab = perm_[perm_[xi] + yi + 1];
        int ba = perm_[perm_[xi + 1] + yi], bb = perm_[perm_[xi + 1] + yi + 1];
        float x1 = lerp(grad2(aa, xf, yf), grad2(ba, xf - 1, yf), u);
        float x2 = lerp(grad2(ab, xf, yf - 1), grad2(bb, xf - 1, yf - 1), u);
        return lerp(x1, x2, v) * 1.4f;
    }

    float noise3(float x, float y, float z) const {
        int xi = fastFloor(x), yi = fastFloor(y), zi = fastFloor(z);
        float xf = x - static_cast<float>(xi), yf = y - static_cast<float>(yi), zf = z - static_cast<float>(zi);
        xi &= 255;
        yi &= 255;
        zi &= 255;
        float u = fade(xf), v = fade(yf), w = fade(zf);
        int a = perm_[xi] + yi, aa = perm_[a] + zi, ab = perm_[a + 1] + zi;
        int b = perm_[xi + 1] + yi, ba = perm_[b] + zi, bb = perm_[b + 1] + zi;
        float r = lerp(lerp(lerp(grad3(perm_[aa], xf, yf, zf), grad3(perm_[ba], xf - 1, yf, zf), u),
                            lerp(grad3(perm_[ab], xf, yf - 1, zf), grad3(perm_[bb], xf - 1, yf - 1, zf), u), v),
                       lerp(lerp(grad3(perm_[aa + 1], xf, yf, zf - 1), grad3(perm_[ba + 1], xf - 1, yf, zf - 1), u),
                            lerp(grad3(perm_[ab + 1], xf, yf - 1, zf - 1), grad3(perm_[bb + 1], xf - 1, yf - 1, zf - 1), u), v),
                       w);
        return r;
    }

    // Fractal Brownian motion: octaves of noise2, each at double frequency and half amplitude.
    float fbm2(float x, float y, int octaves) const {
        float sum = 0, amp = 1, norm = 0;
        for (int i = 0; i < octaves; ++i) {
            sum += noise2(x, y) * amp;
            norm += amp;
            x = x * 2.03f + 17.1f;
            y = y * 2.03f - 9.7f;
            amp *= 0.5f;
        }
        return sum / norm;
    }

    // Sharp ridges where the noise crosses zero; in [0, 1].
    float ridged2(float x, float y, int octaves) const {
        float sum = 0, amp = 1, norm = 0;
        for (int i = 0; i < octaves; ++i) {
            float n = 1.0f - std::fabs(noise2(x, y));
            sum += n * n * amp;
            norm += amp;
            x = x * 2.1f + 31.7f;
            y = y * 2.1f + 5.3f;
            amp *= 0.5f;
        }
        return sum / norm;
    }

private:
    static int fastFloor(float f) { return f >= 0 ? static_cast<int>(f) : static_cast<int>(f) - 1; }
    static float fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
    static float lerp(float a, float b, float t) { return a + (b - a) * t; }
    static float grad2(int h, float x, float y) {
        switch (h & 7) {
        case 0: return x + y;
        case 1: return -x + y;
        case 2: return x - y;
        case 3: return -x - y;
        case 4: return x;
        case 5: return -x;
        case 6: return y;
        default: return -y;
        }
    }
    static float grad3(int h, float x, float y, float z) {
        int hh = h & 15;
        float u = hh < 8 ? x : y;
        float v = hh < 4 ? y : (hh == 12 || hh == 14 ? x : z);
        return ((hh & 1) ? -u : u) + ((hh & 2) ? -v : v);
    }
    std::uint8_t perm_[512];
};

} // namespace elf
