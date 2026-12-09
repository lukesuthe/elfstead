// Kestrel demo: a first-person physics sandbox.
//
//   WASD  move        Space  jump         Shift  sprint
//   Mouse look        LMB    throw a ball RMB    force-push what you aim at
//   E     drop crate  R      reset scene  Esc    release mouse / quit
//
// Command line (used for automated testing):
//   --screenshot out.ppm   run a scripted sequence, save one frame and exit
//   --frames N             number of frames to simulate before the screenshot (default 150)
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <string>
#include <vector>

#include "kestrel/Kestrel.h"

using namespace ke;

namespace {

struct Demo {
    Registry reg;
    PhysicsWorld physics;
    std::shared_ptr<Mesh> cube, sphere;
    Entity player = NullEntity;
    Entity pivot = NullEntity; // parent of the orbiting light
    std::deque<Entity> thrown; // balls and crates spawned by the player, oldest first

    static Material mat(const Vec3& albedo, float specular = 0.3f, float shininess = 32.0f) {
        Material m;
        m.albedo = albedo;
        m.specular = specular;
        m.shininess = shininess;
        return m;
    }

    // mass == 0 makes a static box.
    Entity addBox(const Vec3& pos, const Vec3& halfExtents, const Material& m, float mass = 0.0f,
                  float restitution = 0.15f, float friction = 0.7f) {
        Entity e = reg.create();
        Transform& t = reg.add<Transform>(e);
        t.position = pos;
        t.scale = halfExtents * 2.0f;
        MeshRenderer& mr = reg.add<MeshRenderer>(e);
        mr.mesh = cube;
        mr.material = m;
        reg.add<Collider>(e, Collider::box(halfExtents, restitution, friction));
        if (mass > 0) reg.add<RigidBody>(e).mass = mass;
        return e;
    }

    Entity addBall(const Vec3& pos, float radius, const Material& m, float mass, const Vec3& velocity = Vec3()) {
        Entity e = reg.create();
        Transform& t = reg.add<Transform>(e);
        t.position = pos;
        t.scale = Vec3(radius * 2.0f);
        MeshRenderer& mr = reg.add<MeshRenderer>(e);
        mr.mesh = sphere;
        mr.material = m;
        reg.add<Collider>(e, Collider::sphere(radius, 0.55f, 0.6f));
        RigidBody& rb = reg.add<RigidBody>(e);
        rb.mass = mass;
        rb.velocity = velocity;
        return e;
    }

    // A glowing bulb: point light + small emissive sphere. Returns the entity.
    Entity addLight(const Vec3& pos, const Vec3& color, float intensity, float radius) {
        Entity e = reg.create();
        Transform& t = reg.add<Transform>(e);
        t.position = pos;
        t.scale = Vec3(0.3f);
        PointLight& l = reg.add<PointLight>(e);
        l.color = color;
        l.intensity = intensity;
        l.radius = radius;
        MeshRenderer& mr = reg.add<MeshRenderer>(e);
        mr.mesh = sphere;
        mr.material.albedo = Vec3(0.0f);
        mr.material.emissive = color * 3.0f;
        mr.castsShadow = false;
        return e;
    }

