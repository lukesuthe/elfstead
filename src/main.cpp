// Elfstead: a block-building sandbox starring a small elf, built on the Kestrel engine.
//
// Command line (for automated testing):
//   --screenshot out.ppm  wait for the world, run a scripted build, save one frame and exit
//   --frames N            frames to run after loading before the screenshot (default 90)
//   --third               start in third-person view
//   --time T              time of day, 0..1 (0.5 = noon)
//   --yaw Y --pitch P     camera angles in radians
//   --seed S              world seed for a new world
//   --fresh               ignore and don't write the save file
//   --pos X Z             start at this column;  --height H  hover H blocks above the ground
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

#include "Atlas.h"
#include "Blocks.h"
#include "Font.h"
#include "World.h"
#include "kestrel/Kestrel.h"

using namespace ke;
using namespace elf;
namespace fs = std::filesystem;

namespace {

constexpr float PlayerHalfWidth = 0.3f;
constexpr float PlayerHeight = 1.8f;
constexpr float EyeHeight = 1.62f;
constexpr float Reach = 6.0f;
constexpr float DayLengthSeconds = 720.0f;

float smoothstepf(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
Vec3 mix3(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

fs::path findAssets(const char* argv0) {
    std::vector<fs::path> candidates = {fs::current_path() / "assets"};
    std::error_code ec;
    fs::path exe = fs::absolute(argv0, ec).parent_path();
    for (const char* rel : {"assets", "../assets", "../../assets"}) candidates.push_back(exe / rel);
    for (const auto& c : candidates)
        if (fs::exists(c / "elf_body.obj", ec)) return fs::weakly_canonical(c, ec);
    throw std::runtime_error("Cannot find the assets folder (elf_body.obj)");
}

// ---------------------------------------------------------------------------------------------
// The elf: a body plus four limbs that swing around their shoulder/hip pivots.
// ---------------------------------------------------------------------------------------------
struct ElfRig {
    Entity root = NullEntity;
    std::vector<Entity> meshes;
    Entity armSwing = NullEntity, armFree = NullEntity; // pivots: the arm that mines/places, and the other
    Entity legA = NullEntity, legB = NullEntity;
    float bodyYaw = 0;

    Entity addPart(Registry& reg, Entity parent, const std::shared_ptr<Mesh>& mesh, bool pivoted) {
        Material m;
        m.albedo = Vec3(1.0f);
        m.specular = 0.15f;
        m.shininess = 24.0f;
        if (!pivoted) {
            Entity e = reg.create();
            reg.add<Transform>(e);
            reg.add<Parent>(e).entity = parent;
            MeshRenderer& mr = reg.add<MeshRenderer>(e);
            mr.mesh = mesh;
            mr.material = m;
            meshes.push_back(e);
            return e;
        }
        // Pivot at the top centre of the limb (shoulder / hip).
        const Vec3 lo = mesh->boundsMin(), hi = mesh->boundsMax();
        const Vec3 pivot((lo.x + hi.x) * 0.5f, hi.y - 0.04f, (lo.z + hi.z) * 0.5f);
        Entity p = reg.create();
        reg.add<Transform>(p).position = pivot;
        reg.add<Parent>(p).entity = parent;
        Entity e = reg.create();
        reg.add<Transform>(e).position = -pivot;
        reg.add<Parent>(e).entity = p;
        MeshRenderer& mr = reg.add<MeshRenderer>(e);
        mr.mesh = mesh;
        mr.material = m;
        meshes.push_back(e);
        return p;
    }

    void build(Registry& reg, const fs::path& dir) {
        root = reg.create();
        reg.add<Transform>(root).scale = Vec3(0.76f); // the model is ~2.4 units tall; the player is 1.8
        auto load = [&](const char* name) { return Mesh::loadOBJ((dir / name).string()); };
        addPart(reg, root, load("elf_body.obj"), false);
        auto armL = load("elf_arm_l.obj"), armR = load("elf_arm_r.obj");
        Entity pl = addPart(reg, root, armL, true), pr = addPart(reg, root, armR, true);
        // The model faces +Z, so its own right hand is on the -X side.
        const bool lIsRight = (armL->boundsMin().x + armL->boundsMax().x) < 0;
        armSwing = lIsRight ? pl : pr;
        armFree = lIsRight ? pr : pl;
        legA = addPart(reg, root, load("elf_leg_l.obj"), true);
        legB = addPart(reg, root, load("elf_leg_r.obj"), true);
    }

    void setVisible(Registry& reg, bool v) {
        for (Entity e : meshes) reg.get<MeshRenderer>(e).visible = v;
    }

    void pose(Registry& reg, const Vec3& feet, float yaw, float walkPhase, float walkAmount, float action, bool airborne) {
        // Turn smoothly towards the camera's heading. Facing yaw y means rotating +Z onto (sin y, -cos y).
        float target = PI - yaw;
        float d = std::remainder(target - bodyYaw, 2 * PI);
        bodyYaw += d * 0.25f;
        Transform& t = reg.get<Transform>(root);
        t.position = feet;
        t.rotation = Quat::fromAxisAngle({0, 1, 0}, bodyYaw);
        const float swing = std::sin(walkPhase) * 0.75f * walkAmount;
        const float air = airborne ? 0.35f : 0.0f;
        auto rotX = [&](Entity e, float a) { reg.get<Transform>(e).rotation = Quat::fromAxisAngle({1, 0, 0}, a); };
        rotX(legA, swing + air);
        rotX(legB, -swing - air * 0.5f);
        rotX(armFree, -swing * 0.8f - air);
        rotX(armSwing, swing * 0.8f - action * 1.9f - air);
    }
};

// ---------------------------------------------------------------------------------------------
// Player movement against the voxel grid.
// ---------------------------------------------------------------------------------------------
// What the player is asking for this frame (from the keyboard, or from a test script).
struct Controls {
    bool forward = false, back = false, left = false, right = false, jump = false, down = false, sprint = false;
    static Controls fromInput(const Input& in) {
        Controls c;
        c.forward = in.keyDown(Key::W);
        c.back = in.keyDown(Key::S);
        c.left = in.keyDown(Key::A);
        c.right = in.keyDown(Key::D);
        c.jump = in.keyDown(Key::Space);
        c.down = in.keyDown(Key::LeftControl);
        c.sprint = in.keyDown(Key::LeftShift);
        return c;
    }
};

struct Player {
    Vec3 pos;  // feet, centre
    Vec3 vel;
    bool onGround = false, flying = false, inWater = false, headInWater = false;
    bool hitWall = false; // bumped into something sideways during the last move
    float walkPhase = 0;

    bool collides(const World& w, const Vec3& p) const {
        const int x0 = static_cast<int>(std::floor(p.x - PlayerHalfWidth)), x1 = static_cast<int>(std::floor(p.x + PlayerHalfWidth - 1e-4f));
        const int y0 = static_cast<int>(std::floor(p.y)), y1 = static_cast<int>(std::floor(p.y + PlayerHeight - 1e-4f));
        const int z0 = static_cast<int>(std::floor(p.z - PlayerHalfWidth)), z1 = static_cast<int>(std::floor(p.z + PlayerHalfWidth - 1e-4f));
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z)
                for (int x = x0; x <= x1; ++x)
                    if (w.solidAt(x, y, z)) return true;
        return false;
    }

    void moveAxis(const World& w, int axis, float delta) {
        if (delta == 0) return;
        Vec3 p = pos;
        p[axis] += delta;
        if (!collides(w, p)) {
            pos = p;
            return;
        }
        const float eps = 0.001f;
        if (axis == 1) {
            if (delta < 0) {
                p.y = std::floor(p.y) + 1.0f;
                onGround = true;
            } else {
                p.y = std::floor(p.y + PlayerHeight) - PlayerHeight - eps;
            }
        } else {
            if (delta > 0) p[axis] = std::floor(p[axis] + PlayerHalfWidth) - PlayerHalfWidth - eps;
            else p[axis] = std::floor(p[axis] - PlayerHalfWidth) + 1.0f + PlayerHalfWidth + eps;
        }
        if (!collides(w, p)) pos = p;
        vel[axis] = 0;
        if (axis != 1) hitWall = true;
    }

    bool overlapsBlock(int bx, int by, int bz) const {
        return pos.x + PlayerHalfWidth > bx && pos.x - PlayerHalfWidth < bx + 1 && pos.y + PlayerHeight > by &&
               pos.y < by + 1 && pos.z + PlayerHalfWidth > bz && pos.z - PlayerHalfWidth < bz + 1;
    }

    void update(const World& w, const Controls& in, float yaw, float dt) {
        const BlockId feetBlock = w.get(static_cast<int>(std::floor(pos.x)), static_cast<int>(std::floor(pos.y + 0.4f)), static_cast<int>(std::floor(pos.z)));
        const BlockId headBlock = w.get(static_cast<int>(std::floor(pos.x)), static_cast<int>(std::floor(pos.y + EyeHeight)), static_cast<int>(std::floor(pos.z)));
        inWater = feetBlock == B::Water;
        headInWater = headBlock == B::Water;

        const Vec3 fwd(std::sin(yaw), 0, -std::cos(yaw)), right(std::cos(yaw), 0, std::sin(yaw));
        Vec3 wish;
        if (in.forward) wish += fwd;
        if (in.back) wish -= fwd;
        if (in.right) wish += right;
        if (in.left) wish -= right;
        wish = normalize(wish);
        const bool sprint = in.sprint;
        float speed = flying ? (sprint ? 22.0f : 11.0f) : (sprint ? 6.4f : 4.4f);
        if (inWater && !flying) speed *= 0.55f;

        const float accel = (onGround || flying) ? 14.0f : (inWater ? 6.0f : 3.0f);
        const float k = 1.0f - std::exp(-accel * dt);
        vel.x += (wish.x * speed - vel.x) * k;
        vel.z += (wish.z * speed - vel.z) * k;

        if (flying) {
            float vy = 0;
            if (in.jump) vy += speed;
            if (in.down) vy -= speed;
            vel.y += (vy - vel.y) * k;
        } else if (inWater) {
            vel.y -= 7.0f * dt;
            vel.y *= std::exp(-2.5f * dt);
            if (in.jump) {
                if (hitWall || onGround) vel.y = std::max(vel.y, 9.8f); // climb out onto the bank / jump off the bottom
                else vel.y = std::min(vel.y + 24.0f * dt, 3.8f);
            }
        } else {
            vel.y = std::max(vel.y - 26.0f * dt, -55.0f);
            if (onGround && in.jump) vel.y = 8.4f;
        }

        onGround = false;
        hitWall = false;
        const Vec3 move = vel * dt;
        const int steps = 1 + static_cast<int>(std::max({std::fabs(move.x), std::fabs(move.y), std::fabs(move.z)}) / 0.4f);
        for (int i = 0; i < steps; ++i) {
            moveAxis(w, 1, move.y / steps);
            moveAxis(w, 0, move.x / steps);
            moveAxis(w, 2, move.z / steps);
        }
        if (onGround && flying && !in.jump) flying = false; // landing ends flight
        walkPhase += std::sqrt(vel.x * vel.x + vel.z * vel.z) * dt * 2.3f;
    }
};

// Thin dark box edges around the targeted block.
std::shared_ptr<Mesh> makeOutlineMesh() {
    std::vector<Vertex> v;
    std::vector<std::uint32_t> idx;
    const float t = 0.025f, lo = -0.002f, hi = 1.002f;
    auto box = [&](Vec3 a, Vec3 b) {
        // Reuse the unit cube layout from the engine, scaled into [a, b].
        static const Vec3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const Vec3 u[6] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
        const Vec3 c = (a + b) * 0.5f, h = (b - a) * 0.5f;
        for (int f = 0; f < 6; ++f) {
            const Vec3 w = cross(n[f], u[f]);
            const std::uint32_t base = static_cast<std::uint32_t>(v.size());
            const float su[4] = {-1, 1, 1, -1}, sw[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; ++k) {
                Vertex vert;
                vert.position = c + (n[f] + u[f] * su[k] + w * sw[k]) * h;
                vert.normal = n[f];
                v.push_back(vert);
            }
            for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(base + i);
        }
    };
    for (int axis = 0; axis < 3; ++axis)
        for (int i = 0; i < 4; ++i) {
            Vec3 a, b;
            const int o1 = (axis + 1) % 3, o2 = (axis + 2) % 3;
            const float p1 = (i & 1) ? hi : lo, p2 = (i & 2) ? hi : lo;
            a[axis] = lo - t;
            b[axis] = hi + t;
            a[o1] = p1 - t; b[o1] = p1 + t;
            a[o2] = p2 - t; b[o2] = p2 + t;
            box(a, b);
        }
    return std::make_shared<Mesh>(v, idx);
}

struct Particle {
    Entity e;
    Vec3 vel;
    float life, maxLife, size;
};

struct Options {
    std::string screenshot;
    int frames = 90;
    bool third = false, fresh = false, swimTest = false;
    float time = -1, yaw = 1e9f, pitch = 1e9f;
    std::uint32_t seed = 0;
    bool hasPos = false;
    int posX = 0, posZ = 0;
    float height = 0; // > 0: hover this far above the ground (flying)
};

Options parseArgs(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--screenshot") o.screenshot = next();
        else if (a == "--frames") o.frames = std::atoi(next());
        else if (a == "--third") o.third = true;
        else if (a == "--fresh") o.fresh = true;
        else if (a == "--swimtest") o.swimTest = o.fresh = true;
        else if (a == "--time") o.time = static_cast<float>(std::atof(next()));
        else if (a == "--yaw") o.yaw = static_cast<float>(std::atof(next()));
        else if (a == "--pitch") o.pitch = static_cast<float>(std::atof(next()));
        else if (a == "--seed") o.seed = static_cast<std::uint32_t>(std::strtoul(next(), nullptr, 10));
        else if (a == "--pos") {
            o.hasPos = true;
            o.posX = std::atoi(next());
            o.posZ = std::atoi(next());
        } else if (a == "--height") o.height = static_cast<float>(std::atof(next()));
    }
    if (!o.screenshot.empty()) o.fresh = true;
    return o;
}

std::string fmtTime(float t) {
    const int minutes = static_cast<int>(t * 24 * 60) % (24 * 60);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02d:%02d", minutes / 60, minutes % 60);
    return buf;
}

int iconTile(BlockId b) {
    const BlockInfo& bi = info(b);
    if (b == B::Turf || b == B::Frost || b == B::Moss || b == B::Capshroom) return bi.tileTop;
    return bi.tileSide;
}

class Game {
public:
    Game(int argc, char** argv) : opt_(parseArgs(argc, argv)), window_(1600, 900, "Elfstead", opt_.screenshot.empty()) {
        assets_ = findAssets(argv[0]);
        atlasPixels_ = buildAtlas();
        atlas_ = std::make_shared<Texture>(AtlasTiles * TileSize, AtlasTiles * TileSize, atlasPixels_.data(), true, 4);

        std::uint32_t seed = opt_.seed ? opt_.seed : 20261208u;
        world_ = std::make_unique<World>(reg_, atlas_, seed);
        savePath_ = (assets_.parent_path() / "saves" / "world.elf").string();
        World::SaveHeader saved;
        if (!opt_.fresh) saved = world_->load(savePath_);

        renderer_.crosshair = true;
        renderer_.shadowRange = 40.0f;
        renderer_.fogDensity = 1.2f / static_cast<float>(world_->viewRadius * CX);

        elf_.build(reg_, assets_);
        outline_ = reg_.create();
        reg_.add<Transform>(outline_);
        MeshRenderer& omr = reg_.add<MeshRenderer>(outline_);
        omr.mesh = makeOutlineMesh();
        omr.castsShadow = false;
        omr.material.albedo = Vec3(0.02f);
        omr.material.specular = 0;
        cube_ = Mesh::cube();
        sphere_ = Mesh::sphere(12, 16);

        // Wisp: a little floating light that follows the elf.
        wisp_ = reg_.create();
        reg_.add<Transform>(wisp_).scale = Vec3(0.16f);
        MeshRenderer& wmr = reg_.add<MeshRenderer>(wisp_);
        wmr.mesh = sphere_;
        wmr.castsShadow = false;
        wmr.material.albedo = Vec3(1.0f, 0.9f, 0.6f);
        wmr.material.emissive = Vec3(2.2f, 1.7f, 0.9f);
        PointLight& wl = reg_.add<PointLight>(wisp_);
        wl.color = Vec3(1.0f, 0.82f, 0.55f);
        wl.intensity = 5.0f;
        wl.radius = 11.0f;
        for (Entity& e : lanternLights_) {
            e = reg_.create();
            reg_.add<Transform>(e);
            PointLight& l = reg_.add<PointLight>(e);
            l.color = Vec3(1.0f, 0.68f, 0.32f);
            l.intensity = 0;
            l.radius = 12.0f;
        }

        if (saved.valid) {
            player_.pos = saved.playerPos;
            cam_.yaw = saved.yaw;
            cam_.pitch = saved.pitch;
            timeOfDay_ = saved.timeOfDay;
        } else {
            player_.pos = findSpawn();
            timeOfDay_ = 0.3f;
        }
        if (opt_.hasPos) player_.pos = Vec3(opt_.posX + 0.5f, static_cast<float>(world_->terrainHeight(opt_.posX, opt_.posZ) + 1), opt_.posZ + 0.5f);
        if (opt_.height > 0) {
            player_.pos.y = std::max(player_.pos.y, static_cast<float>(SeaLevel + 1)) + opt_.height;
            player_.flying = true;
        }
        if (opt_.time >= 0) timeOfDay_ = opt_.time;
        if (opt_.yaw < 1e8f) cam_.yaw = opt_.yaw;
        if (opt_.pitch < 1e8f) cam_.pitch = opt_.pitch;
        thirdPerson_ = opt_.third;
        if (!opt_.screenshot.empty()) helpTimer_ = 0;

        int count = 0;
        const BlockId* list = placeableBlocks(count);
        for (int i = 0; i < 9; ++i) hotbar_[i] = list[i];
        cam_.fovY = radians(70.0f);
        cam_.zFar = 400.0f;
    }

