// Creatures modelled in Blender (tools/make_animals.py): they wander, graze, call out, flee when hit,
// and drop food and materials.
#pragma once
#include <filesystem>
#include <memory>
#include <vector>

#include "Items.h"
#include "Physics.h"
#include "Sound.h"
#include "World.h"
#include "kestrel/Kestrel.h"

namespace elf {

enum class Species { Mossboar, Puffhen, Woolhorn, Count };

class Animals {
public:
    Animals(ke::Registry& reg, const std::filesystem::path& assets);
    ~Animals();

    // Spawns near the player now and then, moves everyone, and removes those left far behind.
    void update(World& w, const ke::Vec3& player, float dt, SoundBank& sound, const ke::Vec3& ear, const ke::Vec3& earRight);
    // Spawns one creature of `s` standing at `feet` (tests and debugging).
    void spawn(Species s, const ke::Vec3& feet);

    // Nearest creature hit by a ray, or -1.
    int raycast(const ke::Vec3& origin, const ke::Vec3& dir, float maxDistance, float& distance) const;
    struct HurtResult {
        bool killed = false;
        ke::Vec3 where;
        std::vector<Stack> drops;
    };
    HurtResult hurt(int index, float damage, const ke::Vec3& from, SoundBank& sound, const ke::Vec3& ear, const ke::Vec3& earRight);

    void clear();
    std::size_t count() const { return animals_.size(); }
    const char* nameOf(int index) const;
    bool spawning = true;

private:
    struct Model {
        std::shared_ptr<ke::Mesh> body;
        std::vector<std::shared_ptr<ke::Mesh>> legs;
        std::vector<int> legSide; // +1 / -1: which legs swing together
    };
    struct Animal {
        Species species;
        Body body;
        float heading = 0, wantHeading = 0;
        float timer = 0, health = 1, hurtFlash = 0, callTimer = 5, walkPhase = 0, panic = 0;
        bool walking = false;
        ke::Vec3 fleeFrom;
        ke::Entity root = ke::NullEntity;
        std::vector<ke::Entity> legs, meshes;
    };

    void destroy(Animal& a);
    void think(Animal& a, World& w, float dt);
    void trySpawn(World& w, const ke::Vec3& player);

    ke::Registry& reg_;
    Model models_[static_cast<int>(Species::Count)];
    std::vector<Animal> animals_;
    float spawnTimer_ = 1.0f;
    unsigned rng_ = 777;
    float rand01();
};

} // namespace elf
