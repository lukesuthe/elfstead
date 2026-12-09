#include "Animals.h"

#include <algorithm>
#include <cmath>

namespace elf {
using namespace ke;

namespace {

struct SpeciesInfo {
    const char* name;
    const char* prefix;
    std::vector<const char*> legs;
    std::vector<int> legSide;
    float halfWidth, height, speed, health;
    Sfx call;
    float callPitch;
};

const SpeciesInfo& speciesInfo(Species s) {
    static const SpeciesInfo table[] = {
        {"MOSSBOAR", "mossboar", {"leg_fl", "leg_fr", "leg_bl", "leg_br"}, {1, -1, -1, 1}, 0.36f, 0.95f, 1.6f, 10, Sfx::Boar, 1.0f},
        {"PUFFHEN", "puffhen", {"leg_l", "leg_r"}, {1, -1}, 0.24f, 0.75f, 1.3f, 4, Sfx::Hen, 1.0f},
        {"WOOLHORN", "woolhorn", {"leg_fl", "leg_fr", "leg_bl", "leg_br"}, {1, -1, -1, 1}, 0.38f, 1.15f, 1.4f, 8, Sfx::Woolhorn, 1.0f},
    };
    return table[static_cast<int>(s)];
}

constexpr int MaxAnimals = 16;
constexpr float DespawnDistance = 90.0f;

} // namespace

Animals::Animals(Registry& reg, const std::filesystem::path& assets) : reg_(reg) {
    for (int s = 0; s < static_cast<int>(Species::Count); ++s) {
        const SpeciesInfo& si = speciesInfo(static_cast<Species>(s));
        Model& m = models_[s];
        m.body = Mesh::loadOBJ((assets / (std::string(si.prefix) + "_body.obj")).string());
        for (const char* leg : si.legs) m.legs.push_back(Mesh::loadOBJ((assets / (std::string(si.prefix) + "_" + leg + ".obj")).string()));
        m.legSide = si.legSide;
    }
}

Animals::~Animals() { clear(); }

float Animals::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
}

const char* Animals::nameOf(int index) const {
    return index >= 0 && index < static_cast<int>(animals_.size()) ? speciesInfo(animals_[index].species).name : "";
}

void Animals::clear() {
    for (Animal& a : animals_) destroy(a);
    animals_.clear();
}

void Animals::destroy(Animal& a) {
    for (Entity e : a.meshes) reg_.destroy(e);
    for (Entity e : a.legs) reg_.destroy(e);
    if (a.root != NullEntity) reg_.destroy(a.root);
    a.meshes.clear();
    a.legs.clear();
    a.root = NullEntity;
}

void Animals::spawn(Species s, const Vec3& feet) {
    const SpeciesInfo& si = speciesInfo(s);
    const Model& m = models_[static_cast<int>(s)];
    Animal a;
    a.species = s;
    a.body.pos = feet;
    a.body.halfWidth = si.halfWidth;
    a.body.height = si.height;
    a.health = si.health;
    a.heading = a.wantHeading = rand01() * 2 * PI;
    a.timer = 1 + rand01() * 3;
    a.callTimer = 4 + rand01() * 12;
    a.root = reg_.create();
    reg_.add<Transform>(a.root).position = feet;
    auto part = [&](Entity parent, const std::shared_ptr<Mesh>& mesh) {
        Entity e = reg_.create();
        reg_.add<Transform>(e);
        reg_.add<Parent>(e).entity = parent;
        MeshRenderer& mr = reg_.add<MeshRenderer>(e);
        mr.mesh = mesh;
        mr.material.albedo = Vec3(1.0f);
        mr.material.specular = 0.12f;
        mr.material.shininess = 16.0f;
        a.meshes.push_back(e);
        return e;
    };
    part(a.root, m.body);
    for (const auto& leg : m.legs) {
        const Vec3 lo = leg->boundsMin(), hi = leg->boundsMax();
        const Vec3 pivot((lo.x + hi.x) * 0.5f, hi.y - 0.02f, (lo.z + hi.z) * 0.5f);
        Entity p = reg_.create();
        reg_.add<Transform>(p).position = pivot;
        reg_.add<Parent>(p).entity = a.root;
        Entity e = part(p, leg);
        reg_.get<Transform>(e).position = -pivot;
        a.legs.push_back(p);
    }
    animals_.push_back(std::move(a));
}