    int run() {
        if (!loadWorld()) return 0;
        if (opt_.swimTest) return swimTest();
        if (opt_.screenshot.empty()) window_.setCursorCaptured(true);
        double last = window_.time();
        double titleTimer = 0;
        int framesSinceTitle = 0;
        int frame = 0;
        double frameMs = 0;
        int timedFrames = 0;
        while (!window_.shouldClose()) {
            window_.pollEvents();
            const double now = window_.time();
            float dt = static_cast<float>(now - last);
            const double realDtMs = (now - last) * 1000.0; // whole previous frame, including GPU and swap
            last = now;
            if (!opt_.screenshot.empty()) dt = 1.0f / 60.0f;
            dt = std::min(dt, 0.05f);
            fps_ = framesSinceTitle;
            if ((titleTimer += dt) > 0.5) {
                fpsShown_ = static_cast<int>(framesSinceTitle / titleTimer);
                titleTimer = 0;
                framesSinceTitle = 0;
            }
            ++framesSinceTitle;

            if (!opt_.screenshot.empty()) scriptedFrame(frame);
            else handleInput(dt);
            update(dt);
            draw();
            if (!opt_.screenshot.empty() && frame >= opt_.frames - 30) {
                frameMs += realDtMs;
                ++timedFrames;
            }
            if (!opt_.screenshot.empty() && frame == opt_.frames) {
                bool ok = window_.saveScreenshot(opt_.screenshot);
                std::printf("%s %s (chunks loaded: %zu, draw calls: %d, update+render %.2f ms/frame)\n",
                            ok ? "Saved" : "FAILED to save", opt_.screenshot.c_str(), world_->loadedChunks(),
                            renderer_.drawCalls(), timedFrames ? frameMs / timedFrames : 0.0);
                return ok ? 0 : 1;
            }
            window_.swapBuffers();
            ++frame;
        }
        saveGame();
        return 0;
    }

private:
    // Regression test for "can't climb out of water": build a pond whose bank is one block above the
    // water surface, put the elf in it facing the bank, and hold forward + jump.
    int swimTest() {
        const int x0 = static_cast<int>(std::floor(player_.pos.x)), z0 = static_cast<int>(std::floor(player_.pos.z));
        const int top = static_cast<int>(std::floor(player_.pos.y)) + 6; // water surface block
        for (int x = x0 - 3; x <= x0 + 6; ++x)
            for (int z = z0 - 3; z <= z0 + 3; ++z)
                for (int y = top - 3; y <= top + 4; ++y) {
                    BlockId b = B::Air;
                    if (y == top - 3) b = B::Slate;                     // pond floor
                    else if (x >= x0 + 3) b = y <= top + 1 ? B::Slate : B::Air; // bank: top at surface + 1
                    else if (x == x0 - 3 || z == z0 - 3 || z == z0 + 3) b = y <= top + 1 ? B::Slate : B::Air;
                    else if (y <= top) b = B::Water;
                    world_->set(x, y, z, b);
                }
        for (int i = 0; i < 10; ++i) world_->update(player_.pos, 50.0f);
        player_.pos = Vec3(x0 + 0.5f, static_cast<float>(top - 1), z0 + 0.5f);
        player_.vel = Vec3();
        const float yaw = PI * 0.5f; // facing +X, towards the bank
        Controls c;
        c.forward = c.jump = true;
        bool out = false;
        for (int f = 0; f < 60 * 6 && !out; ++f) {
            player_.update(*world_, c, yaw, 1.0f / 60.0f);
            out = player_.pos.y >= top + 2 - 0.01f && player_.onGround && !player_.inWater;
        }
        std::printf("swimtest: %s (elf at y=%.2f, bank top y=%d)\n", out ? "PASS - climbed out" : "FAIL - still in the water",
                    player_.pos.y, top + 2);
        return out ? 0 : 1;
    }

