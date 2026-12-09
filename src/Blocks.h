// Block types and their properties.
#pragma once
#include <cstdint>

#include "kestrel/Math.h"

namespace elf {

using BlockId = std::uint8_t;

// Never reorder: ids are stored in save files. Append new blocks before Count.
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
    Water,       // still water (a source)
    Glimmer,     // stone with amber flecks
    Bedrock,     // unbreakable floor
    Glowcap,     // small glowing mushroom (cross sprite)
    Tinker,      // tinker's table: crafting station
    Hearth,      // stone hearth: cooking/firing station, warm, glows
    // Doors: two halves, panel along X or along Z, open or closed.
    DoorXLo, DoorXHi, DoorXLoOpen, DoorXHiOpen,
    DoorZLo, DoorZHi, DoorZLoOpen, DoorZHiOpen,
    // Flowing water, getting shallower further from its source (1 = deepest).
    Flow1, Flow2, Flow3, Flow4, Flow5, Flow6,
    Count
};
}

// Atlas tile indices (8 x 8 grid of 16 px tiles).
namespace T {
enum : int {
    TurfTop, TurfSide, Loam, Slate, Dune, BarkSide, BarkTop, Canopy,
    Boards, Rubble, Pane, Moss, CapTop, Stalk, Lantern, FrostTop,
    FrostSide, Clay, Bluebell, Fern, Crystal, Elfbrick, Sunpetal, Water,
    Glimmer, Bedrock, Glowcap, CapSide, StalkTop, LanternTop, TinkerTop, TinkerSide,
    HearthFront, HearthTop, DoorLo, DoorHi,
    // item icons
    Twig, Amber, Wildmeat, Roastmeat, Gleamberry, Fleece, Feather, Cloak,
    Skewer, TwigPick, SlatePick, AmberPick, TwigAxe, SlateAxe, AmberAxe, DoorItem,
    Count
};
}
constexpr int AtlasTiles = 8;   // tiles per row/column
constexpr int TileSize = 16;    // pixels

enum class Shape : std::uint8_t { None, Cube, Cross, Liquid, Door };
// What kind of tool works best on a block.
enum class Mat : std::uint8_t { None, Soil, Stone, Wood, Plant, Glass };

struct BlockInfo {
    const char* name;
    Shape shape;
    bool solid;       // blocks movement
    bool opaque;      // hides the faces of neighbours
    int tileTop, tileSide, tileBottom;
    float glow;       // self-illumination for the shader
    float hardness;   // seconds to mine by hand (right tool, survival); < 0 = unbreakable
    bool cutout;      // texture has transparent pixels
    Mat mat;
};

