// Headless tests for the parts of the engine that do not need a GPU: math, ECS, physics.
#include <cmath>
#include <cstdio>

#include "kestrel/Components.h"
#include "kestrel/ECS.h"
#include "kestrel/Math.h"
#include "kestrel/Physics.h"

using namespace ke;

static int g_failed = 0, g_passed = 0;
#define CHECK(cond)                                                             \
    do {                                                                        \
        if (cond) ++g_passed;                                                   \
        else {                                                                  \
            ++g_failed;                                                         \
            std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                       \
    } while (0)

static bool approx(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
static bool approx(const Vec3& a, const Vec3& b, float eps = 1e-4f) { return length(a - b) <= eps; }

static void testMath() {
    CHECK(approx(cross({1, 0, 0}, {0, 1, 0}), {0, 0, 1}));
    CHECK(approx(length(normalize({3, 4, 12})), 1.0f));
    CHECK(approx(normalize(Vec3()), Vec3())); // no NaN for zero input

    // inverse(M) * M == identity for a general TRS + projection matrix
    Mat4 m = Mat4::perspective(radians(60), 1.5f, 0.1f, 100.0f) * Mat4::lookAt({1, 2, 3}, {0, 0, -4}, {0, 1, 0}) *
             Mat4::translate({3, -2, 5}) * Quat::fromAxisAngle({1, 2, 3}, 0.7f).toMat4() * Mat4::scale({2, 0.5f, 3});
    Mat4 id = inverse(m) * m;
    bool ok = true;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) ok = ok && approx(id(r, c), r == c ? 1.0f : 0.0f, 2e-3f);
    CHECK(ok);

    // Rotating +X by 90 degrees about +Y gives -Z (right-handed), by quaternion and by matrix.
    Quat q = Quat::fromAxisAngle({0, 1, 0}, PI / 2);
    CHECK(approx(q.rotate({1, 0, 0}), {0, 0, -1}));
    CHECK(approx(q.toMat4().transformDir({1, 0, 0}), {0, 0, -1}));
    // Quaternion product composes like matrices do.
    Quat a = Quat::fromAxisAngle({1, 0, 0}, 0.4f), b = Quat::fromAxisAngle({0, 0, 1}, -1.1f);
    CHECK(approx((a * b).rotate({0.3f, 0.5f, -0.2f}), a.rotate(b.rotate({0.3f, 0.5f, -0.2f}))));
    // Integrating a constant spin of pi/2 rad/s for one second turns the body 90 degrees.
    Quat spin;
    for (int i = 0; i < 1000; ++i) spin = spin.integrated({0, PI / 2, 0}, 0.001f);
    CHECK(approx(spin.rotate({1, 0, 0}), {0, 0, -1}, 1e-3f));

    // View matrix puts a point straight ahead of the camera on the -Z axis.
    Mat4 view = Mat4::lookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0});
    CHECK(approx(view.transformPoint({0, 0, 0}), {0, 0, -5}));
    // Projection maps the near plane to z = -1 and the far plane to z = +1.
    Mat4 proj = Mat4::perspective(radians(90), 1.0f, 1.0f, 10.0f);
    CHECK(approx(proj.transformPoint({0, 0, -1}).z, -1.0f));
    CHECK(approx(proj.transformPoint({0, 0, -10}).z, 1.0f, 1e-3f));
    CHECK(approx(proj.transformPoint({1, 1, -1}), {1, 1, -1})); // 90 degree fov: edge of view at x = -z
    Mat4 o = Mat4::ortho(-2, 2, -1, 1, 0, 10);
    CHECK(approx(o.transformPoint({2, 1, -10}), {1, 1, 1}));

    // Transform composes scale, then rotation, then translation.
    Transform t;
    t.position = {1, 2, 3};
    t.rotation = q;
    t.scale = {2, 2, 2};
    CHECK(approx(t.matrix().transformPoint({1, 0, 0}), {1, 2, 1}));
}

struct Tag {
    int value = 0;
};