    Vec3 findSpawn() const {
        // Walk outwards from the origin to dry land that isn't a mountain top.
        for (int r = 0; r < 4000; r += 8)
            for (int a = 0; a < 16; ++a) {
                const int x = static_cast<int>(std::cos(a * 0.3927f) * r), z = static_cast<int>(std::sin(a * 0.3927f) * r);
                const int h = world_->terrainHeight(x, z);
                const Biome b = world_->biomeAt(x, z);
                if (h > SeaLevel + 2 && (b == Biome::Meadow || b == Biome::Forest || b == Biome::Glade))
                    return Vec3(x + 0.5f, static_cast<float>(h + 1), z + 0.5f);
            }
        return Vec3(0.5f, 90.0f, 0.5f);
    }

    bool loadWorld() {
        // Show a loading screen while the area around the player is built.
        while (!world_->ready(player_.pos, 3)) {
            window_.pollEvents();
            if (window_.shouldClose()) return false;
            world_->update(player_.pos, 40.0f);
            const int w = window_.width(), h = window_.height();
            renderer_.render(reg_, cam_, w, h); // sky only (nothing meshed in view yet is fine)
            std::vector<OverlayQuad> ui;
            OverlayQuad bg;
            bg.w = static_cast<float>(w);
            bg.h = static_cast<float>(h);
            bg.color = Vec3(0.06f, 0.09f, 0.07f);
            ui.push_back(bg);
            const float s = std::max(3.0f, h / 110.0f);
            const std::string title = "ELFSTEAD";
            drawText(ui, title, (w - textWidth(title, s * 2)) / 2, h * 0.38f, s * 2, Vec3(0.55f, 0.9f, 0.45f));
            const std::string msg = "GROWING THE WORLD...";
            drawText(ui, msg, (w - textWidth(msg, s)) / 2, h * 0.38f + s * 14, s, Vec3(0.95f, 0.85f, 0.55f));
            renderer_.drawOverlay(ui, w, h);
            window_.swapBuffers();
        }
        // Settle the player on the ground if the spawn column changed (caves, edits).
        while (player_.collides(*world_, player_.pos) && player_.pos.y < CY) player_.pos.y += 1.0f;
        return true;
    }

