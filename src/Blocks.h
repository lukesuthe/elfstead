// Block types and their properties.
#pragma once
#include <cstdint>

#include "kestrel/Math.h"

namespace elf {

using BlockId = std::uint8_t;

namespace B {
enum : BlockId {
    Air = 0,
    Turf,        // grassy topsoil
    Loam,        // dirt
    Slate,       // lavender-grey stone
    Dune,        // pale sand
    Barkwood,    // tree trunk
    Canopy,      // leaves
    Boards,      // planks
    Rubble,      // cobbled stone
    Pane,        // glass
    Moss,
    Capshroom,   // giant mushroom cap
    Stalk,       // giant mushroom stem
    Lantern,     // glowing block that lights its surroundings
    Frost,       // snow-covered topsoil
    Clay,
    Bluebell,    // flower (cross sprite)
    Fern,        // tall grass (cross sprite)
    Crystal,     // glowing cave crystal
    Elfbrick,    // carved stone bricks
    Sunpetal,    // flower (cross sprite)
    Water,
    Glimmer,     // stone with amber flecks
    Bedrock,     // unbreakable floor
    Glowcap,     // small glowing mushroom (cross sprite)
    Count
};
}

// Atlas tile indices (8 x 8 grid of 16 px tiles).
namespace T {
enum : int {
    TurfTop, TurfSide, Loam, Slate, Dune, BarkSide, BarkTop, Canopy,
    Boards, Rubble, Pane, Moss, CapTop, Stalk, Lantern, FrostTop,
    FrostSide, Clay, Bluebell, Fern, Crystal, Elfbrick, Sunpetal, Water,
    Glimmer, Bedrock, Glowcap, CapSide, StalkTop, LanternTop,
    Count
};
}
constexpr int AtlasTiles = 8;   // tiles per row/column
constexpr int TileSize = 16;    // pixels

enum class Shape : std::uint8_t { None, Cube, Cross, Liquid };

struct BlockInfo {
    const char* name;
    Shape shape;
    bool solid;       // blocks movement
    bool opaque;      // hides the faces of neighbours
    int tileTop, tileSide, tileBottom;
    float glow;       // self-illumination for the shader
    float hardness;   // seconds to mine; < 0 = unbreakable
    bool cutout;      // texture has transparent pixels
};

inline const BlockInfo& info(BlockId id) {
    static const BlockInfo table[B::Count] = {
        {"Air", Shape::None, false, false, 0, 0, 0, 0, 0, false},
        {"Turf", Shape::Cube, true, true, T::TurfTop, T::TurfSide, T::Loam, 0, 0.35f, false},
        {"Loam", Shape::Cube, true, true, T::Loam, T::Loam, T::Loam, 0, 0.3f, false},
        {"Slate", Shape::Cube, true, true, T::Slate, T::Slate, T::Slate, 0, 0.9f, false},
        {"Dune Sand", Shape::Cube, true, true, T::Dune, T::Dune, T::Dune, 0, 0.3f, false},
        {"Barkwood", Shape::Cube, true, true, T::BarkTop, T::BarkSide, T::BarkTop, 0, 0.7f, false},
        {"Canopy", Shape::Cube, true, false, T::Canopy, T::Canopy, T::Canopy, 0, 0.15f, true},
        {"Boards", Shape::Cube, true, true, T::Boards, T::Boards, T::Boards, 0, 0.6f, false},
        {"Rubble", Shape::Cube, true, true, T::Rubble, T::Rubble, T::Rubble, 0, 0.9f, false},
        {"Pane", Shape::Cube, true, false, T::Pane, T::Pane, T::Pane, 0, 0.2f, true},
        {"Moss", Shape::Cube, true, true, T::Moss, T::Moss, T::Loam, 0, 0.35f, false},
        {"Capshroom", Shape::Cube, true, true, T::CapTop, T::CapSide, T::StalkTop, 0, 0.3f, false},
        {"Stalk", Shape::Cube, true, true, T::StalkTop, T::Stalk, T::StalkTop, 0, 0.4f, false},
        {"Lantern", Shape::Cube, true, true, T::LanternTop, T::Lantern, T::LanternTop, 1.4f, 0.3f, false},
        {"Frost", Shape::Cube, true, true, T::FrostTop, T::FrostSide, T::Loam, 0, 0.35f, false},
        {"Clay", Shape::Cube, true, true, T::Clay, T::Clay, T::Clay, 0, 0.45f, false},
        {"Bluebell", Shape::Cross, false, false, T::Bluebell, T::Bluebell, T::Bluebell, 0, 0.0f, true},
        {"Fern", Shape::Cross, false, false, T::Fern, T::Fern, T::Fern, 0, 0.0f, true},
        {"Crystal", Shape::Cube, true, false, T::Crystal, T::Crystal, T::Crystal, 0.9f, 0.6f, true},
        {"Elfbrick", Shape::Cube, true, true, T::Elfbrick, T::Elfbrick, T::Elfbrick, 0, 1.0f, false},
        {"Sunpetal", Shape::Cross, false, false, T::Sunpetal, T::Sunpetal, T::Sunpetal, 0, 0.0f, true},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false},
        {"Glimmer", Shape::Cube, true, true, T::Glimmer, T::Glimmer, T::Glimmer, 0.25f, 1.1f, false},
        {"Bedrock", Shape::Cube, true, true, T::Bedrock, T::Bedrock, T::Bedrock, 0, -1, false},
        {"Glowcap", Shape::Cross, false, false, T::Glowcap, T::Glowcap, T::Glowcap, 1.2f, 0.0f, true},
    };
    return table[id < B::Count ? id : 0];
}

// Blocks the player can choose from, in hotbar cycling order.
inline const BlockId* placeableBlocks(int& count) {
    static const BlockId list[] = {B::Boards, B::Elfbrick, B::Lantern, B::Pane, B::Barkwood, B::Canopy,
                                   B::Rubble, B::Slate, B::Turf, B::Loam, B::Moss, B::Dune,
                                   B::Clay, B::Frost, B::Capshroom, B::Stalk, B::Crystal, B::Glimmer,
                                   B::Bluebell, B::Sunpetal, B::Fern, B::Glowcap, B::Water};
    count = static_cast<int>(sizeof(list) / sizeof(list[0]));
    return list;
}

} // namespace elf