static void testECS() {
    Registry reg;
    Entity a = reg.create(), b = reg.create(), c = reg.create();
    reg.add<Transform>(a).position = {1, 0, 0};
    reg.add<Transform>(b).position = {2, 0, 0};
    reg.add<Transform>(c).position = {3, 0, 0};
    reg.add<Tag>(a).value = 10;
    reg.add<Tag>(c).value = 30;
    CHECK(reg.size() == 3);
    CHECK(reg.has<Tag>(a) && !reg.has<Tag>(b));
    CHECK(reg.count<Transform>() == 3 && reg.count<Tag>() == 2);

    int visits = 0, sum = 0;
    reg.view<Transform, Tag>([&](Entity, Transform& t, Tag& tag) {
        ++visits;
        sum += tag.value + static_cast<int>(t.position.x);
    });
    CHECK(visits == 2 && sum == 44);

    // Removing from the middle keeps the remaining components intact (swap-remove).
    reg.remove<Transform>(a);
    CHECK(!reg.has<Transform>(a) && approx(reg.get<Transform>(c).position.x, 3.0f) && approx(reg.get<Transform>(b).position.x, 2.0f));

    reg.destroy(c);
    CHECK(!reg.valid(c) && reg.size() == 2 && reg.count<Tag>() == 1);
    Entity d = reg.create(); // recycles c's id, but must come back clean
    CHECK(d == c && !reg.has<Tag>(d) && !reg.has<Transform>(d));

    // Scene graph: child transform is relative to its parent.
    Entity parent = reg.create(), child = reg.create();
    reg.add<Transform>(parent).position = {0, 5, 0};
    reg.get<Transform>(parent).rotation = Quat::fromAxisAngle({0, 1, 0}, PI / 2);
    reg.add<Transform>(child).position = {1, 0, 0};
    reg.add<Parent>(child).entity = parent;
    CHECK(approx(worldMatrix(reg, child).translation(), {0, 5, -1}));

    reg.clear();
    CHECK(reg.size() == 0 && reg.count<Transform>() == 0);
}

static Entity makeBox(Registry& reg, Vec3 pos, Vec3 he, float mass) {
    Entity e = reg.create();
    reg.add<Transform>(e).position = pos;
    reg.add<Collider>(e, Collider::box(he));
    if (mass > 0) reg.add<RigidBody>(e).mass = mass;
    return e;
}
static Entity makeBall(Registry& reg, Vec3 pos, float r, float mass, float restitution = 0.4f) {
    Entity e = reg.create();
    reg.add<Transform>(e).position = pos;
    reg.add<Collider>(e, Collider::sphere(r, restitution));
    reg.add<RigidBody>(e).mass = mass;
    return e;
}
static void simulate(PhysicsWorld& w, Registry& reg, float seconds) {
    int steps = static_cast<int>(seconds / w.fixedDt);
    for (int i = 0; i < steps; ++i) w.step(reg, w.fixedDt);
}