    void saveGame() {
        if (opt_.fresh) return;
        std::error_code ec;
        fs::create_directories(fs::path(savePath_).parent_path(), ec);
        World::SaveHeader h;
        h.playerPos = player_.pos;
        h.yaw = cam_.yaw;
        h.pitch = cam_.pitch;
        h.timeOfDay = timeOfDay_;
        if (world_->save(savePath_, h)) flash("WORLD SAVED");
        else flash("COULD NOT SAVE");
    }

    void flash(const std::string& s) {
        message_ = s;
        messageTimer_ = 2.5f;
    }

    Vec3 eye() const { return player_.pos + Vec3(0, EyeHeight, 0); }

    void handleInput(float dt) {
        Input& in = window_.input();
        if (in.keyPressed(Key::Escape)) {
            if (window_.cursorCaptured()) window_.setCursorCaptured(false);
            else window_.requestClose();
        }
        if (!window_.cursorCaptured()) {
            if (in.mousePressed(Mouse::Left)) window_.setCursorCaptured(true);
            return;
        }
        const Vec2 md = in.mouseDelta();
        cam_.look(md.x, md.y);

        if (in.keyPressed(Key::V)) thirdPerson_ = !thirdPerson_;
        if (in.keyPressed(Key::F)) {
            player_.flying = !player_.flying;
            player_.vel = Vec3();
            flash(player_.flying ? "FLYING (SPACE / CTRL)" : "WALKING");
        }
        if (in.keyPressed(Key::L)) {
            wispOn_ = !wispOn_;
            flash(wispOn_ ? "WISP AWAKE" : "WISP RESTING");
        }
        if (in.keyPressed(Key::F1)) showHelp_ = !showHelp_;
        if (in.keyPressed(Key::F3)) showDebug_ = !showDebug_;
        if (in.keyPressed(Key::F5)) saveGame();
        if (in.keyPressed(Key::T)) timeOfDay_ = std::fmod(timeOfDay_ + 0.125f, 1.0f);
        for (int i = 0; i < 9; ++i)
            if (in.keyPressed(Key::Num1 + i)) selectSlot(i);
        if (in.scroll() != 0) selectSlot((selected_ + (in.scroll() < 0 ? 1 : 8)) % 9);
        if (in.keyPressed(Key::Q) || in.keyPressed(Key::E)) {
            int count = 0;
            const BlockId* list = placeableBlocks(count);
            int idx = 0;
            for (int i = 0; i < count; ++i)
                if (list[i] == hotbar_[selected_]) idx = i;
            idx = (idx + (in.keyPressed(Key::E) ? 1 : count - 1)) % count;
            hotbar_[selected_] = list[idx];
            selectSlot(selected_);
        }

        player_.update(*world_, Controls::fromInput(in), cam_.yaw, dt);

        // Mining: hold the left button; harder blocks take longer.
        target_ = pick();
        if (in.mouseDown(Mouse::Left) && target_.hit) {
            const BlockInfo& bi = info(target_.block);
            const bool same = target_.x == mineX_ && target_.y == mineY_ && target_.z == mineZ_;
            if (!same) mineProgress_ = 0;
            mineX_ = target_.x;
            mineY_ = target_.y;
            mineZ_ = target_.z;
            if (bi.hardness >= 0) {
                mineProgress_ += bi.hardness <= 0 ? 1.0f : dt / bi.hardness;
                swingTimer_ += dt;
                if (swingTimer_ > 0.22f) {
                    swingTimer_ = 0;
                    action_ = 1.0f;
                }
                if (mineProgress_ >= 1.0f) {
                    breakBlock(target_.x, target_.y, target_.z);
                    mineProgress_ = 0;
                    target_ = pick();
                }
            }
        } else {
            mineProgress_ = 0;
            swingTimer_ = 1.0f;
        }

        // Placing: right click (hold to keep placing).
        placeCooldown_ -= dt;
        if (in.mousePressed(Mouse::Right)) placeCooldown_ = 0;
        if (in.mouseDown(Mouse::Right) && placeCooldown_ <= 0 && target_.hit) {
            if (placeBlock(target_, hotbar_[selected_])) action_ = 1.0f;
            placeCooldown_ = 0.22f;
            target_ = pick();
        }
        if (in.mousePressed(Mouse::Middle) && target_.hit && target_.block != B::Bedrock) {
            hotbar_[selected_] = target_.block;
            selectSlot(selected_);
        }
    }

