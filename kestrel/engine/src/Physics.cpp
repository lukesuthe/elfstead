#include "kestrel/Physics.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ke {
namespace {

struct Body {
    Entity e = NullEntity;
    Transform* t = nullptr;
    Collider* c = nullptr;
    RigidBody* rb = nullptr; // null => static
    float invMass = 0;
    float invInertia = 0;    // scalar; non-zero only for dynamic spheres
    Vec3 he;                 // half extents of the bounding box
};

struct Contact {
    int a = 0, b = 0;
    Vec3 n;         // from a to b
    Vec3 p;
    float pen = 0;
    float bias = 0; // target separating speed from restitution
    float accN = 0; // accumulated normal impulse
    Vec3 accT;      // accumulated friction impulse
    float mu = 0;
};

const float kSlop = 0.005f;          // penetration allowed before positional correction kicks in
const float kCorrection = 0.6f;      // fraction of the remaining penetration removed per step
const float kBounceThreshold = 1.0f; // below this closing speed (m/s) contacts do not bounce
const float kWarmStart = 0.9f;       // fraction of last step's normal impulse reused as the initial guess
const float kFlushStep = 0.03f;      // box-box: tiny vertical overlaps resolve vertically (no snagging on seams)

bool sphereSphere(const Body& A, const Body& B, Contact& c) {
    Vec3 d = B.t->position - A.t->position;
    float r = A.c->radius + B.c->radius;
    float d2 = lengthSq(d);
    if (d2 >= r * r) return false;
    float dist = std::sqrt(d2);
    c.n = dist > 1e-6f ? d / dist : Vec3(0, 1, 0);
    c.pen = r - dist;
    c.p = A.t->position + c.n * (A.c->radius - c.pen * 0.5f);
    return true;
}

// A is the sphere, B is the box.
bool sphereBox(const Body& A, const Body& B, Contact& c) {
    const Vec3 ps = A.t->position;
    const Vec3 pb = B.t->position;
    const float r = A.c->radius;
    Vec3 closest = vmax(pb - B.he, vmin(ps, pb + B.he));
    Vec3 d = closest - ps;
    float d2 = lengthSq(d);
    if (d2 >= r * r) return false;
    if (d2 > 1e-10f) {
        float dist = std::sqrt(d2);
        c.n = d / dist;
        c.pen = r - dist;
        c.p = closest;
        return true;
    }
    // Sphere centre is inside the box: push out along the axis of least penetration.
    Vec3 local = ps - pb;
    int axis = 0;
    float best = 1e30f;
    for (int i = 0; i < 3; ++i) {
        float depth = B.he[i] - std::fabs(local[i]);
        if (depth < best) {
            best = depth;
            axis = i;
        }
    }
    Vec3 n;
    n[axis] = local[axis] >= 0 ? -1.0f : 1.0f; // from sphere towards box interior
    c.n = n;
    c.pen = r + best;
    c.p = ps;
    return true;
}

bool boxBox(const Body& A, const Body& B, Contact& c) {
    Vec3 d = B.t->position - A.t->position;
    Vec3 overlap = (A.he + B.he) - vabs(d);
    if (overlap.x <= 0 || overlap.y <= 0 || overlap.z <= 0) return false;
    int axis = 0;
    if (overlap.y < overlap[axis]) axis = 1;
    if (overlap.z < overlap[axis]) axis = 2;
    if (overlap.y < kFlushStep) axis = 1;
    Vec3 n;
    n[axis] = d[axis] >= 0 ? 1.0f : -1.0f;
    c.n = n;
    c.pen = overlap[axis];
    // Contact point: centre of the overlapping region.
    Vec3 lo = vmax(A.t->position - A.he, B.t->position - B.he);
    Vec3 hi = vmin(A.t->position + A.he, B.t->position + B.he);
    c.p = (lo + hi) * 0.5f;
    return true;
}

bool collide(const std::vector<Body>& bodies, int i, int j, Contact& c) {
    const Body& A = bodies[i];
    const Body& B = bodies[j];
    // Cheap bounding-box rejection first.
    Vec3 d = vabs(B.t->position - A.t->position);
    Vec3 r = A.he + B.he;
    if (d.x > r.x || d.y > r.y || d.z > r.z) return false;

    const bool sa = A.c->shape == Collider::Shape::Sphere;
    const bool sb = B.c->shape == Collider::Shape::Sphere;
    c.a = i;
    c.b = j;
    if (sa && sb) return sphereSphere(A, B, c);
    if (!sa && !sb) return boxBox(A, B, c);
    if (sa) return sphereBox(A, B, c);
    // Box vs sphere: solve as sphere vs box, then flip so the normal still points a -> b.
    if (!sphereBox(B, A, c)) return false;
    c.n = -c.n;
    return true;
}

Vec3 pointVelocity(const Body& b, const Vec3& r) {
    if (!b.rb) return Vec3();
    return b.rb->velocity + cross(b.rb->angularVelocity, r);
}

void applyImpulse(Body& b, const Vec3& r, const Vec3& impulse) {
    if (!b.rb) return;
    b.rb->velocity += impulse * b.invMass;
    b.rb->angularVelocity += cross(r, impulse) * b.invInertia;
}

std::uint64_t pairKey(Entity a, Entity b) {
    if (a > b) std::swap(a, b);
    return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
}

float effectiveMass(const Body& A, const Body& B, const Vec3& rA, const Vec3& rB, const Vec3& dir) {
    return A.invMass + B.invMass + A.invInertia * lengthSq(cross(rA, dir)) + B.invInertia * lengthSq(cross(rB, dir));
}

} // namespace

