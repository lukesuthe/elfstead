// A tiny 3x5 pixel font drawn as overlay quads (one quad per lit pixel). Upper case only.
#pragma once
#include <cctype>
#include <string>
#include <vector>

#include "kestrel/Renderer.h"

namespace elf {

inline const char* glyph(char ch) {
    switch (std::toupper(static_cast<unsigned char>(ch))) {
    case 'A': return "010101111101101";
    case 'B': return "110101110101110";
    case 'C': return "011100100100011";
    case 'D': return "110101101101110";
    case 'E': return "111100110100111";
    case 'F': return "111100110100100";
    case 'G': return "011100101101011";
    case 'H': return "101101111101101";
    case 'I': return "111010010010111";
    case 'J': return "001001001101010";
    case 'K': return "101101110101101";
    case 'L': return "100100100100111";
    case 'M': return "101111111101101";
    case 'N': return "110101101101101";
    case 'O': return "010101101101010";
    case 'P': return "110101110100100";
    case 'Q': return "010101101110011";
    case 'R': return "110101110101101";
    case 'S': return "111100111001111";
    case 'T': return "111010010010010";
    case 'U': return "101101101101111";
    case 'V': return "101101101101010";
    case 'W': return "101101111111101";
    case 'X': return "101101010101101";
    case 'Y': return "101101010010010";
    case 'Z': return "111001010100111";
    case '0': return "111101101101111";
    case '1': return "010110010010111";
    case '2': return "110001010100111";
    case '3': return "110001010001110";
    case '4': return "101101111001001";
    case '5': return "111100110001110";
    case '6': return "011100111101111";
    case '7': return "111001010010010";
    case '8': return "111101111101111";
    case '9': return "111101111001110";
    case '.': return "000000000000010";
    case ',': return "000000000010100";
    case ':': return "000010000010000";
    case '-': return "000000111000000";
    case '+': return "000010111010000";
    case '/': return "001001010100100";
    case '(': return "010100100100010";
    case ')': return "010001001001010";
    case '!': return "010010010000010";
    case '?': return "110001010000010";
    case '\'': return "010010000000000";
    case '%': return "101001010100101";
    case '<': return "001010100010001";
    case '>': return "100010001010100";
    case '[': return "110100100100110";
    case ']': return "011001001001011";
    case '=': return "000111000111000";
    default: return "000000000000000";
    }
}

inline float textWidth(const std::string& s, float scale) { return static_cast<float>(s.size()) * 4.0f * scale - scale; }

// Appends quads for `s` with its top-left at (x, y). `scale` = screen pixels per font pixel.
inline void drawText(std::vector<ke::OverlayQuad>& out, const std::string& s, float x, float y, float scale,
                     const ke::Vec3& color, float alpha = 1.0f, bool shadow = true) {
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
        const float off = pass == 0 ? scale * 0.75f : 0.0f;
        const ke::Vec3 c = pass == 0 ? ke::Vec3(0.05f, 0.05f, 0.08f) : color;
        const float a = pass == 0 ? alpha * 0.7f : alpha;
        float cx = x;
        for (char ch : s) {
            const char* g = glyph(ch);
            for (int row = 0; row < 5; ++row)
                for (int col = 0; col < 3; ++col)
                    if (g[row * 3 + col] == '1') {
                        ke::OverlayQuad q;
                        q.x = cx + col * scale + off;
                        q.y = y + row * scale + off;
                        q.w = q.h = scale;
                        q.color = c;
                        q.alpha = a;
                        out.push_back(q);
                    }
            cx += 4.0f * scale;
        }
    }
}

} // namespace elf
