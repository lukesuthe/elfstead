// Procedurally painted 16x16 block textures, packed into one atlas. All art is generated here.
#include "Atlas.h"

#include <algorithm>
#include <cmath>

#include "Blocks.h"
#include "Noise.h"

namespace elf {
namespace {

struct RGBA {
    float r, g, b, a;
};

RGBA rgb(int hex, float a = 1.0f) {
    return {((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a};
}
RGBA mix(RGBA a, RGBA b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}
RGBA shade(RGBA c, float k) { return {std::min(c.r * k, 1.0f), std::min(c.g * k, 1.0f), std::min(c.b * k, 1.0f), c.a}; }

// Per-pixel random value in [0,1), different per tile and salt.
float px(int tile, int x, int y, int salt = 0) { return rand3(x, y, tile * 31 + salt, 0xE1F5u); }

using Painter = RGBA (*)(int x, int y);
RGBA clear() { return {0, 0, 0, 0}; }

// Soft blotchy variation from smoothed noise rather than pure per-pixel static.
float blot(int tile, int x, int y, float scale = 0.35f) {
    static Noise n(4242);
    return n.noise2(x * scale + tile * 13.7f, y * scale - tile * 5.1f) * 0.5f + 0.5f;
}

RGBA loam(int x, int y) {
    RGBA base = mix(rgb(0x7a5236), rgb(0x8f6444), blot(T::Loam, x, y));
    float r = px(T::Loam, x, y);
    if (r < 0.08f) base = rgb(0x5e3d27);
    else if (r > 0.95f) base = rgb(0xa98a6a); // pebbles
    return shade(base, 0.92f + px(T::Loam, x, y, 1) * 0.12f);
}
RGBA turfTop(int x, int y) {
    RGBA base = mix(rgb(0x4f9a52), rgb(0x6cb85a), blot(T::TurfTop, x, y));
    float r = px(T::TurfTop, x, y);
    if (r < 0.10f) base = rgb(0x3f8446);
    if (r > 0.985f) base = rgb(0xf4e8a0); // tiny pale blossoms
    return shade(base, 0.93f + px(T::TurfTop, x, y, 1) * 0.1f);
}
RGBA turfSide(int x, int y) {
    // Wavy grass fringe hanging over loam.
    int fringe = 3 + static_cast<int>(px(T::TurfSide, x, 0) * 3.0f);
    if (y < fringe) return turfTop(x, y);
    if (y == fringe) return shade(turfTop(x, y), 0.8f);
    return loam(x, y);
}
RGBA slate(int x, int y) {
    RGBA base = mix(rgb(0x7d7a8c), rgb(0x918ea2), blot(T::Slate, x, y, 0.22f));
    // Faint diagonal strata.
    if (((x + y * 2) % 7) == 0 && px(T::Slate, x, y) < 0.6f) base = shade(base, 0.86f);
    return shade(base, 0.95f + px(T::Slate, x, y, 2) * 0.08f);
}
RGBA glimmer(int x, int y) {
    RGBA c = slate(x, y);
    float r = px(T::Glimmer, x / 2, y / 2);
    if (r > 0.82f) c = mix(rgb(0xf0b23a), rgb(0xffd77a), px(T::Glimmer, x, y));
    return c;
}
RGBA dune(int x, int y) {
    RGBA base = mix(rgb(0xe6d6a8), rgb(0xf0e2b8), blot(T::Dune, x, y, 0.5f));
    if (((y + static_cast<int>(std::sin(x * 0.7f) * 1.5f)) % 5) == 0) base = shade(base, 0.94f); // ripples
    return shade(base, 0.96f + px(T::Dune, x, y) * 0.06f);
}
RGBA barkSide(int x, int y) {
    // Vertical grooves with a slight spiral.
    int gx = (x + y / 5) % 4;
    RGBA base = gx == 0 ? rgb(0x4b3424) : rgb(0x6b4a33);
    if (px(T::BarkSide, x, y) < 0.12f) base = rgb(0x7d5a3f);
    return shade(base, 0.92f + blot(T::BarkSide, x, y, 0.6f) * 0.14f);
}
RGBA barkTop(int x, int y) {
    float dx = x - 7.5f, dy = y - 7.5f;
    float d = std::sqrt(dx * dx + dy * dy);
    if (d > 7.0f) return barkSide(x, y);
    RGBA base = (static_cast<int>(d * 1.1f) % 2 == 0) ? rgb(0xc89a62) : rgb(0xb38552);
    return shade(base, 0.95f + px(T::BarkTop, x, y) * 0.08f);
}
RGBA canopy(int x, int y) {
    float r = px(T::Canopy, x, y);
    if (r < 0.16f) return clear(); // gaps you can see through
    RGBA base = mix(rgb(0x2f7d4a), rgb(0x4fa35a), blot(T::Canopy, x, y, 0.55f));
    if (r > 0.93f) base = rgb(0x8fd07a);
    return base;
}
RGBA boards(int x, int y) {
    int plank = y / 4;
    int offset = (plank * 7) % 16;
    RGBA base = mix(rgb(0xb07a48), rgb(0xc58d55), px(T::Boards, plank, 0));
    if (y % 4 == 3) base = rgb(0x7a5030);                 // seams between planks
    if ((x + offset) % 16 == 0) base = rgb(0x8a5c38);      // butt joints
    if ((x + offset) % 16 == 2 && y % 4 == 1) base = rgb(0x5c3b24); // peg
    return shade(base, 0.95f + std::sin((x + plank * 3) * 0.9f) * 0.03f + px(T::Boards, x, y) * 0.04f);
}
RGBA rubble(int x, int y) {
    // Rounded stones separated by dark mortar, using a cheap cellular pattern.
    float best = 1e9f, second = 1e9f;
    int bestId = 0;
    for (int cy = -1; cy <= 4; ++cy)
        for (int cx = -1; cx <= 4; ++cx) {
            float fx = cx * 4.0f + px(T::Rubble, (cx + 8) & 3, (cy + 8) & 3) * 4.0f;
            float fy = cy * 4.0f + px(T::Rubble, (cx + 8) & 3, (cy + 8) & 3, 5) * 4.0f;
            float d = (x - fx) * (x - fx) + (y - fy) * (y - fy);
            if (d < best) {
                second = best;
                best = d;
                bestId = ((cx + 8) & 3) * 4 + ((cy + 8) & 3);
            } else if (d < second) {
                second = d;
            }
        }
    if (std::sqrt(second) - std::sqrt(best) < 0.9f) return rgb(0x4e4b58);
    RGBA base = mix(rgb(0x85829a), rgb(0xa19eb3), px(T::Rubble, bestId, 0, 9));
    return shade(base, 0.92f + px(T::Rubble, x, y) * 0.1f);
}
RGBA pane(int x, int y) {
    bool frame = x == 0 || y == 0 || x == 15 || y == 15;
    if (frame) return rgb(0xd8e8ee);
    if ((x == y + 3 || x == y + 4) && x > 4 && x < 13) return rgb(0xffffff, 0.9f); // glint
    return clear();
}
RGBA moss(int x, int y) {
    RGBA base = mix(rgb(0x5f8f3e), rgb(0x7aa84a), blot(T::Moss, x, y, 0.45f));
    float r = px(T::Moss, x, y);
    if (r < 0.2f) base = rgb(0x4d7a35);
    if (r > 0.97f) base = rgb(0xd6c26a);
    return base;
}
RGBA capTop(int x, int y) {
    RGBA base = mix(rgb(0x7a4bb8), rgb(0x9160cf), blot(T::CapTop, x, y, 0.4f)); // violet caps
    float dx = (x % 8) - 3.5f, dy = (y % 8) - 3.5f + ((x / 8) % 2) * 2.0f;
    if (dx * dx + dy * dy < 3.0f) base = rgb(0xf3e9ff); // pale spots
    return base;
}
RGBA capSide(int x, int y) {
    if (y > 11) return rgb(0xe8dcc8); // gills fringe
    return capTop(x, y);
}
RGBA stalk(int x, int y) {
    RGBA base = mix(rgb(0xe9e1cf), rgb(0xd9cfb8), blot(T::Stalk, x, y, 0.5f));
    if (x % 5 == 0 && px(T::Stalk, x, y) < 0.7f) base = shade(base, 0.92f);
    return base;
}
RGBA stalkTop(int x, int y) {
    float dx = x - 7.5f, dy = y - 7.5f;
    return (dx * dx + dy * dy < 30) ? rgb(0xf3ecdc) : stalk(x, y);
}
RGBA lantern(int x, int y) {
    bool frame = x <= 1 || x >= 14 || y <= 1 || y >= 14 || x == 7 || x == 8;
    if (frame) return (x + y) % 3 == 0 ? rgb(0x3b2a1e) : rgb(0x4e3726);
    float dx = x - 7.5f, dy = y - 8.5f;
    float k = 1.0f - std::min(1.0f, std::sqrt(dx * dx + dy * dy) / 9.0f);
    return mix(rgb(0xffb347), rgb(0xfff1b0), k);
}
RGBA lanternTop(int x, int y) {
    bool frame = x <= 1 || x >= 14 || y <= 1 || y >= 14;
    if (frame) return rgb(0x4e3726);
    return (x > 5 && x < 10 && y > 5 && y < 10) ? rgb(0xfff1b0) : rgb(0x5c4330);
}
RGBA frostTop(int x, int y) {
    RGBA base = mix(rgb(0xf2f6fb), rgb(0xe3ebf6), blot(T::FrostTop, x, y, 0.5f));
    if (px(T::FrostTop, x, y) > 0.96f) base = rgb(0xffffff);
    return base;
}
RGBA frostSide(int x, int y) {
    int edge = 4 + static_cast<int>(px(T::FrostSide, x, 0) * 3.0f);
    if (y < edge) return frostTop(x, y);
    return loam(x, y);
}
RGBA clay(int x, int y) {
    RGBA base = mix(rgb(0xc98a7a), rgb(0xd69c8a), blot(T::Clay, x, y, 0.3f));
    if (y % 6 == 0) base = shade(base, 0.93f);
    return base;
}
// Cross-sprite plants: thin stems with a bloom, rest transparent.
RGBA bluebell(int x, int y) {
    bool stem = (x == 7 || x == 8) && y > 6;
    bool leaf = (y > 10 && (x == 5 + (15 - y) / 2 || x == 10 - (15 - y) / 2));
    float dx = x - 7.5f, dy = y - 4.5f;
    bool bloom = dx * dx * 0.8f + dy * dy < 9.0f;
    if (bloom) return (y > 5 && (x == 5 || x == 10)) ? rgb(0x4a5fd0) : rgb(0x6f86f0);
    if (stem || leaf) return rgb(0x3f8a44);
    return clear();
}
RGBA sunpetal(int x, int y) {
    bool stem = (x == 7 || x == 8) && y > 7;
    float dx = x - 7.5f, dy = y - 5.0f;
    float d = dx * dx + dy * dy;
    if (d < 2.5f) return rgb(0xb5651d);
    if (d < 13.0f && std::fabs(std::atan2(dy, dx) * 2.5f - std::round(std::atan2(dy, dx) * 2.5f)) < 0.35f)
        return rgb(0xffd23f);
    if (d < 7.0f) return rgb(0xffc21f);
    if (stem || (y > 11 && (x == 6 || x == 9) && y % 2 == 0)) return rgb(0x3f8a44);
    return clear();
}
RGBA fern(int x, int y) {
    // A few curved blades.
    for (int blade = 0; blade < 4; ++blade) {
        float baseX = 3.0f + blade * 3.2f;
        float lean = (blade - 1.5f) * 0.25f;
        int top = 2 + blade % 3 * 2;
        float bx = baseX + lean * (15 - y) * 0.6f;
        if (y >= top && std::fabs(x - bx) < 0.75f)
            return mix(rgb(0x3d8c4a), rgb(0x6cc06a), (15.0f - y) / 15.0f);
    }
    return clear();
}
RGBA glowcap(int x, int y) {
    float dx = x - 7.5f, dy = y - 6.0f;
    if (dy < 0.5f && dx * dx + dy * dy * 2.0f < 22.0f) return dy < -2.5f ? rgb(0x8ff7e0) : rgb(0x47d6c0);
    if ((x == 7 || x == 8) && y >= 6 && y < 15) return rgb(0xe8f5ee);
    return clear();
}
RGBA crystal(int x, int y) {
    // Faceted shards; dark gaps are see-through.
    float a = std::fabs((x - 7.5f) * 0.9f) + std::fabs((y - 7.5f) * 0.5f);
    float b = std::fabs((x - 3.0f) * 1.2f) + std::fabs((y - 10.0f) * 0.6f);
    float c = std::fabs((x - 12.0f) * 1.2f) + std::fabs((y - 9.0f) * 0.6f);
    float m = std::min(a, std::min(b, c));
    if (m > 4.6f) return clear();
    return mix(rgb(0xa3f0ff), rgb(0x4fb4e8), m / 4.6f);
}
RGBA elfbrick(int x, int y) {
    int row = y / 4;
    int off = (row % 2) * 4;
    bool mortar = y % 4 == 3 || (x + off) % 8 == 7;
    if (mortar) return rgb(0x6d6a7c);
    RGBA base = mix(rgb(0xb7b3c6), rgb(0xa29ebb), px(T::Elfbrick, (x + off) / 8, row));
    // Small leaf carving in some bricks.
    if (((x + off) % 8 == 3) && (y % 4 == 1) && px(T::Elfbrick, (x + off) / 8, row, 3) < 0.4f) base = rgb(0x6fa86a);
    return shade(base, 0.95f + px(T::Elfbrick, x, y) * 0.07f);
}
RGBA water(int x, int y) {
    RGBA base = mix(rgb(0x2f7fc0), rgb(0x3f9ad6), blot(T::Water, x, y, 0.4f));
    if (((x + y * 3) % 11) == 0) base = rgb(0x8fd0f0);
    return base;
}
RGBA bedrock(int x, int y) {
    RGBA base = mix(rgb(0x2b2833), rgb(0x45404f), px(T::Bedrock, x / 2, y / 2));
    return base;
}

// --- Stations and doors ------------------------------------------------------------------------
RGBA tinkerTop(int x, int y) {
    RGBA c = boards(x, y);
    if (x == 0 || y == 0 || x == 15 || y == 15) return rgb(0x6a4428);
    if (x >= 3 && x <= 6 && y >= 3 && y <= 5) return rgb(0x8d8aa0);   // a slate offcut
    if ((x == 10 || x == 11) && y >= 8 && y <= 13) return rgb(0x4b3424); // a chisel
    if ((x == 10 || x == 11) && y == 7) return rgb(0xc9c5d6);
    return c;
}
RGBA tinkerSide(int x, int y) {
    if (y <= 2) return y == 2 ? rgb(0x6a4428) : boards(x, y + 4);
    const bool leg = x <= 2 || x >= 13;
    if (leg) return shade(rgb(0x7a5030), 0.9f + px(T::TinkerSide, x, y) * 0.15f);
    if (y >= 4 && y <= 8) { // drawer
        if (y == 4 || y == 8 || x == 3 || x == 12) return rgb(0x5c3b24);
        if ((x == 7 || x == 8) && y == 6) return rgb(0xe0b04a);
        return boards(x, y);
    }
    return shade(rgb(0x3a2617), y >= 12 ? 0.7f : 1.0f);
}
RGBA hearthFront(int x, int y) {
    const bool opening = x >= 3 && x <= 12 && y >= 5 && y <= 15;
    const bool arch = opening && !(y == 5 && (x == 3 || x == 12));
    if (!arch) return rubble(x, y);
    // Flames rising from embers.
    const float fx = (x - 7.5f) / 5.0f, fy = (15.0f - y) / 10.0f;
    const float flame = 1.0f - std::fabs(fx) * 1.4f - fy * 0.9f + px(T::HearthFront, x, y) * 0.35f;
    if (y >= 14) return px(T::HearthFront, x, y, 2) < 0.5f ? rgb(0xff7a1a) : rgb(0x8a2a10);
    if (flame > 0.55f) return rgb(0xffe08a);
    if (flame > 0.3f) return rgb(0xffa030);
    if (flame > 0.1f) return rgb(0xd8501a);
    return rgb(0x1a1210);
}
RGBA hearthTop(int x, int y) {
    if (x >= 4 && x <= 11 && y >= 4 && y <= 11) {
        if (x % 3 == 0 || y % 3 == 0) return rgb(0x2b2622); // grate
        return px(T::HearthTop, x, y) < 0.5f ? rgb(0xff8a2a) : rgb(0xc84a16);
    }
    return rubble(x, y);
}
RGBA doorPlanks(int x, int y, int tile) {
    if (x == 0 || x == 15) return rgb(0x5a3a22);
    RGBA base = mix(rgb(0xa06a3c), rgb(0xb47a46), px(tile, x / 4, 0));
    if (x % 4 == 0) base = rgb(0x7a5030);
    return shade(base, 0.94f + px(tile, x, y) * 0.08f);
}
RGBA doorLo(int x, int y) {
    if (y == 15 || y == 7) return rgb(0x5a3a22); // rail
    if (x >= 11 && x <= 12 && y >= 1 && y <= 2) return rgb(0xe0b04a); // latch
    return doorPlanks(x, y, T::DoorLo);
}
RGBA doorHi(int x, int y) {
    if (y == 0 || y == 9) return rgb(0x5a3a22);
    if (x >= 4 && x <= 11 && y >= 2 && y <= 7) { // small leaded window
        if (x == 4 || x == 11 || y == 2 || y == 7 || x == 8 || y == 5) return rgb(0x3b2a1e);
        return (x + y) % 5 == 0 ? rgb(0xe8f6ff) : rgb(0xa8d8ee);
    }
    return doorPlanks(x, y, T::DoorHi);
}

// --- Item icons (transparent background) -------------------------------------------------------
float segDist(float x, float y, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay, wx = x - ax, wy = y - ay;
    const float t = std::clamp((wx * vx + wy * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
    const float dx = wx - vx * t, dy = wy - vy * t;
    return std::sqrt(dx * dx + dy * dy);
}
RGBA handle(int x, int y) {
    const float d = segDist(x + 0.5f, y + 0.5f, 2.5f, 13.5f, 10.5f, 5.5f);
    if (d < 1.1f) return (x + y) % 4 == 0 ? rgb(0x6b4a33) : rgb(0x8a6040);
    return clear();
}
RGBA pickHead(int x, int y, RGBA head) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    // A curved head across the top of the handle.
    const float bend = (fx - 10.5f) * (fx - 10.5f) * 0.06f;
    if (segDist(fx, fy + bend, 5.5f, 2.0f, 14.5f, 11.0f) < 1.25f && (fx - 10.5f) * (fx - 10.5f) + (fy - 5.5f) * (fy - 5.5f) < 6.6f * 6.6f)
        return shade(head, 0.85f + 0.3f * ((fy < fx - 4) ? 1.0f : 0.5f));
    return handle(x, y);
}
RGBA axeHead(int x, int y, RGBA head) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    const float dx = fx - 10.0f, dy = fy - 4.5f;
    if (dx * dx + dy * dy < 16.0f && fx + fy > 13.5f && fx - fy > 3.0f) return shade(head, fx > 12.0f ? 1.15f : 0.9f);
    return handle(x, y);
}
RGBA twigPick(int x, int y) { return pickHead(x, y, rgb(0xb08a5a)); }
RGBA slatePick(int x, int y) { return pickHead(x, y, rgb(0x9a97ae)); }
RGBA amberPick(int x, int y) { return pickHead(x, y, rgb(0xf2a93a)); }
RGBA twigAxe(int x, int y) { return axeHead(x, y, rgb(0xb08a5a)); }
RGBA slateAxe(int x, int y) { return axeHead(x, y, rgb(0x9a97ae)); }
RGBA amberAxe(int x, int y) { return axeHead(x, y, rgb(0xf2a93a)); }
RGBA twig(int x, int y) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    if (segDist(fx, fy, 3, 13, 12, 3) < 0.9f || segDist(fx, fy, 7.5f, 8, 11, 9) < 0.7f) return rgb(0x7a5638);
    if (segDist(fx, fy, 11.5f, 9.2f, 13.5f, 10.5f) < 1.1f) return rgb(0x5fae55); // a leaf
    return clear();
}
RGBA amber(int x, int y) {
    const float dx = (x - 7.5f) / 5.5f, dy = (y - 8.0f) / 6.5f;
    const float d = std::fabs(dx) + std::fabs(dy) * 0.8f + dx * dx * 0.3f;
    if (d > 1.0f) return clear();
    if (x - y > -2 && x - y < 1 && d < 0.7f) return rgb(0xfff0b0);
    return mix(rgb(0xffc24a), rgb(0xc86a14), d);
}
RGBA meat(int x, int y, RGBA flesh, RGBA rim) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    if (segDist(fx, fy, 3, 13, 6.5f, 9.5f) < 1.0f || (fx - 2.5f) * (fx - 2.5f) + (fy - 13.5f) * (fy - 13.5f) < 2.2f) return rgb(0xf2ead8);
    const float dx = (fx - 9.5f) / 5.0f, dy = (fy - 6.5f) / 4.2f;
    const float d = dx * dx + dy * dy;
    if (d < 0.6f) return shade(flesh, 0.95f + px(T::Wildmeat, x, y) * 0.12f);
    if (d < 1.0f) return rim;
    return clear();
}
RGBA wildmeat(int x, int y) { return meat(x, y, rgb(0xe06a6a), rgb(0xf3c0b0)); }
RGBA roastmeat(int x, int y) { return meat(x, y, rgb(0x9a5428), rgb(0x6e3818)); }
RGBA gleamberry(int x, int y) {
    const float c[3][2] = {{6.0f, 10.0f}, {10.5f, 10.5f}, {8.3f, 6.5f}};
    for (const auto& b : c) {
        const float dx = x + 0.5f - b[0], dy = y + 0.5f - b[1];
        const float d = dx * dx + dy * dy;
        if (d < 1.2f && dx < 0 && dy < 0) return rgb(0xe6fffb);
        if (d < 5.2f) return mix(rgb(0x5ff0e0), rgb(0x2a8fb8), d / 5.2f);
    }
    if (segDist(x + 0.5f, y + 0.5f, 8.5f, 4.5f, 11.5f, 2.0f) < 1.0f) return rgb(0x4f9a52);
    return clear();
}
RGBA fleece(int x, int y) {
    const float c[5][2] = {{5, 9}, {9, 7}, {11.5f, 10}, {7.5f, 11.5f}, {4, 6.5f}};
    float best = 9;
    for (const auto& b : c) best = std::min(best, ((x + 0.5f - b[0]) * (x + 0.5f - b[0]) + (y + 0.5f - b[1]) * (y + 0.5f - b[1])) / 9.0f);
    if (best > 1.0f) return clear();
    return shade(rgb(0xf4ecd8), 1.0f - best * 0.2f - px(T::Fleece, x, y) * 0.06f);
}
RGBA feather(int x, int y) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    if (segDist(fx, fy, 3, 14, 12.5f, 2.5f) < 0.6f) return rgb(0xf2f0e8);
    const float d = segDist(fx, fy, 5.5f, 10.5f, 12.5f, 2.5f);
    if (d < 2.4f - std::fabs(fy - 6.5f) * 0.12f) return (x + y) % 3 == 0 ? rgb(0x2f9a8a) : rgb(0x45c0aa);
    return clear();
}
RGBA cloak(int x, int y) {
    if (y < 2) return clear();
    const float half = 2.5f + (y - 2) * 0.42f;
    if (std::fabs(x + 0.5f - 8.0f) > half || y > 14) return clear();
    if (y <= 3 && x >= 7 && x <= 8) return rgb(0x45c0aa); // clasp
    if (y <= 4) return rgb(0xd8ccb0);                     // collar
    return shade(rgb(0xece2c8), 0.9f + ((x + y / 3) % 3 == 0 ? 0.0f : 0.1f));
}
RGBA skewer(int x, int y) {
    const float fx = x + 0.5f, fy = y + 0.5f;
    for (int k = 0; k < 3; ++k) {
        const float cx = 6.0f + k * 2.8f, cy = 10.0f - k * 2.8f;
        if ((fx - cx) * (fx - cx) + (fy - cy) * (fy - cy) < 3.4f) return k == 1 ? rgb(0x47d6c0) : rgb(0x8ff7e0);
    }
    if (segDist(fx, fy, 2.5f, 13.5f, 13.5f, 2.5f) < 0.6f) return rgb(0xb08a5a);
    return clear();
}
RGBA doorItem(int x, int y) {
    if (x < 4 || x > 11 || y < 1 || y > 14) return clear();
    if (x == 4 || x == 11 || y == 1 || y == 14) return rgb(0x5a3a22);
    if (x >= 6 && x <= 9 && y >= 3 && y <= 5) return rgb(0xa8d8ee);
    if (x == 10 && y == 9) return rgb(0xe0b04a);
    return x % 2 ? rgb(0xa06a3c) : rgb(0xb47a46);
}

void paint(std::vector<unsigned char>& img, int tile, Painter p) {
    const int stride = AtlasTiles * TileSize;
    const int ox = (tile % AtlasTiles) * TileSize, oy = (tile / AtlasTiles) * TileSize;
    for (int y = 0; y < TileSize; ++y)
        for (int x = 0; x < TileSize; ++x) {
            RGBA c = p(x, y);
            unsigned char* d = &img[(static_cast<std::size_t>(oy + y) * stride + static_cast<std::size_t>(ox + x)) * 4];
            d[0] = static_cast<unsigned char>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
            d[1] = static_cast<unsigned char>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
            d[2] = static_cast<unsigned char>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
            d[3] = static_cast<unsigned char>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
}

} // namespace

std::vector<unsigned char> buildAtlas() {
    const int size = AtlasTiles * TileSize;
    std::vector<unsigned char> img(static_cast<std::size_t>(size) * size * 4, 0);
    const struct {
        int tile;
        Painter p;
    } jobs[] = {
        {T::TurfTop, turfTop}, {T::TurfSide, turfSide}, {T::Loam, loam}, {T::Slate, slate}, {T::Dune, dune},
        {T::BarkSide, barkSide}, {T::BarkTop, barkTop}, {T::Canopy, canopy}, {T::Boards, boards},
        {T::Rubble, rubble}, {T::Pane, pane}, {T::Moss, moss}, {T::CapTop, capTop}, {T::Stalk, stalk},
        {T::Lantern, lantern}, {T::FrostTop, frostTop}, {T::FrostSide, frostSide}, {T::Clay, clay},
        {T::Bluebell, bluebell}, {T::Fern, fern}, {T::Crystal, crystal}, {T::Elfbrick, elfbrick},
        {T::Sunpetal, sunpetal}, {T::Water, water}, {T::Glimmer, glimmer}, {T::Bedrock, bedrock},
        {T::Glowcap, glowcap}, {T::CapSide, capSide}, {T::StalkTop, stalkTop}, {T::LanternTop, lanternTop},
        {T::TinkerTop, tinkerTop}, {T::TinkerSide, tinkerSide}, {T::HearthFront, hearthFront}, {T::HearthTop, hearthTop},
        {T::DoorLo, doorLo}, {T::DoorHi, doorHi}, {T::Twig, twig}, {T::Amber, amber}, {T::Wildmeat, wildmeat},
        {T::Roastmeat, roastmeat}, {T::Gleamberry, gleamberry}, {T::Fleece, fleece}, {T::Feather, feather},
        {T::Cloak, cloak}, {T::Skewer, skewer}, {T::TwigPick, twigPick}, {T::SlatePick, slatePick},
        {T::AmberPick, amberPick}, {T::TwigAxe, twigAxe}, {T::SlateAxe, slateAxe}, {T::AmberAxe, amberAxe},
        {T::DoorItem, doorItem},
    };
    for (const auto& j : jobs) paint(img, j.tile, j.p);
    return img;
}

ke::Vec3 tileColor(const std::vector<unsigned char>& atlas, int tile) {
    const int stride = AtlasTiles * TileSize;
    const int ox = (tile % AtlasTiles) * TileSize, oy = (tile / AtlasTiles) * TileSize;
    double r = 0, g = 0, b = 0, n = 0;
    for (int y = 0; y < TileSize; ++y)
        for (int x = 0; x < TileSize; ++x) {
            const unsigned char* d = &atlas[(static_cast<std::size_t>(oy + y) * stride + static_cast<std::size_t>(ox + x)) * 4];
            if (d[3] < 128) continue;
            // to linear, to match how the renderer treats colours
            r += std::pow(d[0] / 255.0, 2.2);
            g += std::pow(d[1] / 255.0, 2.2);
            b += std::pow(d[2] / 255.0, 2.2);
            n += 1;
        }
    if (n == 0) return ke::Vec3(1.0f);
    return {static_cast<float>(r / n), static_cast<float>(g / n), static_cast<float>(b / n)};
}

void tileUV(int tile, ke::Vec2& uv0, ke::Vec2& uv1) {
    const float t = 1.0f / AtlasTiles;
    const float eps = t * 0.002f;
    uv0 = {(tile % AtlasTiles) * t + eps, (tile / AtlasTiles) * t + eps};
    uv1 = {uv0.x + t - 2 * eps, uv0.y + t - 2 * eps};
}

} // namespace elf