    void selectSlot(int i) {
        selected_ = i;
        nameTimer_ = 2.0f;
    }

    // Ray from the camera through the crosshair, limited to the elf's reach.
    RayHit pick() const {
        const Vec3 from = camPos_;
        const float extra = thirdPerson_ ? length(camPos_ - eye()) : 0.0f;
        RayHit h = world_->raycast(from, cam_.forward(), Reach + extra);
        if (h.hit && lengthSq(Vec3(h.x + 0.5f, h.y + 0.5f, h.z + 0.5f) - eye()) > (Reach + 0.9f) * (Reach + 0.9f)) h.hit = false;
        return h;
    }

    void breakBlock(int x, int y, int z) {
        const BlockId b = world_->get(x, y, z);
        if (b == B::Air || info(b).hardness < 0) return;
        world_->set(x, y, z, B::Air);
        spawnBurst(Vec3(x + 0.5f, y + 0.5f, z + 0.5f), b);
        // Plants standing on the block fall with it.
        const BlockId above = world_->get(x, y + 1, z);
        if (info(above).shape == Shape::Cross) {
            world_->set(x, y + 1, z, B::Air);
            spawnBurst(Vec3(x + 0.5f, y + 1.3f, z + 0.5f), above);
        }
    }

    bool placeBlock(const RayHit& h, BlockId b) {
        int x = h.x + h.nx, y = h.y + h.ny, z = h.z + h.nz;
        // Clicking a plant replaces it rather than placing beside it.
        if (info(h.block).shape == Shape::Cross) {
            x = h.x;
            y = h.y;
            z = h.z;
        }
        const BlockId cur = world_->get(x, y, z);
        if (cur != B::Air && cur != B::Water && info(cur).shape != Shape::Cross) return false;
        const BlockInfo& bi = info(b);
        if (bi.solid && player_.overlapsBlock(x, y, z)) return false;
        if (bi.shape == Shape::Cross && !info(world_->get(x, y - 1, z)).solid) return false;
        return world_->set(x, y, z, b);
    }