void Animals::trySpawn(World& w, const Vec3& player) {
    const float ang = rand01() * 2 * PI, dist = 22.0f + rand01() * 26.0f;
    const int x = static_cast<int>(std::floor(player.x + std::cos(ang) * dist));
    const int z = static_cast<int>(std::floor(player.z + std::sin(ang) * dist));
    if (!w.isLoaded(x, z)) return;
    // Find the ground: the highest solid block with two free blocks above it.
    int y = std::min(CY - 3, w.terrainHeight(x, z) + 12);
    while (y > 1 && !w.solidAt(x, y, z)) --y;
    if (y <= SeaLevel || w.solidAt(x, y + 1, z) || w.solidAt(x, y + 2, z) || isLiquid(w.get(x, y + 1, z))) return;
    const BlockId ground = w.get(x, y, z);
    if (ground != B::Turf && ground != B::Moss && ground != B::Frost && ground != B::Loam && ground != B::Slate) return;
    Species s;
    const float r = rand01();
    switch (w.biomeAt(x, z)) {
    case Biome::Meadow: s = r < 0.55f ? Species::Puffhen : (r < 0.85f ? Species::Mossboar : Species::Woolhorn); break;
    case Biome::Forest: s = r < 0.6f ? Species::Mossboar : Species::Puffhen; break;
    case Biome::Glade: s = Species::Mossboar; break;
    case Biome::Peaks: s = Species::Woolhorn; break;
    default: return;
    }
    const int group = 1 + static_cast<int>(rand01() * 3);
    for (int i = 0; i < group && static_cast<int>(animals_.size()) < MaxAnimals; ++i) {
        const int gx = x + static_cast<int>(rand01() * 5) - 2, gz = z + static_cast<int>(rand01() * 5) - 2;
        int gy = y + 3;
        while (gy > y - 4 && !w.solidAt(gx, gy - 1, gz)) --gy;
        if (w.solidAt(gx, gy, gz) || w.solidAt(gx, gy + 1, gz) || isLiquid(w.get(gx, gy, gz))) continue;
        spawn(s, Vec3(gx + 0.5f, static_cast<float>(gy), gz + 0.5f));
    }
}

void Animals::think(Animal& a, World& w, float dt) {
    const SpeciesInfo& si = speciesInfo(a.species);
    a.timer -= dt;
    a.panic -= dt;
    if (a.panic > 0) {
        // Run directly away from whatever hurt us, with a little weaving.
        const Vec3 away = a.body.pos - a.fleeFrom;
        a.wantHeading = std::atan2(away.x, away.z) + std::sin(a.panic * 3.0f) * 0.4f;
        a.walking = true;
    } else if (a.timer <= 0) {
        a.walking = !a.walking && rand01() < 0.75f;
        if (a.walking) a.wantHeading = a.heading + (rand01() - 0.5f) * 2.6f;
        a.timer = a.walking ? 1.5f + rand01() * 3.0f : 1.5f + rand01() * 4.0f;
    }
    // Don't wander off ledges or into water unless running for our lives.
    if (a.walking && a.panic <= 0) {
        const Vec3 ahead = a.body.pos + Vec3(std::sin(a.heading), 0, std::cos(a.heading)) * (a.body.halfWidth + 0.6f);
        const int ax = static_cast<int>(std::floor(ahead.x)), az = static_cast<int>(std::floor(ahead.z));
        const int ay = static_cast<int>(std::floor(a.body.pos.y + 0.1f));
        const bool drop = !w.solidAt(ax, ay - 1, az) && !w.solidAt(ax, ay - 2, az) && !w.solidAt(ax, ay - 3, az);
        const bool wet = isLiquid(w.get(ax, ay, az)) || isLiquid(w.get(ax, ay - 1, az));
        if ((drop || wet) && !a.body.inWater) {
            a.wantHeading = a.heading + PI * (0.6f + rand01() * 0.8f);
            a.heading = a.wantHeading;
        }
    }
    const float d = std::remainder(a.wantHeading - a.heading, 2 * PI);
    a.heading += d * std::min(1.0f, dt * 4.0f);

    const float speed = a.walking ? si.speed * (a.panic > 0 ? 2.6f : 1.0f) : 0.0f;
    const Vec3 wish(std::sin(a.heading) * speed, 0, std::cos(a.heading) * speed);
    const float k = 1.0f - std::exp(-(a.body.onGround ? 10.0f : 2.0f) * dt);
    a.body.vel.x += (wish.x - a.body.vel.x) * k;
    a.body.vel.z += (wish.z - a.body.vel.z) * k;

    const BlockId feet = w.get(static_cast<int>(std::floor(a.body.pos.x)), static_cast<int>(std::floor(a.body.pos.y + a.body.height * 0.4f)),
                               static_cast<int>(std::floor(a.body.pos.z)));
    a.body.inWater = isLiquid(feet);
    if (a.body.inWater) {
        a.body.vel.y = std::min(a.body.vel.y + 14.0f * dt, 2.0f); // paddle up to the surface
        if (a.body.hitWall) a.body.vel.y = 6.5f;
    } else {
        a.body.vel.y = std::max(a.body.vel.y - 26.0f * dt, -40.0f);
        if (a.body.onGround && a.body.hitWall && a.walking) a.body.vel.y = 7.6f; // hop up a step
    }
    a.body.integrate(w, dt);
    a.walkPhase += std::sqrt(a.body.vel.x * a.body.vel.x + a.body.vel.z * a.body.vel.z) * dt * 5.0f;
}

