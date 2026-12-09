// The voxel world: chunk streaming, terrain generation, meshing, block edits, picking and saving.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Blocks.h"
#include "Noise.h"
#include "kestrel/Kestrel.h"

namespace elf {

constexpr int CX = 16, CZ = 16, CY = 128; // chunk size in blocks
constexpr int SeaLevel = 40;

enum class Biome { Meadow, Forest, Glade, Dunes, Peaks, Shore };
const char* biomeName(Biome b);

struct RayHit {
    bool hit = false;
    int x = 0, y = 0, z = 0;    // the block that was hit
    int nx = 0, ny = 0, nz = 0; // face normal: the empty cell in front of the face is (x+nx, y+ny, z+nz)
    BlockId block = B::Air;
    float distance = 0;
};

class World {
public:
    World(ke::Registry& reg, std::shared_ptr<ke::Texture> atlas, std::uint32_t seed);
    ~World();

    // Generates and meshes chunks around `center` (nearest first), spending about `budgetMs` milliseconds,
    // and unloads chunks that are far away.
    void update(const ke::Vec3& center, float budgetMs);
    // True once every chunk within `radius` chunks of `center` is generated and meshed.
    bool ready(const ke::Vec3& center, int radius) const;

    BlockId get(int x, int y, int z) const; // Air where nothing is loaded
    // For collision: unloaded space counts as solid so nobody falls out of the world.
    bool solidAt(int x, int y, int z) const;
    bool isLoaded(int x, int z) const;
    // Changes a block and remembers the change (it survives unloading and is saved). Returns false
    // if the position is outside the world or not loaded.
    bool set(int x, int y, int z, BlockId b);

    RayHit raycast(const ke::Vec3& origin, const ke::Vec3& dir, float maxDistance) const;

    // Generator queries (no chunk needed).
    int terrainHeight(int x, int z) const;
    Biome biomeAt(int x, int z) const;

    // Flowing water: blocks next to a change are queued; this updates up to `maxUpdates` of them.
    void tickFluids(int maxUpdates);
    bool fluidsPending() const { return !fluidQueue_.empty(); }
    // Is there a block of type `b` within `r` blocks (a cube) of `c`?
    bool blockNear(const ke::Vec3& c, int r, BlockId b) const;

    // Lantern blocks placed by the player within `radius` of `center`, nearest first.
    std::vector<ke::Vec3> lanternsNear(const ke::Vec3& center, float radius, std::size_t max) const;

    int viewRadius = 11; // chunks
    std::uint32_t seed() const { return seed_; }
    std::size_t loadedChunks() const { return chunks_.size(); }
    std::size_t editCount() const;

    // Save file: seed, player state and every block edit.
    struct SaveHeader {
        ke::Vec3 playerPos;
        float yaw = 0, pitch = 0, timeOfDay = 0.3f;
        std::vector<std::uint8_t> game; // the game's own data (inventory, stats, mode)
        std::uint32_t version = 0;
        bool valid = false;
    };
    bool save(const std::string& path, const SaveHeader& header) const;
    // Reads a save made by save(). Changes the seed if the file says so; call before the first update().
    SaveHeader load(const std::string& path);

private:
    struct Chunk {
        int cx = 0, cz = 0;
        std::vector<BlockId> blocks;
        bool dirty = true;
        ke::Entity solid = ke::NullEntity, water = ke::NullEntity;
        BlockId at(int x, int y, int z) const { return blocks[(static_cast<std::size_t>(y) * CZ + z) * CX + x]; }
        BlockId& at(int x, int y, int z) { return blocks[(static_cast<std::size_t>(y) * CZ + z) * CX + x]; }
    };
    struct Column {
        int height;
        Biome biome;
    };

    static std::int64_t key(int cx, int cz) {
        return (static_cast<std::int64_t>(cx) << 32) ^ static_cast<std::int64_t>(static_cast<std::uint32_t>(cz));
    }
    Chunk* find(int cx, int cz);
    const Chunk* find(int cx, int cz) const;
    Column column(int x, int z) const;
    void generate(Chunk& c);
    void buildMesh(Chunk& c);
    void destroyChunk(Chunk& c);
    void markDirtyAround(int x, int y, int z);
    void wakeFluids(int x, int y, int z);
    void updateFluid(int x, int y, int z);

    ke::Registry& reg_;
    std::shared_ptr<ke::Texture> atlas_;
    std::uint32_t seed_;
    Noise noise_, caveA_, caveB_;
    std::unordered_map<std::int64_t, std::unique_ptr<Chunk>> chunks_;
    std::unordered_map<std::int64_t, std::unordered_map<int, BlockId>> edits_; // chunk key -> block index -> id
    std::unordered_set<std::int64_t> lanterns_; // packed world positions
    std::vector<std::array<int, 3>> fluidQueue_;
    std::unordered_set<std::int64_t> fluidQueued_;
    std::vector<std::pair<int, int>> ring_;     // chunk offsets sorted by distance
    int ringRadius_ = -1;
};

} // namespace elf