    void spawnBurst(const Vec3& at, BlockId b) {
        const Vec3 color = tileColor(atlasPixels_, info(b).tileSide);
        for (int i = 0; i < 10; ++i) {
            Particle p;
            p.e = reg_.create();
            Transform& t = reg_.add<Transform>(p.e);
            const float rx = rand3(i, burstSeed_, 1, 5) - 0.5f, ry = rand3(i, burstSeed_, 2, 5), rz = rand3(i, burstSeed_, 3, 5) - 0.5f;
            t.position = at + Vec3(rx, ry - 0.5f, rz) * 0.6f;
            p.size = 0.1f + rand3(i, burstSeed_, 4, 5) * 0.08f;
            t.scale = Vec3(p.size);
            MeshRenderer& mr = reg_.add<MeshRenderer>(p.e);
            mr.mesh = cube_;
            mr.castsShadow = false;
            mr.material.albedo = color;
            mr.material.specular = 0.05f;
            mr.material.emissive = color * info(b).glow;
            p.vel = Vec3(rx * 5.0f, 2.5f + ry * 3.0f, rz * 5.0f);
            p.maxLife = p.life = 0.6f + ry * 0.5f;
            particles_.push_back(p);
        }
        ++burstSeed_;
    }

    void updateParticles(float dt) {
        for (std::size_t i = 0; i < particles_.size();) {
            Particle& p = particles_[i];
            p.life -= dt;
            if (p.life <= 0) {
                reg_.destroy(p.e);
                particles_[i] = particles_.back();
                particles_.pop_back();
                continue;
            }
            Transform& t = reg_.get<Transform>(p.e);
            p.vel.y -= 18.0f * dt;
            Vec3 next = t.position + p.vel * dt;
            if (world_->solidAt(static_cast<int>(std::floor(next.x)), static_cast<int>(std::floor(next.y - p.size * 0.5f)), static_cast<int>(std::floor(next.z)))) {
                next.y = t.position.y;
                p.vel = Vec3(p.vel.x * 0.5f, 0, p.vel.z * 0.5f);
            }
            t.position = next;
            t.scale = Vec3(p.size * std::min(1.0f, p.life / p.maxLife * 2.0f));
            ++i;
        }
    }

    // Automated test: build a little lantern-lit wall in front of the elf, break a block, look around.
    void scriptedFrame(int frame) {
        if (frame == 1) {
            const Vec3 f(std::sin(cam_.yaw), 0, -std::cos(cam_.yaw));
            const int bx = static_cast<int>(std::floor(player_.pos.x + f.x * 4)), bz = static_cast<int>(std::floor(player_.pos.z + f.z * 4));
            const int by = world_->terrainHeight(bx, bz) + 1;
            const Vec3 r(std::cos(cam_.yaw), 0, std::sin(cam_.yaw));
            for (int i = -2; i <= 2; ++i)
                for (int y = 0; y < 3; ++y) {
                    const int x = bx + static_cast<int>(std::round(r.x * i)), z = bz + static_cast<int>(std::round(r.z * i));
                    world_->set(x, by + y, z, (i == 0 && y == 1) ? B::Pane : (y == 2 ? B::Boards : B::Elfbrick));
                }
            const int lx = bx + static_cast<int>(std::round(r.x * 3)), lz = bz + static_cast<int>(std::round(r.z * 3));
            world_->set(lx, by, lz, B::Lantern);
            breakBlock(bx + static_cast<int>(std::round(r.x * -2)), by + 2, bz + static_cast<int>(std::round(r.z * -2)));
        }
        player_.update(*world_, Controls(), cam_.yaw, 1.0f / 60.0f);
        target_ = pick();
    }

    void updateSky(float dt) {
        if (opt_.screenshot.empty()) timeOfDay_ = std::fmod(timeOfDay_ + dt / DayLengthSeconds, 1.0f);
        const float a = (timeOfDay_ - 0.25f) * 2.0f * PI;
        const Vec3 toSun = normalize(Vec3(std::cos(a) * 0.9f, std::sin(a), 0.35f));
        const float elev = toSun.y;
        const float day = smoothstepf(-0.12f, 0.18f, elev);
        const float dusk = clampf(1.0f - std::fabs(elev) / 0.28f, 0.0f, 1.0f);

        if (elev > -0.06f) {
            renderer_.sun.direction = -toSun;
            renderer_.sun.color = mix3(Vec3(1.0f, 0.55f, 0.3f), Vec3(1.0f, 0.95f, 0.86f), smoothstepf(0.0f, 0.35f, elev));
            renderer_.sun.intensity = 2.7f * smoothstepf(-0.06f, 0.12f, elev);
        } else { // moonlight
            renderer_.sun.direction = toSun;
            renderer_.sun.color = Vec3(0.55f, 0.65f, 1.0f);
            renderer_.sun.intensity = 0.38f * smoothstepf(0.06f, 0.2f, -elev);
        }
        Vec3 zenith = mix3(Vec3(0.012f, 0.018f, 0.05f), Vec3(0.17f, 0.39f, 0.8f), day);
        Vec3 horizon = mix3(Vec3(0.035f, 0.045f, 0.1f), Vec3(0.7f, 0.83f, 0.96f), day);
        horizon = mix3(horizon, Vec3(0.98f, 0.56f, 0.36f), dusk * 0.75f);
        zenith = mix3(zenith, Vec3(0.28f, 0.3f, 0.55f), dusk * 0.4f);
        renderer_.ambient = 0.16f + 0.34f * day;
        renderer_.groundAmbient = mix3(Vec3(0.05f, 0.05f, 0.07f), Vec3(0.3f, 0.27f, 0.22f), day);
        renderer_.fogDensity = 1.2f / static_cast<float>(world_->viewRadius * CX);
        if (player_.headInWater && !thirdPerson_) {
            zenith = horizon = Vec3(0.05f, 0.22f, 0.36f) * (0.3f + 0.7f * day);
            renderer_.fogDensity = 0.07f;
        }
        renderer_.skyZenith = zenith;
        renderer_.skyHorizon = horizon;
    }