int PhysicsWorld::update(Registry& reg, float dt) {
    accumulator_ += std::min(dt, 0.1f); // avoid the "spiral of death" after a long hitch
    int steps = 0;
    while (accumulator_ >= fixedDt) {
        step(reg, fixedDt);
        accumulator_ -= fixedDt;
        ++steps;
    }
    return steps;
}

void PhysicsWorld::step(Registry& reg, float dt) {
    // 1. Gather bodies.
    std::vector<Body> bodies;
    bodies.reserve(reg.count<Collider>());
    reg.view<Collider, Transform>([&](Entity e, Collider& c, Transform& t) {
        Body b;
        b.e = e;
        b.t = &t;
        b.c = &c;
        b.he = c.shape == Collider::Shape::Sphere ? Vec3(c.radius) : c.halfExtents;
        RigidBody* rb = reg.tryGet<RigidBody>(e);
        if (rb && rb->mass > 0) {
            b.rb = rb;
            b.invMass = 1.0f / rb->mass;
            if (c.shape == Collider::Shape::Sphere) b.invInertia = 1.0f / (0.4f * rb->mass * c.radius * c.radius);
        }
        bodies.push_back(b);
    });

    // 2. Integrate forces into velocities.
    for (Body& b : bodies) {
        if (!b.rb) continue;
        RigidBody& rb = *b.rb;
        rb.grounded = false;
        rb.velocity += gravity * (rb.gravityScale * dt);
        rb.velocity *= 1.0f / (1.0f + rb.linearDamping * dt);
        rb.angularVelocity *= 1.0f / (1.0f + rb.angularDamping * dt);
    }

    // 3. Find contacts (brute-force pairs; fine for a few hundred bodies).
    std::vector<Contact> contacts;
    const int n = static_cast<int>(bodies.size());
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (!bodies[i].rb && !bodies[j].rb) continue;
            Contact c;
            if (!collide(bodies, i, j, c)) continue;
            const Body& A = bodies[c.a];
            const Body& B = bodies[c.b];
            Vec3 rA = c.p - A.t->position, rB = c.p - B.t->position;
            float vn = dot(pointVelocity(B, rB) - pointVelocity(A, rA), c.n);
            float e = std::min(A.c->restitution, B.c->restitution);
            c.bias = vn < -kBounceThreshold ? -e * vn : 0.0f;
            c.mu = std::sqrt(std::max(0.0f, A.c->friction * B.c->friction));
            auto warm = warm_.find(pairKey(A.e, B.e));
            if (warm != warm_.end()) c.accN = warm->second * kWarmStart;
            contacts.push_back(c);
        }
    }

    // 4. Solve velocities. Start from last step's impulses for pairs that were already touching.
    for (Contact& c : contacts) {
        if (c.accN <= 0) continue;
        Body& A = bodies[c.a];
        Body& B = bodies[c.b];
        applyImpulse(A, c.p - A.t->position, c.n * -c.accN);
        applyImpulse(B, c.p - B.t->position, c.n * c.accN);
    }
    for (int it = 0; it < solverIterations; ++it) {
        for (Contact& c : contacts) {
            Body& A = bodies[c.a];
            Body& B = bodies[c.b];
            Vec3 rA = c.p - A.t->position, rB = c.p - B.t->position;

            // Normal impulse: stop the bodies approaching (plus bounce).
            Vec3 rel = pointVelocity(B, rB) - pointVelocity(A, rA);
            float vn = dot(rel, c.n);
            float dj = -(vn - c.bias) / effectiveMass(A, B, rA, rB, c.n);
            float newAcc = std::max(c.accN + dj, 0.0f);
            dj = newAcc - c.accN;
            c.accN = newAcc;
            applyImpulse(A, rA, c.n * -dj);
            applyImpulse(B, rB, c.n * dj);

            // Friction impulse: oppose sliding, limited by mu * normal impulse.
            if (c.mu <= 0) continue;
            rel = pointVelocity(B, rB) - pointVelocity(A, rA);
            Vec3 vt = rel - c.n * dot(rel, c.n);
            float vtLen = length(vt);
            if (vtLen < 1e-6f) continue;
            Vec3 tdir = vt / vtLen;
            float jt = -vtLen / effectiveMass(A, B, rA, rB, tdir);
            Vec3 newAccT = c.accT + tdir * jt;
            float maxF = c.mu * c.accN;
            float lenT = length(newAccT);
            if (lenT > maxF) newAccT = newAccT * (lenT > 1e-9f ? maxF / lenT : 0.0f);
            Vec3 dT = newAccT - c.accT;
            c.accT = newAccT;
            applyImpulse(A, rA, -dT);
            applyImpulse(B, rB, dT);
        }
    }

    // 5. Integrate positions using the solved velocities (semi-implicit Euler).
    for (Body& b : bodies) {
        if (!b.rb) continue;
        b.t->position += b.rb->velocity * dt;
        if (b.invInertia > 0 && lengthSq(b.rb->angularVelocity) > 1e-10f)
            b.t->rotation = b.t->rotation.integrated(b.rb->angularVelocity, dt);
    }

    // 6. Positional correction, grounded flags, contact report.
    contacts_.clear();
    contacts_.reserve(contacts.size());
    warm_.clear();
    for (const Contact& c : contacts) {
        Body& A = bodies[c.a];
        Body& B = bodies[c.b];
        float invSum = A.invMass + B.invMass;
        if (invSum > 0) {
            Vec3 corr = c.n * (std::max(c.pen - kSlop, 0.0f) * kCorrection / invSum);
            if (A.rb) A.t->position -= corr * A.invMass;
            if (B.rb) B.t->position += corr * B.invMass;
        }
        if (A.rb && c.n.y < -0.6f) A.rb->grounded = true; // b is underneath a
        if (B.rb && c.n.y > 0.6f) B.rb->grounded = true;  // a is underneath b

        warm_[pairKey(A.e, B.e)] = c.accN;

        ContactInfo info;
        info.a = A.e;
        info.b = B.e;
        info.point = c.p;
        info.normal = c.n;
        info.impulse = c.accN;
        contacts_.push_back(info);
    }
}

