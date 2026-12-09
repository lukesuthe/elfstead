#include "World.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "Atlas.h"

namespace elf {
using namespace ke;

const char* biomeName(Biome b) {
    switch (b) {
    case Biome::Meadow: return "Meadow";
    case Biome::Forest: return "Whisperwood";
    case Biome::Glade: return "Shroom Glade";
    case Biome::Dunes: return "Amber Dunes";
    case Biome::Peaks: return "Frostpeaks";
    case Biome::Shore: return "Shore";
    }
    return "?";
}

namespace {

int floorDiv(int a, int b) { return (a >= 0) ? a / b : -((-a + b - 1) / b); }
int floorMod(int a, int b) { return a - floorDiv(a, b) * b; }
float smoothstep(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

std::int64_t packPos(int x, int y, int z) {
    return (static_cast<std::int64_t>(x & 0xFFFFFF) << 32) | (static_cast<std::int64_t>(z & 0xFFFFFF) << 8) |
           static_cast<std::int64_t>(y & 0xFF);
}
Vec3 unpackPos(std::int64_t p) {
    auto sext = [](std::int64_t v) { return static_cast<int>((v & 0x800000) ? (v | ~0xFFFFFFLL) : v); };
    int x = sext((p >> 32) & 0xFFFFFF), z = sext((p >> 8) & 0xFFFFFF), y = static_cast<int>(p & 0xFF);
    return Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
}

bool occludes(BlockId b) {
    const BlockInfo& i = info(b);
    return i.shape == Shape::Cube && i.opaque;
}

} // namespace

World::World(Registry& reg, std::shared_ptr<Texture> atlas, std::uint32_t seed)
    : reg_(reg), atlas_(std::move(atlas)), seed_(seed), noise_(seed), caveA_(seed * 7 + 1), caveB_(seed * 13 + 5) {}

World::~World() {
    for (auto& kv : chunks_) destroyChunk(*kv.second);
}

World::Chunk* World::find(int cx, int cz) {
    auto it = chunks_.find(key(cx, cz));
    return it == chunks_.end() ? nullptr : it->second.get();
}
const World::Chunk* World::find(int cx, int cz) const {
    auto it = chunks_.find(key(cx, cz));
    return it == chunks_.end() ? nullptr : it->second.get();
}

// ---------------------------------------------------------------------------------------------
// Terrain shape
// ---------------------------------------------------------------------------------------------

World::Column World::column(int x, int z) const {
    const float fx = static_cast<float>(x), fz = static_cast<float>(z);
    const float cont = noise_.fbm2(fx / 520.0f, fz / 520.0f, 4);
    const float hills = noise_.fbm2(fx / 110.0f + 100.0f, fz / 110.0f, 4);
    const float ridge = noise_.ridged2(fx / 300.0f + 50.0f, fz / 300.0f - 70.0f, 4);
    float h = 47.0f + cont * 26.0f + hills * 9.0f;
    const float mount = smoothstep(0.45f, 0.85f, ridge) * smoothstep(-0.15f, 0.25f, cont);
    h += mount * 50.0f;
    Column c;
    c.height = std::clamp(static_cast<int>(std::floor(h)), 3, CY - 16);

    const float temp = noise_.fbm2(fx / 700.0f + 300.0f, fz / 700.0f, 3);
    const float moist = noise_.fbm2(fx / 600.0f - 200.0f, fz / 600.0f + 400.0f, 3);
    if (c.height <= SeaLevel + 1) c.biome = Biome::Shore;
    else if (c.height > 84) c.biome = Biome::Peaks;
    else if (temp > 0.18f && moist < 0.0f) c.biome = Biome::Dunes;
    else if (moist > 0.16f) c.biome = Biome::Glade;
    else if (moist > -0.06f) c.biome = Biome::Forest;
    else c.biome = Biome::Meadow;
    return c;
}

int World::terrainHeight(int x, int z) const { return column(x, z).height; }
Biome World::biomeAt(int x, int z) const { return column(x, z).biome; }

// ---------------------------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------------------------

void World::generate(Chunk& c) {
    c.blocks.assign(static_cast<std::size_t>(CX) * CY * CZ, B::Air);
    const int ox = c.cx * CX, oz = c.cz * CZ;
    constexpr int M = 3; // margin so trees rooted in neighbouring chunks spill into this one
    constexpr int W = CX + 2 * M;
    std::vector<Column> cols(static_cast<std::size_t>(W) * W);
    for (int z = -M; z < CZ + M; ++z)
        for (int x = -M; x < CX + M; ++x) cols[static_cast<std::size_t>(z + M) * W + (x + M)] = column(ox + x, oz + z);
    auto col = [&](int x, int z) -> const Column& { return cols[static_cast<std::size_t>(z + M) * W + (x + M)]; };

    // Base terrain, water, caves, ground plants.
    for (int z = 0; z < CZ; ++z)
        for (int x = 0; x < CX; ++x) {
            const int wx = ox + x, wz = oz + z;
            const Column& cl = col(x, z);
            const int h = cl.height;
            const bool underwater = h < SeaLevel;
            for (int y = 0; y < CY; ++y) {
                BlockId b = B::Air;
                if (y == 0) b = B::Bedrock;
                else if (y < h - 4) b = (y < 38 && rand3(wx, y, wz, seed_ + 3) < 0.006f) ? B::Glimmer : B::Slate;
                else if (y < h) {
                    switch (cl.biome) {
                    case Biome::Dunes: b = (y < h - 2) ? B::Clay : B::Dune; break;
                    case Biome::Shore: b = B::Dune; break;
                    case Biome::Peaks: b = B::Slate; break;
                    default: b = B::Loam; break;
                    }
                } else if (y == h) {
                    switch (cl.biome) {
                    case Biome::Meadow:
                    case Biome::Forest: b = B::Turf; break;
                    case Biome::Glade: b = B::Moss; break;
                    case Biome::Dunes: b = B::Dune; break;
                    case Biome::Shore:
                        b = underwater && h < SeaLevel - 3 && noise_.noise2(wx * 0.08f, wz * 0.08f) > 0.2f ? B::Clay : B::Dune;
                        break;
                    case Biome::Peaks: b = h > 92 ? B::Frost : (h > 88 ? B::Frost : B::Slate); break;
                    }
                } else if (y <= SeaLevel) {
                    b = B::Water;
                }
                c.at(x, y, z) = b;
            }

            // Spaghetti caves: carve where two 3D noise fields are both near zero.
            const int top = underwater ? h - 6 : h;
            for (int y = 1; y < top; ++y) {
                const float fx = static_cast<float>(wx), fy = static_cast<float>(y), fz = static_cast<float>(wz);
                const float a = caveA_.noise3(fx / 38.0f, fy / 24.0f, fz / 38.0f);
                const float bb = caveB_.noise3(fx / 38.0f, fy / 24.0f, fz / 38.0f);
                const float widen = y < 24 ? 0.022f : 0.014f;
                if (a * a + bb * bb < widen) c.at(x, y, z) = B::Air;
            }
            // Glowing crystals on cave floors deep down.
            for (int y = 2; y < std::min(34, h - 6); ++y)
                if (c.at(x, y, z) == B::Air && c.at(x, y - 1, z) == B::Slate && rand3(wx, y, wz, seed_ + 9) < 0.04f)
                    c.at(x, y, z) = B::Crystal;

            // Ground cover.
            if (!underwater && h + 1 < CY && c.at(x, h, z) != B::Air && c.at(x, h + 1, z) == B::Air) {
                const float r = rand3(wx, h, wz, seed_ + 21);
                BlockId plant = B::Air;
                switch (cl.biome) {
                case Biome::Meadow:
                    plant = r < 0.10f ? B::Fern : r < 0.135f ? B::Bluebell : r < 0.16f ? B::Sunpetal : B::Air;
                    break;
                case Biome::Forest: plant = r < 0.14f ? B::Fern : r < 0.155f ? B::Bluebell : B::Air; break;
                case Biome::Glade: plant = r < 0.035f ? B::Glowcap : r < 0.09f ? B::Fern : B::Air; break;
                case Biome::Dunes: plant = r < 0.004f ? B::Fern : B::Air; break;
                default: break;
                }
                if (plant != B::Air) c.at(x, h + 1, z) = plant;
            }
        }

    // Trees and giant mushrooms, possibly rooted in a neighbour's margin.
    auto put = [&](int lx, int y, int lz, BlockId b, bool overwriteSolid) {
        if (lx < 0 || lx >= CX || lz < 0 || lz >= CZ || y <= 0 || y >= CY) return;
        BlockId& cur = c.at(lx, y, lz);
        const BlockInfo& ci = info(cur);
        if (cur == B::Air || ci.shape == Shape::Cross || (overwriteSolid && cur != B::Bedrock)) cur = b;
    };
    for (int z = -M; z < CZ + M; ++z)
        for (int x = -M; x < CX + M; ++x) {
            const int wx = ox + x, wz = oz + z;
            const Column& cl = col(x, z);
            const int h = cl.height;
            if (h <= SeaLevel || h > CY - 20) continue;
            const float r = rand3(wx, 7, wz, seed_ + 77);
            const float r2 = rand3(wx, 8, wz, seed_ + 78);
            float chance = 0;
            switch (cl.biome) {
            case Biome::Forest: chance = 0.032f; break;
            case Biome::Meadow: chance = 0.005f; break;
            case Biome::Glade: chance = 0.010f; break;
            case Biome::Peaks: chance = h < 100 ? 0.008f : 0.0f; break;
            default: break;
            }
            if (r >= chance) continue;
            // Skip if the ground isn't natural surface (e.g. a cave opened the top).
            if (cl.biome == Biome::Glade) {
                // Giant mushroom: a stalk and a broad violet cap.
                const int stalkH = 4 + static_cast<int>(r2 * 4);
                for (int y = 1; y <= stalkH; ++y) put(x, h + y, z, B::Stalk, true);
                const int capY = h + stalkH;
                for (int dy = 0; dy <= 2; ++dy) {
                    const int rad = dy == 0 ? 3 : (dy == 1 ? 3 : 2);
                    for (int dz = -rad; dz <= rad; ++dz)
                        for (int dx = -rad; dx <= rad; ++dx) {
                            if (dx * dx + dz * dz > rad * rad + 1) continue;
                            if (dy == 0 && dx * dx + dz * dz < (rad - 1) * (rad - 1)) continue; // hollow underside
                            put(x + dx, capY + dy, z + dz, B::Capshroom, false);
                        }
                }
            } else {
                const bool great = r2 > 0.88f;
                const int trunk = great ? 7 + static_cast<int>(r2 * 30) % 3 : 4 + static_cast<int>(r2 * 9) % 3;
                const int crownR = great ? 3 : 2;
                const int top = h + trunk;
                for (int y = 1; y <= trunk; ++y) put(x, h + y, z, B::Barkwood, true);
                for (int dy = -crownR; dy <= crownR; ++dy) {
                    int rad = crownR - (dy > 0 ? dy : 0) + (dy < -1 ? 0 : 0);
                    if (cl.biome == Biome::Peaks) rad = std::max(1, (crownR - (dy + crownR) / 2)); // conical
                    for (int dz = -rad; dz <= rad; ++dz)
                        for (int dx = -rad; dx <= rad; ++dx) {
                            const int d2 = dx * dx + dz * dz + dy * dy;
                            if (d2 > rad * rad + crownR) continue;
                            if (rand3(wx + dx, top + dy, wz + dz, seed_ + 5) < 0.12f && d2 >= rad * rad) continue; // ragged edge
                            put(x + dx, top + dy + 1, z + dz, B::Canopy, false);
                        }
                }
                put(x, top + 1, z, B::Canopy, false);
            }
        }

    // Player edits always win.
    auto e = edits_.find(key(c.cx, c.cz));
    if (e != edits_.end())
        for (const auto& kv : e->second) c.blocks[static_cast<std::size_t>(kv.first)] = kv.second;
    c.dirty = true;
}

// ---------------------------------------------------------------------------------------------
// Meshing
// ---------------------------------------------------------------------------------------------

void World::buildMesh(Chunk& c) {
    // Padded copy of this chunk plus a one-block border from its neighbours.
    constexpr int PX = CX + 2, PZ = CZ + 2;
    std::vector<BlockId> pad(static_cast<std::size_t>(PX) * PZ * CY, B::Air);
    auto P = [&](int x, int y, int z) -> BlockId& { return pad[(static_cast<std::size_t>(y) * PZ + (z + 1)) * PX + (x + 1)]; };
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const Chunk* n = (dx == 0 && dz == 0) ? &c : find(c.cx + dx, c.cz + dz);
            if (!n) continue;
            const int x0 = dx < 0 ? CX - 1 : 0, x1 = dx > 0 ? 0 : CX - 1;
            const int z0 = dz < 0 ? CZ - 1 : 0, z1 = dz > 0 ? 0 : CZ - 1;
            for (int y = 0; y < CY; ++y)
                for (int z = z0; z <= z1; ++z)
                    for (int x = x0; x <= x1; ++x) P(x + dx * CX, y, z + dz * CZ) = n->at(x, y, z);
        }
    auto get = [&](int x, int y, int z) -> BlockId {
        if (y < 0) return B::Bedrock;
        if (y >= CY) return B::Air;
        return P(x, y, z);
    };