void Animals::update(World& w, const Vec3& player, float dt, SoundBank& sound, const Vec3& ear, const Vec3& earRight) {
    spawnTimer_ -= dt;
    if (spawning && spawnTimer_ <= 0) {
        spawnTimer_ = 2.5f + rand01() * 3.0f;
        if (static_cast<int>(animals_.size()) < MaxAnimals - 2) trySpawn(w, player);
    }
    for (std::size_t i = 0; i < animals_.size();) {
        Animal& a = animals_[i];
        const Vec3 off = a.body.pos - player;
        if (off.x * off.x + off.z * off.z > DespawnDistance * DespawnDistance || a.body.pos.y < -10) {
            destroy(a);
            animals_[i] = std::move(animals_.back());
            animals_.pop_back();
            continue;
        }
        const int cx = static_cast<int>(std::floor(a.body.pos.x)), cz = static_cast<int>(std::floor(a.body.pos.z));
        if (w.isLoaded(cx, cz)) think(a, w, dt);

        a.callTimer -= dt;
        if (a.callTimer <= 0) {
            a.callTimer = 6.0f + rand01() * 14.0f;
            sound.playAt(speciesInfo(a.species).call, a.body.pos + Vec3(0, a.body.height * 0.7f, 0), ear, earRight, 0.55f);
        }

        // Pose: body follows the heading, legs swing in pairs, a little bob.
        Transform& t = reg_.get<Transform>(a.root);
        const float moving = std::min(1.0f, std::sqrt(a.body.vel.x * a.body.vel.x + a.body.vel.z * a.body.vel.z) / 1.2f);
        t.position = a.body.pos + Vec3(0, std::fabs(std::sin(a.walkPhase)) * 0.04f * moving, 0);
        t.rotation = Quat::fromAxisAngle({0, 1, 0}, a.heading);
        const Model& m = models_[static_cast<int>(a.species)];
        for (std::size_t l = 0; l < a.legs.size(); ++l)
            reg_.get<Transform>(a.legs[l]).rotation = Quat::fromAxisAngle({1, 0, 0}, std::sin(a.walkPhase) * 0.6f * moving * m.legSide[l]);
        a.hurtFlash = std::max(0.0f, a.hurtFlash - dt);
        for (Entity e : a.meshes) reg_.get<MeshRenderer>(e).material.emissive = Vec3(0.9f, 0.1f, 0.05f) * (a.hurtFlash * 2.5f);
        ++i;
    }
}

int Animals::raycast(const Vec3& origin, const Vec3& dir, float maxDistance, float& distance) const {
    int best = -1;
    distance = maxDistance;
    for (std::size_t i = 0; i < animals_.size(); ++i) {
        const Body& b = animals_[i].body;
        const Vec3 lo(b.pos.x - b.halfWidth - 0.1f, b.pos.y, b.pos.z - b.halfWidth - 0.1f);
        const Vec3 hi(b.pos.x + b.halfWidth + 0.1f, b.pos.y + b.height, b.pos.z + b.halfWidth + 0.1f);
        float t0 = 0, t1 = distance;
        bool hit = true;
        for (int k = 0; k < 3 && hit; ++k) {
            if (std::fabs(dir[k]) < 1e-8f) {
                if (origin[k] < lo[k] || origin[k] > hi[k]) hit = false;
                continue;
            }
            float a = (lo[k] - origin[k]) / dir[k], c = (hi[k] - origin[k]) / dir[k];
            if (a > c) std::swap(a, c);
            t0 = std::max(t0, a);
            t1 = std::min(t1, c);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < distance) {
            distance = t0;
            best = static_cast<int>(i);
        }
    }
    return best;
}

Animals::HurtResult Animals::hurt(int index, float damage, const Vec3& from, SoundBank& sound, const Vec3& ear, const Vec3& earRight) {
    HurtResult r;
    if (index < 0 || index >= static_cast<int>(animals_.size())) return r;
    Animal& a = animals_[static_cast<std::size_t>(index)];
    const SpeciesInfo& si = speciesInfo(a.species);
    a.health -= damage;
    a.hurtFlash = 0.3f;
    a.panic = 5.0f;
    a.fleeFrom = from;
    Vec3 push = a.body.pos - from;
    push.y = 0;
    push = normalize(push) * 5.0f;
    a.body.vel = Vec3(push.x, 5.0f, push.z);
    r.where = a.body.pos + Vec3(0, a.body.height * 0.5f, 0);
    sound.playAt(Sfx::Hit, r.where, ear, earRight, 0.8f);
    sound.playAt(si.call, r.where, ear, earRight, 0.9f);
    if (a.health > 0) return r;
    r.killed = true;
    const float roll = rand01();
    switch (a.species) {
    case Species::Mossboar: r.drops.push_back({I::Wildmeat, roll < 0.5f ? 2 : 1, 0}); break;
    case Species::Puffhen:
        r.drops.push_back({I::Feather, roll < 0.5f ? 2 : 1, 0});
        r.drops.push_back({I::Wildmeat, 1, 0});
        break;
    case Species::Woolhorn:
        r.drops.push_back({I::Fleece, 1 + static_cast<int>(roll * 3), 0});
        r.drops.push_back({I::Wildmeat, 1, 0});
        break;
    default: break;
    }
    sound.playAt(Sfx::Pop, r.where, ear, earRight, 0.9f);
    destroy(a);
    animals_[static_cast<std::size_t>(index)] = std::move(animals_.back());
    animals_.pop_back();
    return r;
}

} // namespace elf