static void testPhysics() {
    // Free fall matches y = y0 - g t^2 / 2 (no damping).
    {
        Registry reg;
        PhysicsWorld w;
        Entity ball = makeBall(reg, {0, 100, 0}, 0.5f, 1);
        reg.get<RigidBody>(ball).linearDamping = 0;
        simulate(w, reg, 1.0f);
        CHECK(approx(reg.get<Transform>(ball).position.y, 100.0f - 0.5f * 9.81f, 0.06f));
    }
    // A dropped ball comes to rest on the ground, and a box too.
    {
        Registry reg;
        PhysicsWorld w;
        makeBox(reg, {0, -0.5f, 0}, {20, 0.5f, 20}, 0);
        Entity ball = makeBall(reg, {0, 3, 0}, 0.5f, 1);
        Entity box = makeBox(reg, {3, 2, 0}, Vec3(0.5f), 2);
        simulate(w, reg, 6.0f);
        CHECK(approx(reg.get<Transform>(ball).position.y, 0.5f, 0.02f));
        CHECK(length(reg.get<RigidBody>(ball).velocity) < 0.05f);
        CHECK(approx(reg.get<Transform>(box).position.y, 0.5f, 0.02f));
        CHECK(reg.get<RigidBody>(box).grounded && reg.get<RigidBody>(ball).grounded);
    }
    // A ball bounces: after the first impact it rises, but not above the drop height.
    {
        Registry reg;
        PhysicsWorld w;
        Entity floor = makeBox(reg, {0, -0.5f, 0}, {20, 0.5f, 20}, 0);
        reg.get<Collider>(floor).restitution = 0.8f;
        Entity ball = makeBall(reg, {0, 3, 0}, 0.5f, 1, 0.8f);
        float peak = 0;
        bool hit = false;
        for (int i = 0; i < 360; ++i) {
            w.step(reg, w.fixedDt);
            float y = reg.get<Transform>(ball).position.y;
            if (reg.get<RigidBody>(ball).velocity.y > 0) hit = true;
            if (hit) peak = std::max(peak, y);
        }
        CHECK(hit && peak > 1.5f && peak < 3.0f);
    }
    // A stack of five crates stays standing.
    {
        Registry reg;
        PhysicsWorld w;
        makeBox(reg, {0, -0.5f, 0}, {20, 0.5f, 20}, 0);
        Entity crates[5];
        for (int i = 0; i < 5; ++i) crates[i] = makeBox(reg, {0, 0.5f + static_cast<float>(i), 0}, Vec3(0.5f), 4);
        simulate(w, reg, 8.0f);
        bool stable = true;
        for (int i = 0; i < 5; ++i) {
            Vec3 p = reg.get<Transform>(crates[i]).position;
            stable = stable && approx(p, {0, 0.5f + static_cast<float>(i), 0}, 0.05f);
        }
        CHECK(stable);
    }
    // Head-on collision of equal balls conserves momentum.
    {
        Registry reg;
        PhysicsWorld w;
        w.gravity = Vec3();
        Entity a = makeBall(reg, {-2, 0, 0}, 0.5f, 2), b = makeBall(reg, {2, 0, 0}, 0.5f, 2);
        reg.get<RigidBody>(a).velocity = {3, 0, 0};
        reg.get<RigidBody>(a).linearDamping = reg.get<RigidBody>(b).linearDamping = 0;
        simulate(w, reg, 2.0f);
        Vec3 va = reg.get<RigidBody>(a).velocity, vb = reg.get<RigidBody>(b).velocity;
        CHECK(approx(va.x * 2 + vb.x * 2, 6.0f, 1e-3f)); // total momentum unchanged
        CHECK(vb.x > va.x && vb.x > 1.5f);             // b was knocked forward
        CHECK(reg.get<Transform>(b).position.x - reg.get<Transform>(a).position.x >= 0.99f); // not overlapping
    }
    // Friction: a sliding box stops, and a ball pushed along the floor starts rolling.
    {
        Registry reg;
        PhysicsWorld w;
        makeBox(reg, {0, -0.5f, 0}, {50, 0.5f, 50}, 0);
        Entity box = makeBox(reg, {0, 0.5f, 0}, Vec3(0.5f), 2);
        reg.get<RigidBody>(box).velocity = {4, 0, 0};
        Entity ball = makeBall(reg, {0, 0.5f, 5}, 0.5f, 1);
        reg.get<RigidBody>(ball).velocity = {4, 0, 0};
        simulate(w, reg, 3.0f);
        CHECK(std::fabs(reg.get<RigidBody>(box).velocity.x) < 0.05f);
        CHECK(reg.get<Transform>(box).position.x > 0.5f && reg.get<Transform>(box).position.x < 4.0f);
        RigidBody& rb = reg.get<RigidBody>(ball);
        // Rolling without slipping along +X means spinning about -Z with |w| = v / r.
        CHECK(rb.velocity.x > 0.5f && rb.angularVelocity.z < 0);
        CHECK(approx(-rb.angularVelocity.z * 0.5f, rb.velocity.x, 0.15f));
    }
    // A fast heavy ball knocks a crate off a ledge; static geometry never moves.
    {
        Registry reg;
        PhysicsWorld w;
        Entity ground = makeBox(reg, {0, -0.5f, 0}, {20, 0.5f, 20}, 0);
        Entity crate = makeBox(reg, {0, 0.5f, 0}, Vec3(0.5f), 1);
        Entity ball = makeBall(reg, {-5, 0.6f, 0}, 0.3f, 5);
        reg.get<RigidBody>(ball).velocity = {20, 0, 0};
        simulate(w, reg, 1.0f);
        CHECK(reg.get<Transform>(crate).position.x > 1.0f);
        CHECK(approx(reg.get<Transform>(ground).position, {0, -0.5f, 0}, 0.0f));
    }
    // Raycasts.
    {
        Registry reg;
        PhysicsWorld w;
        Entity box = makeBox(reg, {0, 0, -10}, {1, 1, 1}, 0);
        Entity ball = makeBall(reg, {5, 0, 0}, 1.0f, 1);
        RaycastHit h = w.raycast(reg, {0, 0, 0}, {0, 0, -1});
        CHECK(h && h.entity == box && approx(h.distance, 9.0f) && approx(h.normal, {0, 0, 1}));
        h = w.raycast(reg, {0, 0, 0}, {1, 0, 0});
        CHECK(h && h.entity == ball && approx(h.distance, 4.0f) && approx(h.normal, {-1, 0, 0}));
        CHECK(!w.raycast(reg, {0, 0, 0}, {0, 1, 0}));          // nothing above
        CHECK(!w.raycast(reg, {0, 0, 0}, {0, 0, -1}, 5.0f));   // out of range
        CHECK(!w.raycast(reg, {0, 0, 0}, {1, 0, 0}, 100, ball)); // ignored entity
    }
}

int main() {
    testMath();
    testECS();
    testPhysics();
    std::printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