    void updateCamera() {
        const Vec3 head = eye();
        if (!thirdPerson_) {
            camPos_ = head;
        } else {
            const Vec3 pivot = player_.pos + Vec3(0, 1.55f, 0);
            const Vec3 back = -cam_.forward();
            const Vec3 shoulder = cam_.right() * 0.45f;
            float dist = 4.2f;
            RayHit h = world_->raycast(pivot + shoulder, back, dist + 0.3f);
            if (h.hit) dist = std::max(0.3f, h.distance - 0.3f);
            camPos_ = pivot + shoulder + back * dist;
        }
        cam_.position = camPos_;
    }

    void update(float dt) {
        world_->update(player_.pos, opt_.screenshot.empty() ? 6.0f : 50.0f);
        updateSky(dt);
        updateCamera();
        updateParticles(dt);
        messageTimer_ -= dt;
        nameTimer_ -= dt;
        helpTimer_ -= dt;
        animTime_ += dt;

        // Elf pose and visibility.
        action_ = std::max(0.0f, action_ - dt * 5.0f);
        const float speed = std::sqrt(player_.vel.x * player_.vel.x + player_.vel.z * player_.vel.z);
        elf_.pose(reg_, player_.pos, cam_.yaw, player_.walkPhase, std::min(speed / 4.4f, 1.0f),
                  std::sin(action_ * PI) * (action_ > 0 ? 1.0f : 0.0f), !player_.onGround && !player_.flying && !player_.inWater);
        elf_.setVisible(reg_, thirdPerson_);

        // Target outline: brightens as the block gets mined.
        MeshRenderer& omr = reg_.get<MeshRenderer>(outline_);
        omr.visible = target_.hit;
        if (target_.hit) {
            reg_.get<Transform>(outline_).position = Vec3(static_cast<float>(target_.x), static_cast<float>(target_.y), static_cast<float>(target_.z));
            omr.material.emissive = Vec3(1.0f, 0.85f, 0.4f) * (mineProgress_ * 1.5f);
        }

        // Wisp orbits above the elf's shoulder.
        Transform& wt = reg_.get<Transform>(wisp_);
        const Vec3 fwd(std::sin(cam_.yaw), 0, -std::cos(cam_.yaw));
        const Vec3 orbit = cam_.right() * (0.75f + std::cos(animTime_ * 0.9f) * 0.2f) + fwd * (0.35f + std::sin(animTime_ * 0.9f) * 0.25f) +
                           Vec3(0, 1.95f + std::sin(animTime_ * 2.1f) * 0.12f, 0);
        const Vec3 wantPos = player_.pos + orbit;
        wt.position = wispInit_ ? lerp(wt.position, wantPos, 0.12f) : wantPos;
        wispInit_ = true;
        reg_.get<MeshRenderer>(wisp_).visible = wispOn_;
        reg_.get<PointLight>(wisp_).intensity = wispOn_ ? 5.0f : 0.0f;

        // The nearest player-placed lanterns light their surroundings.
        std::vector<Vec3> near = world_->lanternsNear(player_.pos, 40.0f, lanternLights_.size());
        for (std::size_t i = 0; i < lanternLights_.size(); ++i) {
            PointLight& l = reg_.get<PointLight>(lanternLights_[i]);
            if (i < near.size()) {
                reg_.get<Transform>(lanternLights_[i]).position = near[i];
                l.intensity = 7.0f;
            } else {
                l.intensity = 0;
            }
        }

        if (opt_.screenshot.empty() && fpsShown_ > 0) {
            char title[160];
            std::snprintf(title, sizeof title, "Elfstead  |  %d fps  |  %s  |  %s", fpsShown_,
                          biomeName(world_->biomeAt(static_cast<int>(std::floor(player_.pos.x)), static_cast<int>(std::floor(player_.pos.z)))),
                          fmtTime(timeOfDay_).c_str());
            window_.setTitle(title);
        }
    }

