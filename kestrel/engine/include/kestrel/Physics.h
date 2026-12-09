// Kestrel physics: fixed-timestep rigid-body simulation over the ECS.
//
// Works on every entity that has Transform + Collider. Add a RigidBody to make it dynamic.
// Shapes: spheres and axis-aligned boxes. Solver: sequential impulses with
// restitution, Coulomb friction and positional correction.
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "kestrel/Components.h"
#include "kestrel/ECS.h"
#include "kestrel/Math.h"

namespace ke {

struct ContactInfo {
    Entity a = NullEntity, b = NullEntity;
    Vec3 point;          // world-space contact point
    Vec3 normal;         // unit vector pointing from a towards b
    float impulse = 0;   // total normal impulse applied this step (N*s); a measure of how hard the hit was
};

struct RaycastHit {
    Entity entity = NullEntity;
    float distance = 0;
    Vec3 point;
    Vec3 normal;
    explicit operator bool() const { return entity != NullEntity; }
};

class PhysicsWorld {
public:
    Vec3 gravity{0, -9.81f, 0};
    float fixedDt = 1.0f / 120.0f;
    int solverIterations = 10;

    // Advance the simulation by frame time `dt` using as many fixed steps as needed.
    // Returns the number of fixed steps taken.
    int update(Registry& reg, float dt);

    // Run exactly one fixed step of length `dt`.
    void step(Registry& reg, float dt);

    // Contacts found during the most recent step.
    const std::vector<ContactInfo>& contacts() const { return contacts_; }

    // Closest collider hit by the ray, optionally skipping one entity (e.g. the player).
    RaycastHit raycast(Registry& reg, const Vec3& origin, const Vec3& direction, float maxDistance = 1000.0f,
                       Entity ignore = NullEntity) const;

private:
    float accumulator_ = 0;
    std::vector<ContactInfo> contacts_;
    // Normal impulse each touching pair needed last step; reused as the starting guess ("warm starting"),
    // which is what lets tall stacks settle instead of slowly sinking into each other.
    std::unordered_map<std::uint64_t, float> warm_;
};

} // namespace ke
