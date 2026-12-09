// The block texture atlas, painted procedurally at startup.
#pragma once
#include <vector>

#include "kestrel/Math.h"

namespace elf {

// RGBA pixels, AtlasTiles*TileSize square, rows top to bottom.
std::vector<unsigned char> buildAtlas();

// Average (linear) colour of a tile's opaque pixels: used for particles.
ke::Vec3 tileColor(const std::vector<unsigned char>& atlas, int tile);

// Texture rectangle of a tile (uv0 = top-left corner, as uploaded).
void tileUV(int tile, ke::Vec2& uv0, ke::Vec2& uv1);

} // namespace elf