    void draw() {
        const int w = window_.width(), h = window_.height();
        renderer_.render(reg_, cam_, w, h);

        std::vector<OverlayQuad> ui;
        const float s = std::max(2.0f, std::round(h / 300.0f)); // font pixel size

        if (player_.headInWater && !thirdPerson_) {
            OverlayQuad tint;
            tint.w = static_cast<float>(w);
            tint.h = static_cast<float>(h);
            tint.color = Vec3(0.1f, 0.35f, 0.6f);
            tint.alpha = 0.35f;
            ui.push_back(tint);
        }

        // Title and status, top-left.
        float y = s * 3;
        drawText(ui, "ELFSTEAD", s * 3, y, s * 1.5f, Vec3(0.6f, 0.95f, 0.5f));
        y += s * 10;
        const int bx = static_cast<int>(std::floor(player_.pos.x)), bz = static_cast<int>(std::floor(player_.pos.z));
        drawText(ui, std::string(biomeName(world_->biomeAt(bx, bz))) + "  " + fmtTime(timeOfDay_), s * 3, y, s, Vec3(0.95f, 0.9f, 0.75f));
        y += s * 7;
        if (showDebug_) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "XYZ %d %d %d", bx, static_cast<int>(std::floor(player_.pos.y)), bz);
            drawText(ui, buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
            std::snprintf(buf, sizeof buf, "FPS %d  CHUNKS %zu  DRAWS %d", fpsShown_, world_->loadedChunks(), renderer_.drawCalls());
            drawText(ui, buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
            std::snprintf(buf, sizeof buf, "SEED %u  EDITS %zu", world_->seed(), world_->editCount());
            drawText(ui, buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
        }

        // Hotbar.
        const float slot = std::round(h / 15.0f), gap = std::round(slot * 0.12f);
        const float barW = slot * 9 + gap * 8;
        const float x0 = (w - barW) * 0.5f, y0 = h - slot - gap * 2;
        OverlayQuad back;
        back.x = x0 - gap;
        back.y = y0 - gap;
        back.w = barW + gap * 2;
        back.h = slot + gap * 2;
        back.color = Vec3(0.08f, 0.1f, 0.08f);
        back.alpha = 0.55f;
        ui.push_back(back);
        for (int i = 0; i < 9; ++i) {
            const float sx = x0 + i * (slot + gap);
            OverlayQuad frame;
            frame.x = sx - (i == selected_ ? gap * 0.6f : 0);
            frame.y = y0 - (i == selected_ ? gap * 0.6f : 0);
            frame.w = frame.h = slot + (i == selected_ ? gap * 1.2f : 0);
            frame.color = i == selected_ ? Vec3(0.98f, 0.85f, 0.45f) : Vec3(0.25f, 0.3f, 0.25f);
            frame.alpha = i == selected_ ? 1.0f : 0.8f;
            ui.push_back(frame);
            OverlayQuad inner;
            const float pad = std::round(slot * 0.08f);
            inner.x = sx + pad;
            inner.y = y0 + pad;
            inner.w = inner.h = slot - pad * 2;
            inner.color = Vec3(0.13f, 0.16f, 0.13f);
            ui.push_back(inner);
            OverlayQuad icon;
            const float ipad = std::round(slot * 0.16f);
            icon.x = sx + ipad;
            icon.y = y0 + ipad;
            icon.w = icon.h = slot - ipad * 2;
            icon.texture = atlas_.get();
            tileUV(iconTile(hotbar_[i]), icon.uv0, icon.uv1);
            ui.push_back(icon);
            drawText(ui, std::to_string(i + 1), sx + pad + s * 0.5f, y0 + pad + s * 0.5f, std::max(1.0f, s * 0.6f), Vec3(0.9f), 0.8f);
        }
        if (nameTimer_ > 0) {
            const std::string name = info(hotbar_[selected_]).name;
            drawText(ui, name, (w - textWidth(name, s * 1.2f)) * 0.5f, y0 - gap * 2 - s * 7, s * 1.2f, Vec3(1.0f, 0.95f, 0.8f),
                     std::min(1.0f, nameTimer_ * 2));
        }
        if (messageTimer_ > 0) {
            drawText(ui, message_, (w - textWidth(message_, s * 1.5f)) * 0.5f, h * 0.25f, s * 1.5f, Vec3(1.0f, 0.9f, 0.6f),
                     std::min(1.0f, messageTimer_ * 2));
        }

        if (showHelp_ || helpTimer_ > 0) {
            static const char* lines[] = {
                "WASD MOVE   SPACE JUMP / SWIM   SHIFT SPRINT",
                "MOUSE LOOK   LEFT HOLD MINE   RIGHT PLACE",
                "1-9 / WHEEL PICK SLOT   Q E CHANGE BLOCK",
                "MIDDLE CLICK COPY BLOCK   V CAMERA   F FLY",
                "L WISP LIGHT   T SKIP TIME   F5 SAVE",
                "F1 HELP   F3 INFO   ESC FREE MOUSE / QUIT",
            };
            const float alpha = showHelp_ ? 1.0f : std::min(1.0f, helpTimer_);
            float ly = h * 0.1f;
            OverlayQuad panel;
            panel.w = textWidth(lines[0], s) + s * 8;
            panel.x = (w - panel.w) * 0.5f;
            panel.y = ly - s * 4;
            panel.h = s * 7 * 6 + s * 6;
            panel.color = Vec3(0.05f, 0.07f, 0.05f);
            panel.alpha = 0.55f * alpha;
            ui.push_back(panel);
            for (const char* l : lines) {
                drawText(ui, l, panel.x + s * 4, ly, s, Vec3(0.95f, 0.92f, 0.8f), alpha);
                ly += s * 7;
            }
        }
        if (!window_.cursorCaptured() && opt_.screenshot.empty()) {
            const std::string m = "CLICK TO PLAY";
            drawText(ui, m, (w - textWidth(m, s * 2)) * 0.5f, h * 0.6f, s * 2, Vec3(1.0f));
        }
        renderer_.drawOverlay(ui, w, h);
    }

    Options opt_;
    Window window_;
    Renderer renderer_;
    Registry reg_;
    Camera cam_;
    fs::path assets_;
    std::string savePath_;
    std::vector<unsigned char> atlasPixels_;
    std::shared_ptr<Texture> atlas_;
    std::unique_ptr<World> world_;
    std::shared_ptr<Mesh> cube_, sphere_;
    ElfRig elf_;
    Player player_;
    Entity outline_ = NullEntity, wisp_ = NullEntity;
    std::vector<Entity> lanternLights_ = std::vector<Entity>(6, NullEntity);
    std::vector<Particle> particles_;
    RayHit target_;
    Vec3 camPos_;
    BlockId hotbar_[9] = {};
    int selected_ = 0;
    int mineX_ = 0, mineY_ = -1, mineZ_ = 0;
    float mineProgress_ = 0, swingTimer_ = 1, placeCooldown_ = 0, action_ = 0;
    float timeOfDay_ = 0.3f, animTime_ = 0;
    float messageTimer_ = 0, nameTimer_ = 0, helpTimer_ = 14.0f;
    std::string message_;
    bool thirdPerson_ = false, wispOn_ = true, wispInit_ = false, showHelp_ = false, showDebug_ = false;
    int fps_ = 0, fpsShown_ = 0;
    int burstSeed_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    try {
        Game game(argc, argv);
        return game.run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Elfstead failed: %s\n", e.what());
#ifdef _WIN32
        std::string msg = std::string("Elfstead failed to start:\n\n") + e.what();
        std::FILE* f = std::fopen("elfstead_error.txt", "w");
        if (f) {
            std::fputs(msg.c_str(), f);
            std::fclose(f);
        }
#endif
        return 1;
    }
}