RaycastHit PhysicsWorld::raycast(Registry& reg, const Vec3& origin, const Vec3& direction, float maxDistance,
                                 Entity ignore) const {
    RaycastHit best;
    best.distance = maxDistance;
    const Vec3 dir = normalize(direction);
    if (lengthSq(dir) == 0) return best;

    reg.view<Collider, Transform>([&](Entity e, Collider& c, Transform& t) {
        if (e == ignore) return;
        if (c.shape == Collider::Shape::Sphere) {
            Vec3 oc = origin - t.position;
            float b = dot(oc, dir);
            float cc = lengthSq(oc) - c.radius * c.radius;
            float disc = b * b - cc;
            if (disc < 0) return;
            float tHit = -b - std::sqrt(disc);
            if (tHit < 0 || tHit >= best.distance) return;
            best.entity = e;
            best.distance = tHit;
            best.point = origin + dir * tHit;
            best.normal = normalize(best.point - t.position);
        } else {
            // Slab test against the axis-aligned box.
            Vec3 lo = t.position - c.halfExtents, hi = t.position + c.halfExtents;
            float tMin = 0, tMax = best.distance;
            int hitAxis = -1;
            float hitSign = 0;
            for (int i = 0; i < 3; ++i) {
                if (std::fabs(dir[i]) < 1e-8f) {
                    if (origin[i] < lo[i] || origin[i] > hi[i]) return;
                    continue;
                }
                float inv = 1.0f / dir[i];
                float t0 = (lo[i] - origin[i]) * inv, t1 = (hi[i] - origin[i]) * inv;
                float sign = -1.0f;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    sign = 1.0f;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitAxis = i;
                    hitSign = sign;
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) return;
            }
            if (hitAxis < 0) return; // ray starts inside the box
            best.entity = e;
            best.distance = tMin;
            best.point = origin + dir * tMin;
            Vec3 nrm;
            nrm[hitAxis] = hitSign;
            best.normal = nrm;
        }
    });
    return best;
}

} // namespace ke