inline const BlockInfo& info(BlockId id) {
    static const BlockInfo table[B::Count] = {
        {"Air", Shape::None, false, false, 0, 0, 0, 0, 0, false, Mat::None},
        {"Turf", Shape::Cube, true, true, T::TurfTop, T::TurfSide, T::Loam, 0, 0.6f, false, Mat::Soil},
        {"Loam", Shape::Cube, true, true, T::Loam, T::Loam, T::Loam, 0, 0.5f, false, Mat::Soil},
        {"Slate", Shape::Cube, true, true, T::Slate, T::Slate, T::Slate, 0, 1.5f, false, Mat::Stone},
        {"Dune Sand", Shape::Cube, true, true, T::Dune, T::Dune, T::Dune, 0, 0.5f, false, Mat::Soil},
        {"Barkwood", Shape::Cube, true, true, T::BarkTop, T::BarkSide, T::BarkTop, 0, 2.0f, false, Mat::Wood},
        {"Canopy", Shape::Cube, true, false, T::Canopy, T::Canopy, T::Canopy, 0, 0.25f, true, Mat::Plant},
        {"Boards", Shape::Cube, true, true, T::Boards, T::Boards, T::Boards, 0, 1.6f, false, Mat::Wood},
        {"Rubble", Shape::Cube, true, true, T::Rubble, T::Rubble, T::Rubble, 0, 1.8f, false, Mat::Stone},
        {"Pane", Shape::Cube, true, false, T::Pane, T::Pane, T::Pane, 0, 0.3f, true, Mat::Glass},
        {"Moss", Shape::Cube, true, true, T::Moss, T::Moss, T::Loam, 0, 0.6f, false, Mat::Soil},
        {"Capshroom", Shape::Cube, true, true, T::CapTop, T::CapSide, T::StalkTop, 0, 0.6f, false, Mat::Plant},
        {"Stalk", Shape::Cube, true, true, T::StalkTop, T::Stalk, T::StalkTop, 0, 0.8f, false, Mat::Wood},
        {"Lantern", Shape::Cube, true, true, T::LanternTop, T::Lantern, T::LanternTop, 1.4f, 0.5f, false, Mat::Wood},
        {"Frost", Shape::Cube, true, true, T::FrostTop, T::FrostSide, T::Loam, 0, 0.6f, false, Mat::Soil},
        {"Clay", Shape::Cube, true, true, T::Clay, T::Clay, T::Clay, 0, 0.7f, false, Mat::Soil},
        {"Bluebell", Shape::Cross, false, false, T::Bluebell, T::Bluebell, T::Bluebell, 0, 0.0f, true, Mat::Plant},
        {"Fern", Shape::Cross, false, false, T::Fern, T::Fern, T::Fern, 0, 0.0f, true, Mat::Plant},
        {"Crystal", Shape::Cube, true, false, T::Crystal, T::Crystal, T::Crystal, 0.9f, 1.2f, true, Mat::Stone},
        {"Elfbrick", Shape::Cube, true, true, T::Elfbrick, T::Elfbrick, T::Elfbrick, 0, 2.0f, false, Mat::Stone},
        {"Sunpetal", Shape::Cross, false, false, T::Sunpetal, T::Sunpetal, T::Sunpetal, 0, 0.0f, true, Mat::Plant},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Glimmer", Shape::Cube, true, true, T::Glimmer, T::Glimmer, T::Glimmer, 0.25f, 2.2f, false, Mat::Stone},
        {"Bedrock", Shape::Cube, true, true, T::Bedrock, T::Bedrock, T::Bedrock, 0, -1, false, Mat::None},
        {"Glowcap", Shape::Cross, false, false, T::Glowcap, T::Glowcap, T::Glowcap, 1.2f, 0.0f, true, Mat::Plant},
        {"Tinker's Table", Shape::Cube, true, true, T::TinkerTop, T::TinkerSide, T::Boards, 0, 1.6f, false, Mat::Wood},
        {"Hearth", Shape::Cube, true, true, T::HearthTop, T::HearthFront, T::Rubble, 0.55f, 2.0f, false, Mat::Stone},
        {"Door", Shape::Door, true, false, T::DoorLo, T::DoorLo, T::DoorLo, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, true, false, T::DoorHi, T::DoorHi, T::DoorHi, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, false, false, T::DoorLo, T::DoorLo, T::DoorLo, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, false, false, T::DoorHi, T::DoorHi, T::DoorHi, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, true, false, T::DoorLo, T::DoorLo, T::DoorLo, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, true, false, T::DoorHi, T::DoorHi, T::DoorHi, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, false, false, T::DoorLo, T::DoorLo, T::DoorLo, 0, 1.2f, false, Mat::Wood},
        {"Door", Shape::Door, false, false, T::DoorHi, T::DoorHi, T::DoorHi, 0, 1.2f, false, Mat::Wood},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
        {"Water", Shape::Liquid, false, false, T::Water, T::Water, T::Water, 0, -1, false, Mat::None},
    };
    return table[id < B::Count ? id : 0];
}

constexpr int MaxFlow = 6;
inline bool isLiquid(BlockId b) { return b == B::Water || (b >= B::Flow1 && b <= B::Flow6); }
// 0 = still water (source), 1..MaxFlow = flowing; -1 = not water.
inline int liquidLevel(BlockId b) {
    if (b == B::Water) return 0;
    if (b >= B::Flow1 && b <= B::Flow6) return 1 + (b - B::Flow1);
    return -1;
}
inline BlockId flowBlock(int level) { return level <= 0 ? B::Water : static_cast<BlockId>(B::Flow1 + (level - 1)); }

// Plants and water give way when something is placed into them.
inline bool replaceable(BlockId b) { return b == B::Air || isLiquid(b) || info(b).shape == Shape::Cross; }

inline bool isDoor(BlockId b) { return b >= B::DoorXLo && b <= B::DoorZHiOpen; }
inline bool doorIsUpper(BlockId b) { return ((b - B::DoorXLo) & 1) != 0; }
inline bool doorIsOpen(BlockId b) { return ((b - B::DoorXLo) & 2) != 0; }
inline bool doorAlongX(BlockId b) { return b < B::DoorZLo; }
inline BlockId doorBlock(bool alongX, bool upper, bool open) {
    return static_cast<BlockId>((alongX ? B::DoorXLo : B::DoorZLo) + (upper ? 1 : 0) + (open ? 2 : 0));
}

// The part of a block's cell that is solid (and drawn, for doors): lo/hi in block-local 0..1 units.
constexpr float DoorThick = 0.1875f;
inline void blockBox(BlockId b, ke::Vec3& lo, ke::Vec3& hi) {
    lo = ke::Vec3(0.0f);
    hi = ke::Vec3(1.0f);
    if (!isDoor(b)) return;
    // Closed: a panel across the middle of the cell. Open: swung against the cell's side.
    const bool spansX = doorAlongX(b) != doorIsOpen(b);
    const float a = doorIsOpen(b) ? 0.0f : 0.5f - DoorThick * 0.5f;
    if (spansX) {
        lo.z = a;
        hi.z = a + DoorThick;
    } else {
        lo.x = a;
        hi.x = a + DoorThick;
    }
}

// Blocks that light up their surroundings with a point light.
inline bool isLightBlock(BlockId b) { return b == B::Lantern || b == B::Hearth; }

} // namespace elf