    std::vector<Vertex> sv, wv;
    std::vector<std::uint32_t> si, wi;
    sv.reserve(8192);
    si.reserve(12288);

    static const int N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const int U[6][3] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
    static const int Wd[6][3] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
    static const float su[4] = {-1, 1, 1, -1}, sw[4] = {-1, -1, 1, 1};
    static const float aoLevel[4] = {0.42f, 0.62f, 0.8f, 1.0f};

    auto emitQuad = [](std::vector<Vertex>& vs, std::vector<std::uint32_t>& is, const Vertex q[4], bool flip) {
        const std::uint32_t base = static_cast<std::uint32_t>(vs.size());
        for (int k = 0; k < 4; ++k) vs.push_back(q[k]);
        if (!flip) is.insert(is.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        else is.insert(is.end(), {base, base + 1, base + 3, base + 1, base + 2, base + 3});
    };

    for (int y = 0; y < CY; ++y)
        for (int z = 0; z < CZ; ++z)
            for (int x = 0; x < CX; ++x) {
                const BlockId b = P(x, y, z);
                if (b == B::Air) continue;
                const BlockInfo& bi = info(b);
                const Vec3 center(x + 0.5f, y + 0.5f, z + 0.5f);

                if (bi.shape == Shape::Cube) {
                    for (int f = 0; f < 6; ++f) {
                        const BlockId nb = get(x + N[f][0], y + N[f][1], z + N[f][2]);
                        const BlockInfo& ni = info(nb);
                        if (ni.shape == Shape::Cube && ni.opaque) continue;
                        if (nb == b && !bi.opaque) continue; // glass/leaves/crystal merge with themselves
                        const int tile = f == 2 ? bi.tileTop : (f == 3 ? bi.tileBottom : bi.tileSide);
                        Vec2 uv0, uv1;
                        tileUV(tile, uv0, uv1);
                        const Vec3 n(static_cast<float>(N[f][0]), static_cast<float>(N[f][1]), static_cast<float>(N[f][2]));
                        const Vec3 u(static_cast<float>(U[f][0]), static_cast<float>(U[f][1]), static_cast<float>(U[f][2]));
                        const Vec3 w(static_cast<float>(Wd[f][0]), static_cast<float>(Wd[f][1]), static_cast<float>(Wd[f][2]));
                        Vertex q[4];
                        int ao[4];
                        for (int k = 0; k < 4; ++k) {
                            // Ambient occlusion from the three blocks touching this corner in front of the face.
                            const int fx = x + N[f][0], fy = y + N[f][1], fz = z + N[f][2];
                            const int ux = static_cast<int>(su[k]) * U[f][0], uy = static_cast<int>(su[k]) * U[f][1], uz = static_cast<int>(su[k]) * U[f][2];
                            const int wx = static_cast<int>(sw[k]) * Wd[f][0], wy = static_cast<int>(sw[k]) * Wd[f][1], wz = static_cast<int>(sw[k]) * Wd[f][2];
                            const bool s1 = occludes(get(fx + ux, fy + uy, fz + uz));
                            const bool s2 = occludes(get(fx + wx, fy + wy, fz + wz));
                            const bool cr = occludes(get(fx + ux + wx, fy + uy + wy, fz + uz + wz));
                            ao[k] = (s1 && s2) ? 0 : 3 - (static_cast<int>(s1) + static_cast<int>(s2) + static_cast<int>(cr));
                            Vertex& v = q[k];
                            v.position = center + (n + u * su[k] + w * sw[k]) * 0.5f;
                            v.normal = n;
                            v.uv = {su[k] < 0 ? uv0.x : uv1.x, sw[k] > 0 ? uv0.y : uv1.y};
                            const float a = bi.glow > 0.5f ? 1.0f : aoLevel[ao[k]];
                            v.color = Vec3(a);
                            v.glow = bi.glow;
                        }
                        emitQuad(sv, si, q, ao[0] + ao[2] < ao[1] + ao[3]);
                    }
                } else if (bi.shape == Shape::Cross) {
                    Vec2 uv0, uv1;
                    tileUV(bi.tileSide, uv0, uv1);
                    const float i = 0.15f, o = 0.85f, h = b == B::Fern ? 0.9f : 0.8f;
                    const float tint = 0.9f + rand3(c.cx * CX + x, y, c.cz * CZ + z, 99) * 0.2f;
                    const Vec3 diag[2][2] = {{{i, 0, i}, {o, 0, o}}, {{i, 0, o}, {o, 0, i}}};
                    for (int d = 0; d < 2; ++d)
                        for (int side = 0; side < 2; ++side) {
                            Vec3 a = diag[d][side], bpt = diag[d][1 - side];
                            Vertex q[4];
                            const Vec3 base(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                            q[0].position = base + a;
                            q[1].position = base + bpt;
                            q[2].position = base + bpt + Vec3(0, h, 0);
                            q[3].position = base + a + Vec3(0, h, 0);
                            q[0].uv = {uv0.x, uv1.y};
                            q[1].uv = {uv1.x, uv1.y};
                            q[2].uv = {uv1.x, uv0.y};
                            q[3].uv = {uv0.x, uv0.y};
                            for (Vertex& v : q) {
                                v.normal = Vec3(0, 1, 0); // light plants like the ground they stand on
                                v.color = Vec3(tint);
                                v.glow = bi.glow;
                            }
                            emitQuad(sv, si, q, false);
                        }
                } else if (bi.shape == Shape::Door) {
                    Vec3 lo, hi;
                    blockBox(b, lo, hi);
                    Vec2 uv0, uv1;
                    tileUV(bi.tileSide, uv0, uv1);
                    const Vec3 base(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                    const Vec3 mid = (lo + hi) * 0.5f, half = (hi - lo) * 0.5f;
                    for (int f = 0; f < 6; ++f) {
                        const Vec3 n(static_cast<float>(N[f][0]), static_cast<float>(N[f][1]), static_cast<float>(N[f][2]));
                        const Vec3 u(static_cast<float>(U[f][0]), static_cast<float>(U[f][1]), static_cast<float>(U[f][2]));
                        const Vec3 w(static_cast<float>(Wd[f][0]), static_cast<float>(Wd[f][1]), static_cast<float>(Wd[f][2]));
                        // Faces flush with the cell's side are hidden by an opaque neighbour.
                        const float faceAt = dot(mid + n * half, n);
                        const bool flush = dot(n, Vec3(1.0f)) > 0 ? faceAt > 0.999f : faceAt > -0.001f;
                        if (flush && occludes(get(x + N[f][0], y + N[f][1], z + N[f][2])))
                            continue;
                        Vertex q[4];
                        for (int k = 0; k < 4; ++k) {
                            const Vec3 local = mid + (n + u * su[k] + w * sw[k]) * half;
                            float fu = dot(local, u), fw = dot(local, w);
                            if (U[f][0] + U[f][1] + U[f][2] < 0) fu += 1.0f;
                            if (Wd[f][0] + Wd[f][1] + Wd[f][2] < 0) fw += 1.0f;
                            q[k].position = base + local;
                            q[k].normal = n;
                            q[k].uv = {uv0.x + (uv1.x - uv0.x) * fu, uv0.y + (uv1.y - uv0.y) * (1.0f - fw)};
                            q[k].color = Vec3(0.92f);
                        }
                        emitQuad(sv, si, q, false);
                    }
                } else if (bi.shape == Shape::Liquid) {
                    const int level = liquidLevel(b);
                    const bool waterAbove = isLiquid(get(x, y + 1, z));
                    const float top = waterAbove ? 1.0f : 0.88f * (1.0f - level / (MaxFlow + 1.0f));
                    Vec2 uv0, uv1;
                    tileUV(T::Water, uv0, uv1);
                    for (int f = 0; f < 6; ++f) {
                        const BlockId nb = get(x + N[f][0], y + N[f][1], z + N[f][2]);
                        if (isLiquid(nb)) continue;
                        const BlockInfo& ni = info(nb);
                        if (ni.shape == Shape::Cube && ni.opaque && f != 2) continue;
                        if (f == 2 && ni.shape == Shape::Cube && ni.opaque) continue;
                        const Vec3 n(static_cast<float>(N[f][0]), static_cast<float>(N[f][1]), static_cast<float>(N[f][2]));
                        const Vec3 u(static_cast<float>(U[f][0]), static_cast<float>(U[f][1]), static_cast<float>(U[f][2]));
                        const Vec3 w(static_cast<float>(Wd[f][0]), static_cast<float>(Wd[f][1]), static_cast<float>(Wd[f][2]));
                        Vertex q[4];
                        for (int k = 0; k < 4; ++k) {
                            Vec3 p = center + (n + u * su[k] + w * sw[k]) * 0.5f;
                            if (p.y > y + 0.99f) p.y = y + top;
                            q[k].position = p;
                            q[k].normal = n;
                            q[k].uv = {su[k] < 0 ? uv0.x : uv1.x, sw[k] > 0 ? uv0.y : uv1.y};
                        }
                        emitQuad(wv, wi, q, false);
                        if (f == 2) { // the surface is visible from below too
                            Vertex r[4] = {q[3], q[2], q[1], q[0]};
                            for (Vertex& v : r) v.normal = Vec3(0, -1, 0);
                            emitQuad(wv, wi, r, false);
                        }
                    }
                }
            }

    // Replace the chunk's meshes.
    const Vec3 origin(static_cast<float>(c.cx * CX), 0, static_cast<float>(c.cz * CZ));
    auto ensure = [&](Entity& e, bool water) {
        if (e == NullEntity) {
            e = reg_.create();
            reg_.add<Transform>(e).position = origin;
            MeshRenderer& mr = reg_.add<MeshRenderer>(e);
            mr.material.texture = atlas_;
            mr.material.albedo = Vec3(1.0f);
            mr.material.specular = water ? 0.7f : 0.05f;
            mr.material.shininess = water ? 90.0f : 8.0f;
            if (water) {
                mr.material.opacity = 0.68f;
                mr.castsShadow = false;
            }
        }
        return &reg_.get<MeshRenderer>(e);
    };
    if (!si.empty()) ensure(c.solid, false)->mesh = std::make_shared<Mesh>(sv, si);
    else if (c.solid != NullEntity) reg_.get<MeshRenderer>(c.solid).mesh.reset();
    if (!wi.empty()) ensure(c.water, true)->mesh = std::make_shared<Mesh>(wv, wi);
    else if (c.water != NullEntity) reg_.get<MeshRenderer>(c.water).mesh.reset();
    c.dirty = false;
}

void World::destroyChunk(Chunk& c) {
    if (c.solid != NullEntity) reg_.destroy(c.solid);
    if (c.water != NullEntity) reg_.destroy(c.water);
    c.solid = c.water = NullEntity;
}

// ---------------------------------------------------------------------------------------------
// Streaming
// ---------------------------------------------------------------------------------------------

void World::update(const Vec3& center, float budgetMs) {
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    auto elapsedMs = [&] { return std::chrono::duration<float, std::milli>(clock::now() - start).count(); };

    const int pcx = floorDiv(static_cast<int>(std::floor(center.x)), CX);
    const int pcz = floorDiv(static_cast<int>(std::floor(center.z)), CZ);

    // Unload far chunks.
    const int unloadR = viewRadius + 3;
    for (auto it = chunks_.begin(); it != chunks_.end();) {
        Chunk& c = *it->second;
        if (std::abs(c.cx - pcx) > unloadR || std::abs(c.cz - pcz) > unloadR) {
            destroyChunk(c);
            it = chunks_.erase(it);
        } else {
            ++it;
        }
    }

    if (ringRadius_ != viewRadius) {
        ring_.clear();
        const int r = viewRadius + 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if (dx * dx + dz * dz <= r * r + r) ring_.push_back({dx, dz});
        std::sort(ring_.begin(), ring_.end(), [](auto a, auto b) {
            return a.first * a.first + a.second * a.second < b.first * b.first + b.second * b.second;
        });
        ringRadius_ = viewRadius;
    }

    const int meshR2 = viewRadius * viewRadius + viewRadius;
    for (const auto& off : ring_) {
        if (elapsedMs() > budgetMs) break;
        const int cx = pcx + off.first, cz = pcz + off.second;
        // Generate this chunk and its neighbours first, then mesh it.
        // Chunks in the outer ring are only generated (they border meshed chunks), not meshed.
        const bool meshable = off.first * off.first + off.second * off.second <= meshR2;
        bool skip = false;
        for (int dz = -1; dz <= 1 && !skip; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!meshable && (dx != 0 || dz != 0)) continue;
                const int ncx = cx + dx, ncz = cz + dz;
                if (find(ncx, ncz)) continue;
                auto ch = std::make_unique<Chunk>();
                ch->cx = ncx;
                ch->cz = ncz;
                generate(*ch);
                chunks_[key(ncx, ncz)] = std::move(ch);
                if (elapsedMs() > budgetMs) {
                    skip = true;
                    break;
                }
            }
        if (skip || !meshable) continue;
        Chunk* c = find(cx, cz);
        if (c && c->dirty) buildMesh(*c);
    }
}

bool World::ready(const Vec3& center, int radius) const {
    const int pcx = floorDiv(static_cast<int>(std::floor(center.x)), CX);
    const int pcz = floorDiv(static_cast<int>(std::floor(center.z)), CZ);
    for (int dz = -radius; dz <= radius; ++dz)
        for (int dx = -radius; dx <= radius; ++dx) {
            const Chunk* c = find(pcx + dx, pcz + dz);
            if (!c || c->dirty) return false;
        }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Block access
// ---------------------------------------------------------------------------------------------

BlockId World::get(int x, int y, int z) const {
    if (y < 0 || y >= CY) return B::Air;
    const Chunk* c = find(floorDiv(x, CX), floorDiv(z, CZ));
    if (!c) return B::Air;
    return c->at(floorMod(x, CX), y, floorMod(z, CZ));
}

bool World::isLoaded(int x, int z) const { return find(floorDiv(x, CX), floorDiv(z, CZ)) != nullptr; }

bool World::solidAt(int x, int y, int z) const {
    if (y < 0) return true;
    if (y >= CY) return false;
    const Chunk* c = find(floorDiv(x, CX), floorDiv(z, CZ));
    if (!c) return true;
    return info(c->at(floorMod(x, CX), y, floorMod(z, CZ))).solid;
}

bool World::set(int x, int y, int z, BlockId b) {
    if (y <= 0 || y >= CY) return false;
    const int cx = floorDiv(x, CX), cz = floorDiv(z, CZ);
    Chunk* c = find(cx, cz);
    if (!c) return false;
    const int lx = floorMod(x, CX), lz = floorMod(z, CZ);
    BlockId& cur = c->at(lx, y, lz);
    if (cur == b) return false;
    if (isLightBlock(cur)) lanterns_.erase(packPos(x, y, z));
    cur = b;
    if (isLightBlock(b)) lanterns_.insert(packPos(x, y, z));
    edits_[key(cx, cz)][(y * CZ + lz) * CX + lx] = b;
    markDirtyAround(x, y, z);
    wakeFluids(x, y, z);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Flowing water
// ---------------------------------------------------------------------------------------------

void World::wakeFluids(int x, int y, int z) {
    static const int D[7][3] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& d : D) {
        const int px = x + d[0], py = y + d[1], pz = z + d[2];
        if (py <= 0 || py >= CY || !isLiquid(get(px, py, pz))) continue;
        if (fluidQueued_.insert(packPos(px, py, pz)).second) fluidQueue_.push_back({px, py, pz});
    }
}

void World::updateFluid(int x, int y, int z) {
    static const int H[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    const BlockId b = get(x, y, z);
    int level = liquidLevel(b);
    if (level < 0) return;
    if (level > 0) {
        // Flowing water needs water above it or a deeper neighbour; otherwise it shrinks away.
        int want = MaxFlow + 1;
        if (isLiquid(get(x, y + 1, z))) {
            want = 1;
        } else {
            for (const auto& d : H) {
                const int nl = liquidLevel(get(x + d[0], y, z + d[1]));
                if (nl >= 0) want = std::min(want, nl + 1);
            }
        }
        if (want > MaxFlow) {
            set(x, y, z, B::Air);
            return;
        }
        if (want != level) {
            set(x, y, z, flowBlock(want));
            level = want;
        }
    }
    // Fall first; spread sideways only when resting on something.
    const BlockId below = get(x, y - 1, z);
    if (y > 1 && replaceable(below)) {
        if (!isLiquid(below)) set(x, y - 1, z, B::Flow1);
        return;
    }
    if (level >= MaxFlow) return;
    for (const auto& d : H) {
        const int nx = x + d[0], nz = z + d[1];
        if (!isLoaded(nx, nz)) continue;
        const BlockId n = get(nx, y, nz);
        if (!replaceable(n)) continue;
        const int nl = liquidLevel(n);
        if (nl < 0 || nl > level + 1) set(nx, y, nz, flowBlock(level + 1));
    }
}

void World::tickFluids(int maxUpdates) {
    std::vector<std::array<int, 3>> work;
    work.swap(fluidQueue_);
    for (const auto& p : work) fluidQueued_.erase(packPos(p[0], p[1], p[2]));
    int done = 0;
    for (std::size_t i = 0; i < work.size(); ++i) {
        if (done >= maxUpdates) { // leave the rest for next time
            for (std::size_t j = i; j < work.size(); ++j)
                if (fluidQueued_.insert(packPos(work[j][0], work[j][1], work[j][2])).second) fluidQueue_.push_back(work[j]);
            break;
        }
        if (!isLoaded(work[i][0], work[i][2])) continue;
        updateFluid(work[i][0], work[i][1], work[i][2]);
        ++done;
    }
}

bool World::blockNear(const Vec3& c, int r, BlockId b) const {
    const int cx = static_cast<int>(std::floor(c.x)), cy = static_cast<int>(std::floor(c.y)), cz = static_cast<int>(std::floor(c.z));
    for (int y = cy - r; y <= cy + r; ++y)
        for (int z = cz - r; z <= cz + r; ++z)
            for (int x = cx - r; x <= cx + r; ++x)
                if (get(x, y, z) == b) return true;
    return false;
}

void World::markDirtyAround(int x, int, int z) {
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            if (Chunk* c = find(floorDiv(x + dx, CX), floorDiv(z + dz, CZ))) c->dirty = true;
}

std::size_t World::editCount() const {
    std::size_t n = 0;
    for (const auto& kv : edits_) n += kv.second.size();
    return n;
}

std::vector<Vec3> World::lanternsNear(const Vec3& center, float radius, std::size_t max) const {
    std::vector<std::pair<float, Vec3>> found;
    for (std::int64_t p : lanterns_) {
        Vec3 v = unpackPos(p) + Vec3(0.5f);
        float d = lengthSq(v - center);
        if (d <= radius * radius) found.push_back({d, v});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < found.size() && i < max; ++i) out.push_back(found[i].second);
    return out;
}

// Amanatides & Woo voxel traversal.
RayHit World::raycast(const Vec3& origin, const Vec3& dirIn, float maxDistance) const {
    RayHit hit;
    const Vec3 dir = normalize(dirIn);
    int x = static_cast<int>(std::floor(origin.x)), y = static_cast<int>(std::floor(origin.y)), z = static_cast<int>(std::floor(origin.z));
    const int sx = dir.x > 0 ? 1 : -1, sy = dir.y > 0 ? 1 : -1, sz = dir.z > 0 ? 1 : -1;
    auto boundary = [](float o, float d, int cell) {
        if (std::fabs(d) < 1e-9f) return 1e30f;
        float next = d > 0 ? static_cast<float>(cell + 1) : static_cast<float>(cell);
        return (next - o) / d;
    };
    float tx = boundary(origin.x, dir.x, x), ty = boundary(origin.y, dir.y, y), tz = boundary(origin.z, dir.z, z);
    const float dx = std::fabs(dir.x) > 1e-9f ? std::fabs(1.0f / dir.x) : 1e30f;
    const float dy = std::fabs(dir.y) > 1e-9f ? std::fabs(1.0f / dir.y) : 1e30f;
    const float dz = std::fabs(dir.z) > 1e-9f ? std::fabs(1.0f / dir.z) : 1e30f;
    int nx = 0, ny = 0, nz = 0;
    float t = 0;
    while (t <= maxDistance) {
        const BlockId b = get(x, y, z);
        if (b != B::Air && !isLiquid(b)) {
            hit.hit = true;
            hit.x = x; hit.y = y; hit.z = z;
            hit.nx = nx; hit.ny = ny; hit.nz = nz;
            hit.block = b;
            hit.distance = t;
            return hit;
        }
        if (tx < ty && tx < tz) {
            x += sx; t = tx; tx += dx; nx = -sx; ny = 0; nz = 0;
        } else if (ty < tz) {
            y += sy; t = ty; ty += dy; nx = 0; ny = -sy; nz = 0;
        } else {
            z += sz; t = tz; tz += dz; nx = 0; ny = 0; nz = -sz;
        }
    }
    return hit;
}

// ---------------------------------------------------------------------------------------------
// Save / load
// ---------------------------------------------------------------------------------------------

namespace {
const char kMagic[4] = {'E', 'L', 'F', 'S'};
constexpr std::uint32_t kVersion = 2; // 2 adds a block of game data (inventory, stats) at the end
}

bool World::save(const std::string& path, const SaveHeader& h) const {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(kMagic, 1, 4, f);
    std::fwrite(&kVersion, sizeof kVersion, 1, f);
    std::fwrite(&seed_, sizeof seed_, 1, f);
    const float hdr[6] = {h.playerPos.x, h.playerPos.y, h.playerPos.z, h.yaw, h.pitch, h.timeOfDay};
    std::fwrite(hdr, sizeof(float), 6, f);
    const std::uint64_t n = editCount();
    std::fwrite(&n, sizeof n, 1, f);
    for (const auto& ck : edits_) {
        const int cx = static_cast<int>(ck.first >> 32);
        const int cz = static_cast<int>(static_cast<std::int32_t>(ck.first & 0xFFFFFFFF));
        for (const auto& e : ck.second) {
            const int lx = e.first % CX, lz = (e.first / CX) % CZ, y = e.first / (CX * CZ);
            const std::int32_t rec[3] = {cx * CX + lx, y, cz * CZ + lz};
            std::fwrite(rec, sizeof(std::int32_t), 3, f);
            std::fwrite(&e.second, 1, 1, f);
        }
    }
    const std::uint32_t extra = static_cast<std::uint32_t>(h.game.size());
    std::fwrite(&extra, sizeof extra, 1, f);
    if (extra) std::fwrite(h.game.data(), 1, extra, f);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

World::SaveHeader World::load(const std::string& path) {
    SaveHeader h;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return h;
    char magic[4];
    std::uint32_t version = 0, seed = 0;
    float hdr[6];
    std::uint64_t n = 0;
    if (std::fread(magic, 1, 4, f) != 4 || std::memcmp(magic, kMagic, 4) != 0 || std::fread(&version, sizeof version, 1, f) != 1 ||
        version < 1 || version > kVersion || std::fread(&seed, sizeof seed, 1, f) != 1 || std::fread(hdr, sizeof(float), 6, f) != 6 ||
        std::fread(&n, sizeof n, 1, f) != 1) {
        std::fclose(f);
        return h;
    }
    seed_ = seed;
    noise_.reseed(seed);
    caveA_.reseed(seed * 7 + 1);
    caveB_.reseed(seed * 13 + 5);
    edits_.clear();
    lanterns_.clear();
    for (std::uint64_t i = 0; i < n; ++i) {
        std::int32_t rec[3];
        BlockId b;
        if (std::fread(rec, sizeof(std::int32_t), 3, f) != 3 || std::fread(&b, 1, 1, f) != 1) break;
        const int x = rec[0], y = rec[1], z = rec[2];
        if (y <= 0 || y >= CY || b >= B::Count) continue;
        const int lx = floorMod(x, CX), lz = floorMod(z, CZ);
        edits_[key(floorDiv(x, CX), floorDiv(z, CZ))][(y * CZ + lz) * CX + lx] = b;
        if (isLightBlock(b)) lanterns_.insert(packPos(x, y, z));
    }
    std::uint32_t extra = 0;
    if (version >= 2 && std::fread(&extra, sizeof extra, 1, f) == 1 && extra < (64u << 20)) {
        h.game.resize(extra);
        if (std::fread(h.game.data(), 1, extra, f) != extra) h.game.clear();
    }
    h.version = version;
    std::fclose(f);
    h.playerPos = {hdr[0], hdr[1], hdr[2]};
    h.yaw = hdr[3];
    h.pitch = hdr[4];
    h.timeOfDay = hdr[5];
    h.valid = true;
    return h;
}

} // namespace elf
