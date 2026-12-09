// Items (blocks you carry, plus tools, food and materials), inventories, block drops and recipes.
#pragma once
#include <cstdint>
#include <vector>

#include "Blocks.h"

namespace elf {

// Item ids 1..255 are the block of the same id; 256 and up are items that are not blocks.
using ItemId = std::uint16_t;

namespace I {
enum : ItemId {
    None = 0,
    Twig = 256, Amber, Wildmeat, Roastmeat, Gleamberry, Fleece, Feather, Cloak, Skewer,
    TwigPick, SlatePick, AmberPick, TwigAxe, SlateAxe, AmberAxe, Door,
    End
};
}

enum class Tool : std::uint8_t { None, Pick, Axe };

struct ItemInfo {
    const char* name;
    int icon;          // atlas tile
    bool isBlock;      // draws as a little cube
    int maxStack;
    int food;          // hunger points restored when eaten (0 = not food)
    Tool tool;
    float toolSpeed;   // mining speed multiplier on the right material
    int durability;    // uses before it breaks (tools)
    int damage;        // hit damage against animals
};

const ItemInfo& itemInfo(ItemId id);
inline bool isBlockItem(ItemId id) { return id > 0 && id < B::Count; }
// The block an item places (Air if it places nothing). Doors are placed specially.
BlockId placesBlock(ItemId id);

struct Stack {
    ItemId id = I::None;
    int count = 0;
    int wear = 0; // uses spent (tools)
    bool empty() const { return id == I::None || count <= 0; }
    void clear() { *this = Stack(); }
};

// 36 slots: 0..8 are the hotbar, 9..35 the pack. Plus one slot for a worn cloak.
struct Inventory {
    static constexpr int Size = 36;
    Stack slots[Size];
    Stack worn;

    // Adds as many as fit; returns how many did not fit.
    int add(ItemId id, int count, int wear = 0);
    int count(ItemId id) const;
    // Removes up to `count`; returns how many were removed.
    int remove(ItemId id, int count);
    void clear();
};

// What breaking a block gives (may be empty). `r` is a random number in [0,1).
std::vector<Stack> dropsFor(BlockId b, float r);

enum class Station : std::uint8_t { Hand, Tinker, Hearth };
const char* stationName(Station s);

struct Ingredient {
    ItemId id;
    int count;
};
struct Recipe {
    ItemId output;
    int count;
    Station station;
    std::vector<Ingredient> inputs;
};
const std::vector<Recipe>& recipes();

// Everything a creative-mode player can pick from.
const std::vector<ItemId>& creativePalette();

} // namespace elf
