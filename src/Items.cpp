#include "Items.h"

#include <algorithm>

namespace elf {

const ItemInfo& itemInfo(ItemId id) {
    static ItemInfo blocks[B::Count];
    static bool init = false;
    if (!init) {
        for (int b = 0; b < B::Count; ++b) {
            const BlockInfo& bi = info(static_cast<BlockId>(b));
            const bool topIcon = b == B::Turf || b == B::Frost || b == B::Moss || b == B::Capshroom;
            blocks[b] = {bi.name, topIcon ? bi.tileTop : bi.tileSide, bi.shape == Shape::Cube, 64, 0, Tool::None, 1, 0, 1};
        }
        init = true;
    }
    static const ItemInfo items[I::End - I::Twig] = {
        {"Twig", T::Twig, false, 64, 0, Tool::None, 1, 0, 1},
        {"Amber", T::Amber, false, 64, 0, Tool::None, 1, 0, 1},
        {"Wildmeat", T::Wildmeat, false, 32, 3, Tool::None, 1, 0, 1},
        {"Roast Wildmeat", T::Roastmeat, false, 32, 8, Tool::None, 1, 0, 1},
        {"Gleamberry", T::Gleamberry, false, 32, 2, Tool::None, 1, 0, 1},
        {"Fleece", T::Fleece, false, 64, 0, Tool::None, 1, 0, 1},
        {"Feather", T::Feather, false, 64, 0, Tool::None, 1, 0, 1},
        {"Fleece Cloak", T::Cloak, false, 1, 0, Tool::None, 1, 0, 1},
        {"Glowcap Skewer", T::Skewer, false, 16, 6, Tool::None, 1, 0, 1},
        {"Twig Pick", T::TwigPick, false, 1, 0, Tool::Pick, 2.2f, 60, 2},
        {"Slate Pick", T::SlatePick, false, 1, 0, Tool::Pick, 4.0f, 160, 3},
        {"Amber Pick", T::AmberPick, false, 1, 0, Tool::Pick, 7.0f, 600, 4},
        {"Twig Axe", T::TwigAxe, false, 1, 0, Tool::Axe, 2.2f, 60, 3},
        {"Slate Axe", T::SlateAxe, false, 1, 0, Tool::Axe, 4.0f, 160, 4},
        {"Amber Axe", T::AmberAxe, false, 1, 0, Tool::Axe, 7.0f, 600, 6},
        {"Door", T::DoorItem, false, 16, 0, Tool::None, 1, 0, 1},
    };
    if (id < B::Count) return blocks[id];
    if (id >= I::Twig && id < I::End) return items[id - I::Twig];
    return blocks[0];
}

BlockId placesBlock(ItemId id) {
    if (!isBlockItem(id)) return B::Air;
    const BlockId b = static_cast<BlockId>(id);
    if (isDoor(b) || (isLiquid(b) && b != B::Water) || b == B::Bedrock) return B::Air;
    return b;
}

int Inventory::add(ItemId id, int n, int wear) {
    if (id == I::None || n <= 0) return 0;
    const int maxStack = itemInfo(id).maxStack;
    // Top up existing stacks first, hotbar first, then fill empty slots.
    for (Stack& s : slots)
        if (s.id == id && s.count < maxStack && maxStack > 1) {
            const int put = std::min(n, maxStack - s.count);
            s.count += put;
            n -= put;
            if (n == 0) return 0;
        }
    for (Stack& s : slots)
        if (s.empty()) {
            const int put = std::min(n, maxStack);
            s.id = id;
            s.count = put;
            s.wear = wear;
            n -= put;
            if (n == 0) return 0;
        }
    return n;
}

int Inventory::count(ItemId id) const {
    int n = 0;
    for (const Stack& s : slots)
        if (s.id == id) n += s.count;
    return n;
}

int Inventory::remove(ItemId id, int n) {
    int removed = 0;
    for (int i = Size - 1; i >= 0 && removed < n; --i) { // take from the pack before the hotbar
        Stack& s = slots[i];
        if (s.id != id) continue;
        const int take = std::min(n - removed, s.count);
        s.count -= take;
        removed += take;
        if (s.count <= 0) s.clear();
    }
    return removed;
}

void Inventory::clear() {
    for (Stack& s : slots) s.clear();
    worn.clear();
}

std::vector<Stack> dropsFor(BlockId b, float r) {
    std::vector<Stack> out;
    auto give = [&](ItemId id, int n) { out.push_back({id, n, 0}); };
    switch (b) {
    case B::Air: case B::Water: case B::Bedrock: case B::Pane: break;
    case B::Turf: case B::Frost: case B::Moss: give(B::Loam, 1); break;
    case B::Slate: give(B::Rubble, 1); break;
    case B::Glimmer: give(I::Amber, r < 0.3f ? 2 : 1); break;
    case B::Crystal: give(B::Crystal, 1); break;
    case B::Canopy:
        if (r < 0.14f) give(I::Twig, 1);
        else if (r < 0.24f) give(I::Gleamberry, 1);
        break;
    case B::Fern:
        if (r < 0.14f) give(I::Gleamberry, 1);
        break;
    default:
        if (isDoor(b)) {
            if (!doorIsUpper(b)) give(I::Door, 1);
        } else if (!isLiquid(b)) {
            give(b, 1);
        }
        break;
    }
    return out;
}

const char* stationName(Station s) {
    switch (s) {
    case Station::Hand: return "BY HAND";
    case Station::Tinker: return "TINKER'S TABLE";
    case Station::Hearth: return "HEARTH";
    }
    return "";
}

const std::vector<Recipe>& recipes() {
    static const std::vector<Recipe> list = {
        {B::Boards, 4, Station::Hand, {{B::Barkwood, 1}}},
        {B::Boards, 2, Station::Hand, {{B::Stalk, 1}}},
        {I::Twig, 4, Station::Hand, {{B::Boards, 2}}},
        {B::Tinker, 1, Station::Hand, {{B::Boards, 4}}},
        {I::TwigPick, 1, Station::Tinker, {{I::Twig, 2}, {B::Boards, 3}}},
        {I::TwigAxe, 1, Station::Tinker, {{I::Twig, 2}, {B::Boards, 2}, {B::Canopy, 1}}},
        {I::SlatePick, 1, Station::Tinker, {{I::Twig, 2}, {B::Rubble, 3}}},
        {I::SlateAxe, 1, Station::Tinker, {{I::Twig, 2}, {B::Rubble, 2}, {B::Boards, 1}}},
        {I::AmberPick, 1, Station::Tinker, {{I::Twig, 2}, {I::Amber, 3}}},
        {I::AmberAxe, 1, Station::Tinker, {{I::Twig, 2}, {I::Amber, 2}, {B::Boards, 1}}},
        {B::Hearth, 1, Station::Tinker, {{B::Rubble, 8}}},
        {I::Door, 1, Station::Tinker, {{B::Boards, 6}}},
        {B::Lantern, 2, Station::Tinker, {{I::Twig, 4}, {I::Amber, 1}}},
        {B::Lantern, 1, Station::Tinker, {{I::Twig, 2}, {B::Glowcap, 2}}},
        {B::Elfbrick, 4, Station::Tinker, {{B::Slate, 4}}},
        {I::Cloak, 1, Station::Tinker, {{I::Fleece, 6}, {I::Feather, 2}}},
        {B::Slate, 1, Station::Hearth, {{B::Rubble, 1}}},
        {B::Pane, 1, Station::Hearth, {{B::Dune, 1}}},
        {B::Clay, 1, Station::Hearth, {{B::Loam, 2}}},
        {I::Roastmeat, 1, Station::Hearth, {{I::Wildmeat, 1}}},
        {I::Skewer, 1, Station::Hearth, {{I::Twig, 1}, {B::Glowcap, 2}}},
    };
    return list;
}

const std::vector<ItemId>& creativePalette() {
    static const std::vector<ItemId> list = {
        B::Turf, B::Loam, B::Slate, B::Rubble, B::Dune, B::Clay, B::Moss, B::Frost, B::Glimmer,
        B::Barkwood, B::Boards, B::Canopy, B::Stalk, B::Capshroom, B::Pane, B::Elfbrick, B::Crystal, B::Lantern,
        B::Tinker, B::Hearth, I::Door, B::Water, B::Bluebell, B::Sunpetal, B::Fern, B::Glowcap, I::Cloak,
        I::AmberPick, I::AmberAxe, I::Twig, I::Amber, I::Fleece, I::Feather, I::Roastmeat, I::Gleamberry, I::Skewer,
    };
    return list;
}

} // namespace elf