    void build() {
        reg.clear();
        thrown.clear();

        // Ground: one big static box whose top face is at y = 0.
        Material ground = mat({0.50f, 0.56f, 0.50f}, 0.08f, 16.0f);
        ground.checker = 0.5f;
        addBox({0, -0.5f, 0}, {40, 0.5f, 40}, ground, 0, 0.6f, 0.8f);

        // Back wall and three stepping platforms.
        Material stone = mat({0.62f, 0.60f, 0.58f}, 0.1f, 12.0f);
        stone.checker = 1.0f;
        addBox({0, 1.5f, -17}, {12, 1.5f, 0.5f}, stone);
        for (int i = 0; i < 3; ++i) {
            float h = 0.8f * static_cast<float>(i + 1);
            addBox({-7.0f - 3.2f * static_cast<float>(i), h * 0.5f, -4.0f}, {1.5f, h * 0.5f, 1.5f}, stone);
        }

        // Crate pyramid.
        const Vec3 crateColors[3] = {{0.85f, 0.45f, 0.20f}, {0.80f, 0.62f, 0.25f}, {0.70f, 0.32f, 0.22f}};
        const int rows = 5;
        for (int row = 0; row < rows; ++row) {
            int count = rows - row;
            for (int i = 0; i < count; ++i) {
                float x = (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * 1.02f;
                addBox({x, 0.5f + static_cast<float>(row) * 1.0f, -8.0f}, Vec3(0.5f), mat(crateColors[(row + i) % 3]), 4.0f);
            }
        }

        // A tall, wobbly tower.
        for (int i = 0; i < 6; ++i)
            addBox({7.0f, 0.4f + 0.8f * static_cast<float>(i), -6.0f}, Vec3(0.4f), mat({0.30f, 0.55f, 0.80f}, 0.5f, 48.0f), 2.5f);

        // Some balls to kick around.
        const Vec3 ballColors[4] = {{0.9f, 0.2f, 0.25f}, {0.2f, 0.75f, 0.4f}, {0.95f, 0.8f, 0.2f}, {0.6f, 0.35f, 0.85f}};
        for (int i = 0; i < 4; ++i)
            addBall({3.5f + 1.4f * static_cast<float>(i), 0.5f, 1.0f}, 0.5f, mat(ballColors[i], 0.8f, 96.0f), 3.0f);

        // Lights: two fixed bulbs, plus one orbiting the pyramid via the scene graph.
        addLight({-10.2f, 3.4f, -4.0f}, {1.0f, 0.55f, 0.25f}, 14.0f, 12.0f);
        addLight({7.0f, 5.6f, -6.0f}, {0.35f, 0.6f, 1.0f}, 14.0f, 12.0f);
        pivot = reg.create();
        reg.add<Transform>(pivot).position = {0, 1.6f, -8.0f};
        Entity orbiter = addLight({5.5f, 0, 0}, {0.55f, 1.0f, 0.6f}, 12.0f, 11.0f);
        reg.add<Parent>(orbiter).entity = pivot;

        // The player: an invisible, frictionless box the camera rides on.
        player = reg.create();
        reg.add<Transform>(player).position = {0, 0.9f, 4.0f};
        reg.add<Collider>(player, Collider::box({0.3f, 0.9f, 0.3f}, 0.0f, 0.0f));
        RigidBody& rb = reg.add<RigidBody>(player);
        rb.mass = 80.0f;
        rb.linearDamping = 0.0f;
    }

    void remember(Entity e) {
        thrown.push_back(e);
        while (thrown.size() > 120) { // keep the body count bounded
            reg.destroy(thrown.front());
            thrown.pop_front();
        }
    }

    void throwBall(const Camera& cam) {
        Vec3 f = cam.forward();
        Vec3 inherit = reg.get<RigidBody>(player).velocity;
        remember(addBall(cam.position + f * 0.8f, 0.18f, mat({0.92f, 0.92f, 0.95f}, 1.0f, 128.0f), 2.5f, f * 24.0f + inherit));
    }

    void dropCrate(const Camera& cam) {
        Vec3 f = cam.forward();
        Vec3 pos = cam.position + Vec3(f.x, 0, f.z) * 2.5f + Vec3(0, 1.0f, 0);
        remember(addBox(pos, Vec3(0.5f), mat({0.55f, 0.75f, 0.35f}), 4.0f));
    }

    void forcePush(const Camera& cam) {
        RaycastHit hit = physics.raycast(reg, cam.position, cam.forward(), 30.0f, player);
        if (!hit) return;
        if (RigidBody* rb = reg.tryGet<RigidBody>(hit.entity))
            rb->applyImpulse((cam.forward() * 9.0f + Vec3(0, 3.5f, 0)) * rb->mass);
    }

    // Walk/jump by steering the player's rigid body.
    void movePlayer(const Input& in, const Camera& cam, float dt) {
        RigidBody& rb = reg.get<RigidBody>(player);
        Vec3 fwd(std::sin(cam.yaw), 0, -std::cos(cam.yaw));
        Vec3 wish = fwd * (static_cast<float>(in.keyDown(Key::W)) - static_cast<float>(in.keyDown(Key::S))) +
                    cam.right() * (static_cast<float>(in.keyDown(Key::D)) - static_cast<float>(in.keyDown(Key::A)));
        wish = normalize(wish) * (in.keyDown(Key::LeftShift) ? 8.5f : 5.0f);
        float response = rb.grounded ? 12.0f : 2.5f; // less steering in the air
        float k = 1.0f - std::exp(-response * dt);
        rb.velocity.x += (wish.x - rb.velocity.x) * k;
        rb.velocity.z += (wish.z - rb.velocity.z) * k;
        if (in.keyPressed(Key::Space) && rb.grounded) rb.velocity.y = 5.6f;
    }

    // Remove bodies that fell off the world; respawn the player.
    void cleanup() {
        std::vector<Entity> dead;
        reg.view<RigidBody, Transform>([&](Entity e, RigidBody& rb, Transform& t) {
            if (t.position.y > -25.0f) return;
            if (e == player) {
                t.position = {0, 2.0f, 4.0f};
                rb.velocity = Vec3();
            } else {
                dead.push_back(e);
            }
        });
        for (Entity e : dead) {
            for (auto it = thrown.begin(); it != thrown.end(); ++it)
                if (*it == e) {
                    thrown.erase(it);
                    break;
                }
            reg.destroy(e);
        }
    }
};

int run(int argc, char** argv) {
    std::string screenshot;
    int frames = 150;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--screenshot" && i + 1 < argc) screenshot = argv[++i];
        else if (a == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
    }
    const bool scripted = !screenshot.empty();

    Window window(1280, 720, "Kestrel demo", !scripted);
    Renderer renderer;
    renderer.crosshair = true;
    // Sunset mood, so the coloured point lights read clearly.
    renderer.sun.direction = {-0.55f, -0.55f, -0.45f};
    renderer.sun.color = {1.0f, 0.74f, 0.52f};
    renderer.sun.intensity = 2.4f;
    renderer.skyZenith = {0.07f, 0.15f, 0.46f};
    renderer.skyHorizon = {0.95f, 0.52f, 0.30f};
    renderer.ambient = 0.30f;

    Demo demo;
    demo.cube = Mesh::cube();
    demo.sphere = Mesh::sphere();
    demo.build();

    Camera cam;
    cam.pitch = -0.08f;
    if (!scripted) window.setCursorCaptured(true);

    double last = window.time(), titleTimer = 0;
    int frameCount = 0, fpsFrames = 0;
    while (!window.shouldClose()) {
        window.pollEvents();
        double now = window.time();
        float dt = scripted ? 1.0f / 60.0f : static_cast<float>(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        Input& in = window.input();
        if (in.keyPressed(Key::Escape)) {
            if (window.cursorCaptured()) window.setCursorCaptured(false);
            else window.requestClose();
        }
        if (in.keyPressed(Key::R)) demo.build();

        if (scripted) {
            if (frameCount == 20 || frameCount == 45 || frameCount == 70) demo.throwBall(cam);
            if (frameCount == 10) demo.forcePush(cam);
        } else if (window.cursorCaptured()) {
            Vec2 d = in.mouseDelta();
            cam.look(d.x, d.y);
            demo.movePlayer(in, cam, dt);
            if (in.mousePressed(Mouse::Left)) demo.throwBall(cam);
            if (in.mousePressed(Mouse::Right)) demo.forcePush(cam);
            if (in.keyPressed(Key::E)) demo.dropCrate(cam);
        } else if (in.mousePressed(Mouse::Left)) {
            window.setCursorCaptured(true);
        }

        // Spin the pivot; the light parented to it orbits the pyramid.
        demo.reg.get<Transform>(demo.pivot).rotation =
            Quat::fromAxisAngle({0, 1, 0}, (scripted ? static_cast<float>(frameCount) / 60.0f : static_cast<float>(now)) * 0.7f);

        demo.physics.update(demo.reg, dt);
        demo.cleanup();
        cam.position = demo.reg.get<Transform>(demo.player).position + Vec3(0, 0.7f, 0);

        renderer.render(demo.reg, cam, window.width(), window.height());

        ++frameCount;
        if (scripted && frameCount >= frames) {
            if (!window.saveScreenshot(screenshot)) {
                std::fprintf(stderr, "Could not write %s\n", screenshot.c_str());
                return 1;
            }
            std::printf("Saved %s after %d frames (%d draw calls, %zu rigid bodies)\n", screenshot.c_str(), frameCount,
                        renderer.drawCalls(), demo.reg.count<RigidBody>());
            return 0;
        }
        window.swapBuffers();

        ++fpsFrames;
        titleTimer += dt;
        if (titleTimer >= 0.5) {
            window.setTitle("Kestrel demo | " + std::to_string(static_cast<int>(fpsFrames / titleTimer + 0.5)) + " fps | " +
                            std::to_string(demo.reg.count<RigidBody>()) + " bodies | " +
                            std::to_string(renderer.drawCalls()) + " draw calls");
            titleTimer = 0;
            fpsFrames = 0;
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Fatal error: %s\n", e.what());
        return 1;
    }
}
