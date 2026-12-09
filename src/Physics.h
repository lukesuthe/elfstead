// Axis-aligned boxes moving through the voxel world: used by the elf and by the animals.
#pragma once
#include <algorithm>
#include <cmath>

#include "World.h"

namespace elf {

struct Body {
    ke::Vec3 pos; // feet, centre
    ke::Vec3 vel;
    float halfWidth = 0.3f, height = 1.8f;
    bool onGround = false, inWater = false, hitWall = false;
    float landingSpeed = 0; // how fast it was falling when it last landed (set for one step)

    template <class F>
    void forEachSolid(const World& w, const ke::Vec3& p, F&& f) const {
        const int x0 = static_cast<int>(std::floor(p.x - halfWidth)), x1 = static_cast<int>(std::floor(p.x + halfWidth));
        const int y0 = static_cast<int>(std::floor(p.y)), y1 = static_cast<int>(std::floor(p.y + height));
        const int z0 = static_cast<int>(std::floor(p.z - halfWidth)), z1 = static_cast<int>(std::floor(p.z + halfWidth));
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z)
                for (int x = x0; x <= x1; ++x) {
                    if (!w.solidAt(x, y, z)) continue;
                    ke::Vec3 lo, hi;
                    if (w.isLoaded(x, z)) blockBox(w.get(x, y, z), lo, hi);
                    else lo = ke::Vec3(0.0f), hi = ke::Vec3(1.0f);
                    lo += ke::Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                    hi += ke::Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                    if (p.x + halfWidth > lo.x && p.x - halfWidth < hi.x && p.y + height > lo.y && p.y < hi.y &&
                        p.z + halfWidth > lo.z && p.z - halfWidth < hi.z)
                        f(lo, hi);
                }
    }

    bool collides(const World& w, const ke::Vec3& p) const {
        bool any = false;
        forEachSolid(w, p, [&](const ke::Vec3&, const ke::Vec3&) { any = true; });
        return any;
    }

    void moveAxis(const World& w, int axis, float delta) {
        if (delta == 0) return;
        ke::Vec3 p = pos;
        p[axis] += delta;
        if (!collides(w, p)) {
            pos = p;
            return;
        }
        // Stop flush against the nearest thing we ran into.
        const float eps = 0.001f;
        const float extentLo = axis == 1 ? 0.0f : halfWidth, extentHi = axis == 1 ? height : halfWidth;
        float limit = delta > 0 ? 1e30f : -1e30f;
        forEachSolid(w, p, [&](const ke::Vec3& lo, const ke::Vec3& hi) {
            if (delta > 0) limit = std::min(limit, lo[axis] - extentHi - eps);
            else limit = std::max(limit, hi[axis] + extentLo + eps);
        });
        ke::Vec3 q = pos;
        q[axis] = delta > 0 ? std::max(pos[axis], limit) : std::min(pos[axis], limit);
        if (!collides(w, q)) pos = q;
        if (axis == 1 && delta < 0) {
            onGround = true;
            landingSpeed = std::max(landingSpeed, -vel.y);
        }
        vel[axis] = 0;
        if (axis != 1) hitWall = true;
    }

    // Moves by vel*dt in small steps, vertical first.
    void integrate(const World& w, float dt) {
        onGround = false;
        hitWall = false;
        landingSpeed = 0;
        const ke::Vec3 move = vel * dt;
        const int steps = 1 + static_cast<int>(std::max({std::fabs(move.x), std::fabs(move.y), std::fabs(move.z)}) / 0.3f);
        for (int i = 0; i < steps; ++i) {
            moveAxis(w, 1, move.y / steps);
            moveAxis(w, 0, move.x / steps);
            moveAxis(w, 2, move.z / steps);
        }
    }

    bool overlapsBlock(int bx, int by, int bz) const {
        return pos.x + halfWidth > bx && pos.x - halfWidth < bx + 1 && pos.y + height > by && pos.y < by + 1 &&
               pos.z + halfWidth > bz && pos.z - halfWidth < bz + 1;
    }
};

} // namespace elf
