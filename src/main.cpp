// Elfstead: a block-building survival sandbox starring a small elf, built on the Kestrel engine.
//
// Command line (for automated testing):
//   --screenshot out.ppm  skip the title, wait for the world, run a scripted scene, save one frame, exit
//   --frames N            frames to run after loading before the screenshot (default 90)
//   --survival / --creative   game mode for a test world (screenshots default to creative)
//   --inventory / --menu  open the inventory / show the title screen in the screenshot
//   --third               start in third-person view
//   --time T              time of day, 0..1 (0.5 = noon)
//   --yaw Y --pitch P     camera angles in radians
//   --seed S              world seed for a new world
//   --fresh               ignore and don't write save files
//   --pos X Z             start at this column;  --height H  hover H blocks above the ground
//   --swimtest            check that the elf can climb out of water, then exit
//   --dumpaudio DIR       write every sound effect and music piece as .wav files, then exit
//   --selftest            check flowing water, doors, drops, crafting, survival stats, then exit
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "Animals.h"
#include "Atlas.h"
#include "Blocks.h"
#include "Font.h"
#include "Items.h"
#include "Physics.h"
#include "Sound.h"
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
constexpr float MaxHealth = 20, MaxHunger = 20, MaxBreath = 10;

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
    void setTint(Registry& reg, const Vec3& emissive) {
        for (Entity e : meshes) reg.get<MeshRenderer>(e).material.emissive = emissive;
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

// ---------------------------------------------------------------------------------------------
// The elf's movement.
// ---------------------------------------------------------------------------------------------
struct Player : Body {
    bool flying = false, headInWater = false;
    float walkPhase = 0;

    Player() {
        halfWidth = PlayerHalfWidth;
        height = PlayerHeight;
    }

    void update(const World& w, const Controls& in, float yaw, float dt) {
        const BlockId feetBlock = w.get(static_cast<int>(std::floor(pos.x)), static_cast<int>(std::floor(pos.y + 0.4f)), static_cast<int>(std::floor(pos.z)));
        const BlockId headBlock = w.get(static_cast<int>(std::floor(pos.x)), static_cast<int>(std::floor(pos.y + EyeHeight)), static_cast<int>(std::floor(pos.z)));
        inWater = isLiquid(feetBlock);
        headInWater = isLiquid(headBlock);

        const Vec3 fwd(std::sin(yaw), 0, -std::cos(yaw)), right(std::cos(yaw), 0, std::sin(yaw));
        Vec3 wish;
        if (in.forward) wish += fwd;
        if (in.back) wish -= fwd;
        if (in.right) wish += right;
        if (in.left) wish -= right;
        wish = normalize(wish);
        float speed = flying ? (in.sprint ? 22.0f : 11.0f) : (in.sprint ? 6.4f : 4.4f);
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
        integrate(w, dt);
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

// A little cube (blocks) or a flat card (everything else) showing an item, for items lying in the world.
std::shared_ptr<Mesh> makeItemMesh(ItemId id) {
    std::vector<Vertex> v;
    std::vector<std::uint32_t> idx;
    auto quad = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, int tile) {
        Vec2 uv0, uv1;
        tileUV(tile, uv0, uv1);
        const std::uint32_t base = static_cast<std::uint32_t>(v.size());
        const Vec3 p[4] = {p0, p1, p2, p3};
        const Vec2 uv[4] = {{uv0.x, uv1.y}, {uv1.x, uv1.y}, {uv1.x, uv0.y}, {uv0.x, uv0.y}};
        for (int k = 0; k < 4; ++k) {
            Vertex vert;
            vert.position = p[k];
            vert.normal = n;
            vert.uv = uv[k];
            v.push_back(vert);
        }
        for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(base + i);
    };
    const float h = 0.5f;
    const ItemInfo& ii = itemInfo(id);
    if (ii.isBlock) {
        const BlockInfo& bi = info(static_cast<BlockId>(id));
        quad({h, -h, h}, {h, -h, -h}, {h, h, -h}, {h, h, h}, {1, 0, 0}, bi.tileSide);
        quad({-h, -h, -h}, {-h, -h, h}, {-h, h, h}, {-h, h, -h}, {-1, 0, 0}, bi.tileSide);
        quad({-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}, {0, 0, 1}, bi.tileSide);
        quad({h, -h, -h}, {-h, -h, -h}, {-h, h, -h}, {h, h, -h}, {0, 0, -1}, bi.tileSide);
        quad({-h, h, h}, {h, h, h}, {h, h, -h}, {-h, h, -h}, {0, 1, 0}, bi.tileTop);
        quad({-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}, {0, -1, 0}, bi.tileBottom);
    } else {
        quad({-h, -h, 0}, {h, -h, 0}, {h, h, 0}, {-h, h, 0}, {0, 0, 1}, ii.icon);
        quad({h, -h, 0}, {-h, -h, 0}, {-h, h, 0}, {h, h, 0}, {0, 0, -1}, ii.icon);
    }
    return std::make_shared<Mesh>(v, idx);
}

struct Particle {
    Entity e;
    Vec3 vel;
    float life, maxLife, size;
};

struct Pickup {
    Entity e = NullEntity;
    Stack stack;
    Vec3 pos, vel;
    float age = 0, delay = 0.4f, spin = 0;
};

enum class GameMode : std::uint8_t { Survival, Creative };
enum class Screen { Title, Playing, Paused, Inventory, Settings, Dead };
enum class Action { None, Continue, NewSurvival, NewCreative, ToTitle, Quit, Respawn };

struct Options {
    std::string screenshot, dumpAudio;
    int frames = 90;
    bool third = false, fresh = false, swimTest = false, selfTest = false, survival = false, inventory = false, menu = false;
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
        else if (a == "--dumpaudio") o.dumpAudio = next();
        else if (a == "--frames") o.frames = std::atoi(next());
        else if (a == "--third") o.third = true;
        else if (a == "--fresh") o.fresh = true;
        else if (a == "--swimtest") o.swimTest = o.fresh = true;
        else if (a == "--selftest") o.selfTest = o.fresh = true;
        else if (a == "--survival") o.survival = true;
        else if (a == "--creative") o.survival = false;
        else if (a == "--inventory") o.inventory = true;
        else if (a == "--menu") o.menu = true;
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

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// Player preferences, kept in saves/settings.cfg.
struct Settings {
    float music = 0.5f, sfx = 0.8f, sensitivity = 1.0f, fov = 70.0f;
    int viewDistance = 11;
    bool showFps = false;
    std::string lastWorld = "world.elf";

    void load(const fs::path& p) {
        std::ifstream f(p);
        std::string line;
        while (std::getline(f, line)) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (k == "music") music = clampf(static_cast<float>(std::atof(v.c_str())), 0, 1);
            else if (k == "sfx") sfx = clampf(static_cast<float>(std::atof(v.c_str())), 0, 1);
            else if (k == "sensitivity") sensitivity = clampf(static_cast<float>(std::atof(v.c_str())), 0.2f, 3.0f);
            else if (k == "fov") fov = clampf(static_cast<float>(std::atof(v.c_str())), 50, 100);
            else if (k == "view") viewDistance = std::clamp(std::atoi(v.c_str()), 5, 16);
            else if (k == "fps") showFps = v == "1";
            else if (k == "world" && !v.empty() && v.find_first_of("/\\") == std::string::npos) lastWorld = v;
        }
    }
    void save(const fs::path& p) const {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        std::ofstream f(p);
        f << "music=" << music << "\nsfx=" << sfx << "\nsensitivity=" << sensitivity << "\nfov=" << fov << "\nview=" << viewDistance
          << "\nfps=" << (showFps ? 1 : 0) << "\nworld=" << lastWorld << "\n";
    }
};

// Little binary writer/reader for the game's part of a save file.
struct Bytes {
    std::vector<std::uint8_t> d;
    std::size_t at = 0;
    bool ok = true;
    template <class T>
    void put(const T& v) {
        const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
        d.insert(d.end(), p, p + sizeof(T));
    }
    template <class T>
    T get() {
        T v{};
        if (at + sizeof(T) > d.size()) {
            ok = false;
            return v;
        }
        std::memcpy(&v, d.data() + at, sizeof(T));
        at += sizeof(T);
        return v;
    }
};

class Game {
public:
    Game(int argc, char** argv) : opt_(parseArgs(argc, argv)), window_(1600, 900, "Elfstead", opt_.screenshot.empty()) {
        assets_ = findAssets(argv[0]);
        savesDir_ = assets_.parent_path() / "saves";
        if (!opt_.fresh) settings_.load(savesDir_ / "settings.cfg");
        atlasPixels_ = buildAtlas();
        atlas_ = std::make_shared<Texture>(AtlasTiles * TileSize, AtlasTiles * TileSize, atlasPixels_.data(), true, 4);
        sound_ = std::make_unique<SoundBank>();
        applySettings();

        renderer_.crosshair = true;
        renderer_.shadowRange = 40.0f;

        elf_.build(reg_, assets_);
        animals_ = std::make_unique<Animals>(reg_, assets_);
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
        cam_.zFar = 400.0f;
        thirdPerson_ = opt_.third;
    }

    ~Game() { leaveWorld(false); }

    int run() {
        if (!opt_.dumpAudio.empty()) {
            const int n = sound_->dumpWavs(opt_.dumpAudio);
            std::printf("wrote %d sound files to %s\n", n, opt_.dumpAudio.c_str());
            return n > 0 ? 0 : 1;
        }
        const bool testing = !opt_.screenshot.empty() || opt_.swimTest || opt_.selfTest;
        if (testing) {
            startNewWorld(opt_.survival ? GameMode::Survival : GameMode::Creative, opt_.seed ? opt_.seed : 20261208u, true);
            if (!world_) return 0;
            applyTestOptions();
            if (opt_.swimTest) return swimTest();
            if (opt_.selfTest) return selfTest();
            setScreen(opt_.menu ? Screen::Title : (opt_.inventory ? Screen::Inventory : Screen::Playing));
        } else {
            // The title screen shows the last world in the background (or a fresh one to explore).
            const fs::path last = savesDir_ / settings_.lastWorld;
            std::error_code ec;
            if (fs::exists(last, ec)) openWorld(last.string());
            else startNewWorld(GameMode::Survival, freshSeed(), true);
            if (!world_) return 0;
            setScreen(Screen::Title);
        }

        double last = window_.time();
        double titleTimer = 0;
        int framesSinceTitle = 0, frame = 0, timedFrames = 0;
        double frameMs = 0;
        while (!window_.shouldClose() && !quit_) {
            window_.pollEvents();
            const double now = window_.time();
            float dt = static_cast<float>(now - last);
            const double realDtMs = (now - last) * 1000.0;
            last = now;
            if (!opt_.screenshot.empty()) dt = 1.0f / 60.0f;
            dt = std::min(dt, 0.05f);
            if ((titleTimer += dt) > 0.5) {
                fpsShown_ = static_cast<int>(framesSinceTitle / titleTimer);
                titleTimer = 0;
                framesSinceTitle = 0;
            }
            ++framesSinceTitle;

            runPendingAction();
            if (!world_) break;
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
                std::printf("%s %s (chunks loaded: %zu, draw calls: %d, animals: %zu, update+render %.2f ms/frame)\n",
                            ok ? "Saved" : "FAILED to save", opt_.screenshot.c_str(), world_->loadedChunks(), renderer_.drawCalls(),
                            animals_->count(), timedFrames ? frameMs / timedFrames : 0.0);
                return ok ? 0 : 1;
            }
            window_.swapBuffers();
            ++frame;
        }
        saveGame();
        return 0;
    }

private:
    // =========================================================================================
    // Worlds: opening, creating, leaving, saving
    // =========================================================================================
    std::uint32_t freshSeed() const {
        return static_cast<std::uint32_t>(std::chrono::system_clock::now().time_since_epoch().count() & 0x7fffffff) | 1u;
    }

    std::string nextWorldPath() const {
        std::error_code ec;
        for (int i = 1;; ++i) {
            const fs::path p = savesDir_ / (i == 1 ? std::string("world.elf") : "world" + std::to_string(i) + ".elf");
            if (!fs::exists(p, ec)) return p.string();
        }
    }

    void resetPlayerState() {
        inventory_.clear();
        carried_.clear();
        health_ = MaxHealth;
        hunger_ = MaxHunger;
        warmth_ = 55.0f;
        breath_ = MaxBreath;
        exhaustion_ = 0;
        player_ = Player();
        selected_ = 0;
        hurtFlash_ = 0;
    }

    void giveCreativeKit() {
        inventory_.clear();
        const auto& pal = creativePalette();
        for (int i = 0; i < Inventory::Size && i < static_cast<int>(pal.size()); ++i)
            inventory_.slots[i] = {pal[static_cast<std::size_t>(i)], itemInfo(pal[static_cast<std::size_t>(i)]).maxStack, 0};
    }

    void createWorld(std::uint32_t seed) {
        leaveWorld(false);
        world_ = std::make_unique<World>(reg_, atlas_, seed);
        world_->viewRadius = settings_.viewDistance;
        animals_->spawning = true;
        resetPlayerState();
    }

    void startNewWorld(GameMode mode, std::uint32_t seed, bool preview) {
        createWorld(seed);
        savePath_ = preview ? std::string() : nextWorldPath();
        worldIsPreview_ = preview;
        mode_ = mode;
        player_.pos = findSpawn();
        spawn_ = player_.pos;
        timeOfDay_ = 0.3f;
        cam_.yaw = 0.6f;
        cam_.pitch = -0.1f;
        if (mode_ == GameMode::Creative) giveCreativeKit();
        if (!loadWorld()) world_.reset();
    }

    void openWorld(const std::string& path) {
        createWorld(freshSeed());
        const World::SaveHeader saved = world_->load(path);
        savePath_ = path;
        worldIsPreview_ = false;
        if (saved.valid) {
            player_.pos = saved.playerPos;
            cam_.yaw = saved.yaw;
            cam_.pitch = saved.pitch;
            timeOfDay_ = saved.timeOfDay;
            spawn_ = findSpawn();
            if (!readGameData(saved.game)) {
                // Worlds from before survival mode: creative, with the full palette.
                mode_ = GameMode::Creative;
                giveCreativeKit();
            }
        } else {
            mode_ = GameMode::Survival;
            player_.pos = spawn_ = findSpawn();
            timeOfDay_ = 0.3f;
        }
        if (!loadWorld()) world_.reset();
    }

    void leaveWorld(bool save) {
        if (!world_) return;
        if (save) saveGame();
        animals_->clear();
        for (Pickup& p : pickups_) reg_.destroy(p.e);
        pickups_.clear();
        for (Particle& p : particles_) reg_.destroy(p.e);
        particles_.clear();
        world_.reset();
    }

    std::vector<std::uint8_t> writeGameData() const {
        Bytes b;
        b.put<std::uint32_t>(0x31474C45u); // "ELG1"
        b.put<std::uint8_t>(static_cast<std::uint8_t>(mode_));
        for (float f : {health_, hunger_, warmth_, breath_, exhaustion_, spawn_.x, spawn_.y, spawn_.z}) b.put(f);
        b.put<std::uint8_t>(static_cast<std::uint8_t>(selected_));
        b.put<std::uint8_t>(player_.flying ? 1 : 0);
        auto putStack = [&](const Stack& s) {
            b.put<std::uint16_t>(s.empty() ? 0 : s.id);
            b.put<std::uint16_t>(static_cast<std::uint16_t>(s.empty() ? 0 : s.count));
            b.put<std::uint16_t>(static_cast<std::uint16_t>(s.wear));
        };
        for (const Stack& s : inventory_.slots) putStack(s);
        putStack(inventory_.worn);
        return b.d;
    }

    bool readGameData(const std::vector<std::uint8_t>& data) {
        if (data.size() < 8) return false;
        Bytes b;
        b.d = data;
        if (b.get<std::uint32_t>() != 0x31474C45u) return false;
        mode_ = b.get<std::uint8_t>() == 1 ? GameMode::Creative : GameMode::Survival;
        health_ = b.get<float>();
        hunger_ = b.get<float>();
        warmth_ = b.get<float>();
        breath_ = b.get<float>();
        exhaustion_ = b.get<float>();
        spawn_.x = b.get<float>();
        spawn_.y = b.get<float>();
        spawn_.z = b.get<float>();
        selected_ = std::clamp<int>(b.get<std::uint8_t>(), 0, 8);
        player_.flying = b.get<std::uint8_t>() != 0;
        auto getStack = [&](Stack& s) {
            s.id = b.get<std::uint16_t>();
            s.count = b.get<std::uint16_t>();
            s.wear = b.get<std::uint16_t>();
            if (s.id >= I::End || (s.id >= B::Count && s.id < I::Twig)) s.clear();
            if (s.empty()) s.clear();
        };
        for (Stack& s : inventory_.slots) getStack(s);
        getStack(inventory_.worn);
        if (!b.ok) return false;
        health_ = clampf(health_, 1, MaxHealth);
        hunger_ = clampf(hunger_, 0, MaxHunger);
        return true;
    }

    void saveGame() {
        if (opt_.fresh || !world_ || worldIsPreview_ || savePath_.empty()) return;
        std::error_code ec;
        fs::create_directories(fs::path(savePath_).parent_path(), ec);
        World::SaveHeader h;
        h.playerPos = player_.pos;
        h.yaw = cam_.yaw;
        h.pitch = cam_.pitch;
        h.timeOfDay = timeOfDay_;
        h.game = writeGameData();
        if (world_->save(savePath_, h)) flash("WORLD SAVED");
        else flash("COULD NOT SAVE");
        settings_.lastWorld = fs::path(savePath_).filename().string();
        settings_.save(savesDir_ / "settings.cfg");
    }

    void applySettings() {
        sound_->setVolumes(settings_.sfx, settings_.music);
        cam_.fovY = radians(settings_.fov);
        if (world_) world_->viewRadius = settings_.viewDistance;
    }

    void applyTestOptions() {
        if (opt_.hasPos) player_.pos = Vec3(opt_.posX + 0.5f, static_cast<float>(world_->terrainHeight(opt_.posX, opt_.posZ) + 1), opt_.posZ + 0.5f);
        if (opt_.height > 0) {
            player_.pos.y = std::max(player_.pos.y, static_cast<float>(SeaLevel + 1)) + opt_.height;
            player_.flying = true;
        }
        if (opt_.time >= 0) timeOfDay_ = opt_.time;
        if (opt_.yaw < 1e8f) cam_.yaw = opt_.yaw;
        if (opt_.pitch < 1e8f) cam_.pitch = opt_.pitch;
        if (opt_.hasPos || opt_.height > 0) loadWorld();
        helpTimer_ = 0;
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
            renderer_.render(reg_, cam_, w, h);
            renderer_.drawOverlay(ui, w, h);
            window_.swapBuffers();
        }
        settlePlayer();
        return true;
    }

    void settlePlayer() {
        while (player_.collides(*world_, player_.pos) && player_.pos.y < CY) player_.pos.y += 1.0f;
    }

    void runPendingAction() {
        const Action a = pending_;
        pending_ = Action::None;
        switch (a) {
        case Action::None: break;
        case Action::Continue: setScreen(Screen::Playing); break;
        case Action::NewSurvival:
        case Action::NewCreative: {
            const GameMode m = a == Action::NewSurvival ? GameMode::Survival : GameMode::Creative;
            if (worldIsPreview_) { // the world behind the title is unsaved and new: play in it
                worldIsPreview_ = false;
                savePath_ = nextWorldPath();
                mode_ = m;
                resetPlayerState();
                player_.pos = spawn_ = findSpawn();
                settlePlayer();
                if (m == GameMode::Creative) giveCreativeKit();
            } else {
                saveGame();
                startNewWorld(m, freshSeed(), false);
                if (!world_) return;
            }
            saveGame();
            helpTimer_ = 14.0f;
            setScreen(Screen::Playing);
            flash(m == GameMode::Survival ? "SURVIVAL: GATHER, CRAFT, STAY FED AND WARM" : "CREATIVE: BUILD ANYTHING");
            break;
        }
        case Action::ToTitle:
            saveGame();
            setScreen(Screen::Title);
            break;
        case Action::Quit: quit_ = true; break;
        case Action::Respawn:
            resetPlayerStatsOnly();
            player_.pos = spawn_;
            player_.vel = Vec3();
            world_->update(player_.pos, 200.0f);
            loadWorld();
            setScreen(Screen::Playing);
            break;
        }
    }

    void resetPlayerStatsOnly() {
        health_ = MaxHealth;
        hunger_ = MaxHunger;
        warmth_ = 55.0f;
        breath_ = MaxBreath;
        exhaustion_ = 0;
        hurtFlash_ = 0;
    }

    void setScreen(Screen s) {
        if (s == Screen::Inventory) refreshStations();
        if (screen_ == Screen::Inventory && s != Screen::Inventory) returnCarried();
        screen_ = s;
        if (!opt_.screenshot.empty()) return;
        window_.setCursorCaptured(s == Screen::Playing);
    }

    // =========================================================================================
    // Tests
    // =========================================================================================

    // Regression test for "can't climb out of water": build a pond whose bank is one block above the
    // water surface, put the elf in it facing the bank, and hold forward + jump.
    int swimTest() {
        const int x0 = static_cast<int>(std::floor(player_.pos.x)), z0 = static_cast<int>(std::floor(player_.pos.z));
        const int top = static_cast<int>(std::floor(player_.pos.y)) + 6; // water surface block
        for (int x = x0 - 3; x <= x0 + 6; ++x)
            for (int z = z0 - 3; z <= z0 + 3; ++z)
                for (int y = top - 3; y <= top + 4; ++y) {
                    BlockId b = B::Air;
                    if (y == top - 3) b = B::Slate;
                    else if (x >= x0 + 3) b = y <= top + 1 ? B::Slate : B::Air;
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

    // Checks the survival systems against a real world, without drawing.
    int selfTest() {
        int failures = 0;
        auto check = [&](bool ok, const char* what) {
            std::printf("selftest: %s - %s\n", ok ? "PASS" : "FAIL", what);
            if (!ok) ++failures;
        };
        const int x0 = static_cast<int>(std::floor(player_.pos.x)) + 4, z0 = static_cast<int>(std::floor(player_.pos.z)) + 4;
        const int base = static_cast<int>(std::floor(player_.pos.y)) + 20; // build in the air, away from terrain

        // 1. Flowing water: a source on a slate floor spreads out, then dries up when the source goes.
        for (int x = x0 - 8; x <= x0 + 8; ++x)
            for (int z = z0 - 8; z <= z0 + 8; ++z) world_->set(x, base, z, B::Slate);
        world_->set(x0, base + 1, z0, B::Water);
        for (int i = 0; i < 40; ++i) world_->tickFluids(1000);
        int wet = 0;
        for (int x = x0 - 8; x <= x0 + 8; ++x)
            for (int z = z0 - 8; z <= z0 + 8; ++z) wet += isLiquid(world_->get(x, base + 1, z)) ? 1 : 0;
        check(wet > 40 && isLiquid(world_->get(x0 + MaxFlow, base + 1, z0)) && !isLiquid(world_->get(x0 + MaxFlow + 1, base + 1, z0)),
              "water spreads from a source over a floor, as far as it should");
        world_->set(x0, base + 1, z0, B::Air);
        for (int i = 0; i < 60; ++i) world_->tickFluids(1000);
        wet = 0;
        for (int x = x0 - 8; x <= x0 + 8; ++x)
            for (int z = z0 - 8; z <= z0 + 8; ++z) wet += isLiquid(world_->get(x, base + 1, z)) ? 1 : 0;
        check(wet == 0, "flowing water dries up when its source is removed");
        // Water falls down a hole dug in the floor.
        world_->set(x0, base + 1, z0, B::Water);
        world_->set(x0 + 1, base, z0, B::Air);
        world_->set(x0 + 1, base - 1, z0, B::Slate);
        for (int i = 0; i < 40; ++i) world_->tickFluids(1000);
        check(isLiquid(world_->get(x0 + 1, base, z0)), "water pours into a hole dug next to it");
        world_->set(x0, base + 1, z0, B::Air);
        for (int i = 0; i < 80; ++i) world_->tickFluids(1000);

        // 2. Doors: closed blocks the elf, open lets it through.
        for (int x = x0 - 3; x <= x0 + 3; ++x)
            for (int z = z0 - 3; z <= z0 + 3; ++z) world_->set(x, base, z, B::Slate);
        world_->set(x0, base + 1, z0, doorBlock(true, false, false));
        world_->set(x0, base + 2, z0, doorBlock(true, true, false));
        Player p;
        p.pos = Vec3(x0 + 0.5f, base + 1.0f, z0 - 1.5f);
        Controls fwd;
        fwd.forward = true;
        for (int f = 0; f < 90; ++f) p.update(*world_, fwd, PI, 1.0f / 60.0f); // yaw PI faces +Z
        check(p.pos.z < z0 + 0.5f && p.pos.z > z0 - 1.0f, "a closed door stops the elf");
        toggleDoor(x0, base + 1, z0, false);
        for (int f = 0; f < 90; ++f) p.update(*world_, fwd, PI, 1.0f / 60.0f);
        check(p.pos.z > z0 + 1.2f, "an open door lets the elf walk through");
        check(world_->get(x0, base + 2, z0) == doorBlock(true, true, true), "both halves of a door open together");

        // 3. Drops and crafting.
        inventory_.clear();
        for (const Stack& s : dropsFor(B::Barkwood, 0.5f)) inventory_.add(s.id, s.count);
        check(inventory_.count(B::Barkwood) == 1, "chopping barkwood drops a barkwood block");
        check(!dropsFor(B::Slate, 0.5f).empty() && dropsFor(B::Slate, 0.5f)[0].id == B::Rubble, "mining slate gives rubble");
        inventory_.add(B::Barkwood, 3);
        const Recipe* boards = nullptr;
        for (const Recipe& r : recipes())
            if (r.output == B::Boards && r.inputs[0].id == B::Barkwood) boards = &r;
        mode_ = GameMode::Survival;
        stations_[0] = stations_[1] = false;
        check(boards && craft(*boards) && inventory_.count(B::Boards) == 4 && inventory_.count(B::Barkwood) == 3, "crafting boards from barkwood");
        const Recipe* pick = nullptr;
        for (const Recipe& r : recipes())
            if (r.output == I::TwigPick) pick = &r;
        inventory_.add(I::Twig, 2);
        check(pick && !craft(*pick), "a twig pick needs a tinker's table nearby");
        stations_[0] = true;
        check(pick && craft(*pick) && inventory_.count(I::TwigPick) == 1, "crafting a twig pick at a tinker's table");

        // 4. Survival: hunger drains, cold hurts, food helps.
        resetPlayerStatsOnly();
        hunger_ = 0;
        for (int i = 0; i < 60 * 10; ++i) updateSurvival(1.0f / 60.0f, 20.0f);
        check(health_ < MaxHealth, "starving costs health");
        resetPlayerStatsOnly();
        warmth_ = 10.0f;
        for (int i = 0; i < 60 * 6; ++i) updateSurvival(1.0f / 60.0f, -40.0f);
        check(health_ < MaxHealth, "freezing costs health");
        hunger_ = 5;
        inventory_.clear();
        inventory_.slots[0] = {I::Roastmeat, 2, 0};
        selected_ = 0;
        check(tryEat() && hunger_ == 13 && inventory_.count(I::Roastmeat) == 1, "eating roast wildmeat restores hunger");

        // 5. Animals: spawn one and hit it until it drops something.
        animals_->clear();
        animals_->spawn(Species::Woolhorn, Vec3(x0 + 0.5f, base + 1.0f, z0 + 2.5f));
        Animals::HurtResult hr;
        for (int i = 0; i < 10 && !hr.killed; ++i)
            hr = animals_->hurt(0, 3, Vec3(x0 + 0.5f, base + 1.0f, z0 - 1.0f), *sound_, eye(), Vec3(1, 0, 0));
        bool fleece = false;
        for (const Stack& s : hr.drops) fleece |= s.id == I::Fleece;
        check(hr.killed && fleece, "a woolhorn drops fleece");

        std::printf("selftest: %s (%d failed)\n", failures ? "FAILED" : "ALL PASSED", failures);
        return failures ? 1 : 0;
    }

    // Automated screenshot scene: build a little lantern-lit wall with a door in front of the elf.
    void scriptedFrame(int frame) {
        if (frame == 1) {
            const Vec3 f(std::sin(cam_.yaw), 0, -std::cos(cam_.yaw));
            const int bx = static_cast<int>(std::floor(player_.pos.x + f.x * 4)), bz = static_cast<int>(std::floor(player_.pos.z + f.z * 4));
            const int by = world_->terrainHeight(bx, bz) + 1;
            const Vec3 r(std::cos(cam_.yaw), 0, std::sin(cam_.yaw));
            const bool alongX = std::fabs(r.x) > std::fabs(r.z);
            for (int i = -3; i <= 3; ++i)
                for (int y = 0; y < 3; ++y) {
                    const int x = bx + static_cast<int>(std::round(r.x * i)), z = bz + static_cast<int>(std::round(r.z * i));
                    BlockId b = y == 2 ? B::Boards : B::Elfbrick;
                    if (i == 2 && y == 1) b = B::Pane;
                    if (i == 0 && y < 2) b = doorBlock(alongX, y == 1, false);
                    world_->set(x, by + y, z, b);
                }
            const int lx = bx + static_cast<int>(std::round(r.x * -2)), lz = bz + static_cast<int>(std::round(r.z * -2));
            const int fx = lx - static_cast<int>(std::round(f.x * 2)), fz = lz - static_cast<int>(std::round(f.z * 2));
            world_->set(fx, world_->terrainHeight(fx, fz) + 1, fz, B::Lantern);
            const int hx = bx + static_cast<int>(std::round(r.x * 2 - f.x * 2)), hz = bz + static_cast<int>(std::round(r.z * 2 - f.z * 2));
            world_->set(hx, world_->terrainHeight(hx, hz) + 1, hz, B::Hearth);
            const int tx = bx + static_cast<int>(std::round(r.x * 3 - f.x * 2)), tz = bz + static_cast<int>(std::round(r.z * 3 - f.z * 2));
            world_->set(tx, world_->terrainHeight(tx, tz) + 1, tz, B::Tinker);
            // A few animals to look at, and some items lying around.
            auto onGround = [&](float x, float z) {
                return Vec3(x, static_cast<float>(world_->terrainHeight(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(z))) + 1), z);
            };
            animals_->spawn(Species::Mossboar, onGround(bx - f.x * 2 - r.x * 2 + 0.5f, bz - f.z * 2 - r.z * 2 + 0.5f));
            animals_->spawn(Species::Puffhen, onGround(bx - f.x * 1.5f - r.x * 0.5f + 0.5f, bz - f.z * 1.5f - r.z * 0.5f + 0.5f));
            animals_->spawn(Species::Woolhorn, onGround(bx - f.x * 2.2f + r.x * 1.0f + 0.5f, bz - f.z * 2.2f + r.z * 1.0f + 0.5f));
            animals_->spawning = false;
            spawnPickup({I::Amber, 1, 0}, player_.pos + f * 2.0f + r * 0.6f + Vec3(0, 0.5f, 0), Vec3());
            spawnPickup({B::Barkwood, 1, 0}, player_.pos + f * 2.2f - r * 0.6f + Vec3(0, 0.5f, 0), Vec3());
            if (mode_ == GameMode::Survival) {
                inventory_.add(I::SlatePick, 1);
                inventory_.add(I::TwigAxe, 1);
                inventory_.add(B::Boards, 24);
                inventory_.add(B::Rubble, 12);
                inventory_.add(I::Roastmeat, 3);
                inventory_.add(I::Twig, 6);
                inventory_.add(I::Amber, 2);
                inventory_.add(B::Tinker, 1);
                inventory_.add(I::Door, 2);
                health_ = 17;
                hunger_ = 13;
                warmth_ = 38;
                refreshStations();
            }
        }
        player_.update(*world_, Controls(), cam_.yaw, 1.0f / 60.0f);
        target_ = pick();
    }

    // =========================================================================================
    // Input and actions
    // =========================================================================================
    Vec3 eye() const { return player_.pos + Vec3(0, EyeHeight, 0); }
    bool survival() const { return mode_ == GameMode::Survival; }
    Stack& held() { return inventory_.slots[selected_]; }

    void flash(const std::string& s) {
        message_ = s;
        messageTimer_ = 2.5f;
    }

    void handleInput(float dt) {
        Input& in = window_.input();
        if (screen_ != Screen::Playing) {
            if (in.keyPressed(Key::Escape)) {
                if (screen_ == Screen::Paused || screen_ == Screen::Inventory) setScreen(Screen::Playing);
                else if (screen_ == Screen::Settings) setScreen(settingsReturn_);
            }
            if (screen_ == Screen::Inventory && (in.keyPressed(Key::E) || in.keyPressed(Key::Tab))) setScreen(Screen::Playing);
            // The world keeps going under the inventory (but not under the menus).
            if (screen_ == Screen::Inventory) player_.update(*world_, Controls(), cam_.yaw, dt);
            return;
        }
        if (in.keyPressed(Key::Escape)) {
            setScreen(Screen::Paused);
            return;
        }
        if (!window_.cursorCaptured()) {
            if (in.mousePressed(Mouse::Left)) window_.setCursorCaptured(true);
            return;
        }
        if (in.keyPressed(Key::E) || in.keyPressed(Key::Tab)) {
            setScreen(Screen::Inventory);
            return;
        }
        const Vec2 md = in.mouseDelta();
        cam_.look(md.x, md.y, 0.0022f * settings_.sensitivity);

        if (in.keyPressed(Key::V)) thirdPerson_ = !thirdPerson_;
        if (in.keyPressed(Key::F)) {
            if (survival()) {
                flash("NO FLYING IN SURVIVAL");
            } else {
                player_.flying = !player_.flying;
                player_.vel = Vec3();
                flash(player_.flying ? "FLYING (SPACE / CTRL)" : "WALKING");
            }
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
        if (in.keyPressed(Key::Q) && !held().empty()) dropFromSlot(held(), in.keyDown(Key::LeftControl) ? held().count : 1);

        const Controls c = Controls::fromInput(in);
        const bool wasInWater = player_.inWater;
        const Vec3 before = player_.pos;
        player_.update(*world_, c, cam_.yaw, dt);
        afterMove(before, wasInWater, c, dt);

        // Left button: hit a creature, or mine (hold; harder blocks take longer).
        float animalDist = 0;
        const float reachExtra = thirdPerson_ ? length(camPos_ - eye()) : 0.0f;
        const int animal = animals_->raycast(camPos_, cam_.forward(), Reach + reachExtra, animalDist);
        target_ = pick();
        const bool aimAnimal = animal >= 0 && (!target_.hit || animalDist < target_.distance);
        hitCooldown_ -= dt;
        if (in.mouseDown(Mouse::Left) && aimAnimal) {
            if (in.mousePressed(Mouse::Left) || hitCooldown_ <= 0) {
                hitCooldown_ = 0.45f;
                action_ = 1.0f;
                const Stack& h = held();
                const float dmg = h.empty() ? 1.0f : static_cast<float>(itemInfo(h.id).damage);
                const auto r = animals_->hurt(animal, dmg, player_.pos, *sound_, camPos_, cam_.right());
                excitement_ = std::min(1.0f, excitement_ + 0.25f);
                if (!h.empty() && itemInfo(h.id).tool != Tool::None) wearTool(held());
                exhaustion_ += 0.1f;
                if (r.killed) {
                    spawnBurstColor(r.where, Vec3(0.9f, 0.85f, 0.75f), 0.0f);
                    if (survival())
                        for (const Stack& s : r.drops) spawnPickup(s, r.where, Vec3(0, 3, 0));
                }
            }
            mineProgress_ = 0;
        } else if (in.mouseDown(Mouse::Left) && target_.hit) {
            mine(dt);
        } else {
            mineProgress_ = 0;
            swingTimer_ = 1.0f;
        }

        // Right button: use a door or station, eat, put on a cloak, or place (hold to keep placing).
        placeCooldown_ -= dt;
        if (in.mousePressed(Mouse::Right)) placeCooldown_ = 0;
        if (in.mouseDown(Mouse::Right) && placeCooldown_ <= 0) {
            placeCooldown_ = 0.22f;
            useHeldOrTarget(in.mousePressed(Mouse::Right));
            target_ = pick();
        }
        if (in.mousePressed(Mouse::Middle) && target_.hit && !survival()) {
            ItemId id = target_.block;
            if (isDoor(target_.block)) id = I::Door;
            if (isLiquid(target_.block) || target_.block == B::Bedrock) id = I::None;
            if (id != I::None) {
                held() = {id, itemInfo(id).maxStack, 0};
                selectSlot(selected_);
            }
        }
    }

    void afterMove(const Vec3& before, bool wasInWater, const Controls& c, float dt) {
        // Footsteps on whatever is underfoot.
        const float moved = length(Vec3(player_.pos.x - before.x, 0, player_.pos.z - before.z));
        if (player_.onGround && !player_.inWater) {
            stepDistance_ += moved;
            if (stepDistance_ > 1.9f) {
                stepDistance_ = 0;
                const BlockId under = world_->get(static_cast<int>(std::floor(player_.pos.x)), static_cast<int>(std::floor(player_.pos.y - 0.05f)),
                                                  static_cast<int>(std::floor(player_.pos.z)));
                Sfx s = Sfx::StepSoil;
                switch (info(under).mat) {
                case Mat::Stone: case Mat::Glass: s = Sfx::StepStone; break;
                case Mat::Wood: s = Sfx::StepWood; break;
                case Mat::Plant: s = Sfx::StepPlant; break;
                default: break;
                }
                sound_->play(s, 0.35f, 0.12f);
            }
        }
        if (player_.inWater && !wasInWater && before.y - player_.pos.y > 0.04f) sound_->play(Sfx::Splash, 0.6f);
        // Hunger costs of moving.
        if (survival()) {
            exhaustion_ += moved * (c.sprint ? 0.015f : 0.004f);
            if (c.jump && player_.vel.y > 8.0f) exhaustion_ += 0.02f;
            // Falling hurts (unless you land in water).
            if (player_.landingSpeed > 13.0f && !player_.inWater && !player_.flying)
                damage((player_.landingSpeed - 11.0f) * 0.9f, "FELL TOO FAR");
        }
        (void)dt;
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

    float mineTime(BlockId b) const {
        const BlockInfo& bi = info(b);
        if (bi.hardness < 0) return -1;
        if (!survival()) return std::min(0.2f, bi.hardness * 0.15f);
        float speed = 1.0f;
        const Stack& h = inventory_.slots[selected_];
        const ItemInfo& ii = itemInfo(h.empty() ? I::None : h.id);
        const bool pickJob = bi.mat == Mat::Stone || bi.mat == Mat::Glass;
        const bool axeJob = bi.mat == Mat::Wood;
        if ((ii.tool == Tool::Pick && pickJob) || (ii.tool == Tool::Axe && axeJob)) speed = ii.toolSpeed;
        else if (pickJob) speed = 0.3f; // bare hands on stone are slow
        return bi.hardness / speed;
    }

    void mine(float dt) {
        const bool same = target_.x == mineX_ && target_.y == mineY_ && target_.z == mineZ_;
        if (!same) mineProgress_ = 0;
        mineX_ = target_.x;
        mineY_ = target_.y;
        mineZ_ = target_.z;
        const float t = mineTime(target_.block);
        if (t < 0) return;
        mineProgress_ += t <= 0 ? 1.0f : dt / t;
        swingTimer_ += dt;
        if (swingTimer_ > 0.25f) {
            swingTimer_ = 0;
            action_ = 1.0f;
            sound_->play(digSound(target_.block), 0.35f, 0.1f);
        }
        if (mineProgress_ >= 1.0f) {
            breakBlock(target_.x, target_.y, target_.z, true);
            mineProgress_ = 0;
            target_ = pick();
        }
    }

    static Sfx digSound(BlockId b) {
        switch (info(b).mat) {
        case Mat::Stone: return Sfx::DigStone;
        case Mat::Wood: return Sfx::DigWood;
        case Mat::Plant: return Sfx::DigPlant;
        case Mat::Glass: return Sfx::DigGlass;
        default: return Sfx::DigSoil;
        }
    }

    float random01() {
        rng_ = rng_ * 1664525u + 1013904223u;
        return (rng_ >> 8) * (1.0f / 16777216.0f);
    }

    void wearTool(Stack& s) {
        const ItemInfo& ii = itemInfo(s.id);
        if (!survival() || ii.durability <= 0) return;
        if (++s.wear >= ii.durability) {
            flash(upper(ii.name) + " BROKE");
            s.clear();
            sound_->play(Sfx::DigStone, 0.8f, 0.0f);
        }
    }

    void breakBlock(int x, int y, int z, bool byPlayer) {
        BlockId b = world_->get(x, y, z);
        if (b == B::Air || info(b).hardness < 0) return;
        // Doors come apart as a pair.
        if (isDoor(b)) {
            const int oy = doorIsUpper(b) ? y - 1 : y + 1;
            if (isDoor(world_->get(x, oy, z))) world_->set(x, oy, z, B::Air);
            if (doorIsUpper(b)) b = world_->get(x, y, z) == b ? doorBlock(doorAlongX(b), false, doorIsOpen(b)) : b;
        }
        world_->set(x, y, z, B::Air);
        const Vec3 at(x + 0.5f, y + 0.5f, z + 0.5f);
        spawnBurst(at, b);
        sound_->playAt(digSound(b), at, camPos_, cam_.right(), 0.9f);
        if (survival() && byPlayer) {
            for (const Stack& s : dropsFor(b, random01())) spawnPickup(s, at, Vec3());
            const Stack& h = held();
            if (!h.empty() && itemInfo(h.id).tool != Tool::None) wearTool(held());
            exhaustion_ += 0.025f;
        }
        // Plants (and doors) standing on the block fall with it.
        const BlockId above = world_->get(x, y + 1, z);
        if (info(above).shape == Shape::Cross || (isDoor(above) && !doorIsUpper(above))) breakBlock(x, y + 1, z, byPlayer);
    }

    void toggleDoor(int x, int y, int z, bool withSound = true) {
        const BlockId b = world_->get(x, y, z);
        if (!isDoor(b)) return;
        const int lowerY = doorIsUpper(b) ? y - 1 : y;
        const bool open = !doorIsOpen(b);
        for (int k = 0; k < 2; ++k)
            if (isDoor(world_->get(x, lowerY + k, z))) world_->set(x, lowerY + k, z, doorBlock(doorAlongX(b), k == 1, open));
        if (withSound) sound_->playAt(open ? Sfx::DoorOpen : Sfx::DoorClose, Vec3(x + 0.5f, lowerY + 1.0f, z + 0.5f), camPos_, cam_.right(), 0.9f);
    }

    bool tryEat() {
        Stack& h = held();
        if (h.empty()) return false;
        const ItemInfo& ii = itemInfo(h.id);
        if (ii.food <= 0 || hunger_ >= MaxHunger) return false;
        hunger_ = std::min(MaxHunger, hunger_ + static_cast<float>(ii.food));
        if (h.id == I::Skewer) warmth_ = std::min(100.0f, warmth_ + 12.0f); // hot food warms you up
        if (--h.count <= 0) h.clear();
        sound_->play(Sfx::Eat, 0.8f);
        action_ = 1.0f;
        return true;
    }

    void useHeldOrTarget(bool fresh) {
        // Doors and stations respond to a click whatever you're holding.
        if (target_.hit && fresh) {
            if (isDoor(target_.block)) {
                toggleDoor(target_.x, target_.y, target_.z);
                action_ = 1.0f;
                return;
            }
            if (target_.block == B::Tinker || target_.block == B::Hearth) {
                setScreen(Screen::Inventory);
                return;
            }
        }
        Stack& h = held();
        if (h.empty()) return;
        const ItemInfo& ii = itemInfo(h.id);
        if (ii.food > 0 && survival()) {
            if (fresh && !tryEat()) flash("NOT HUNGRY");
            return;
        }
        if (h.id == I::Cloak) {
            if (!fresh) return;
            std::swap(h, inventory_.worn);
            flash(inventory_.worn.empty() ? "CLOAK OFF" : "WEARING THE FLEECE CLOAK");
            sound_->play(Sfx::Pickup, 0.6f);
            return;
        }
        if (!target_.hit) return;
        bool placed = false;
        if (h.id == I::Door) placed = placeDoor(target_);
        else if (placesBlock(h.id) != B::Air) placed = placeBlock(target_, placesBlock(h.id));
        if (placed) {
            action_ = 1.0f;
            sound_->play(Sfx::Place, 0.6f);
            if (survival() && --h.count <= 0) h.clear();
        }
    }

    bool placeTarget(const RayHit& h, int& x, int& y, int& z) const {
        x = h.x + h.nx;
        y = h.y + h.ny;
        z = h.z + h.nz;
        // Clicking a plant replaces it rather than placing beside it.
        if (info(h.block).shape == Shape::Cross) {
            x = h.x;
            y = h.y;
            z = h.z;
        }
        return replaceable(world_->get(x, y, z));
    }

    bool placeBlock(const RayHit& h, BlockId b) {
        int x, y, z;
        if (!placeTarget(h, x, y, z)) return false;
        const BlockInfo& bi = info(b);
        if (bi.solid && player_.overlapsBlock(x, y, z)) return false;
        if (bi.shape == Shape::Cross && !info(world_->get(x, y - 1, z)).solid) return false;
        return world_->set(x, y, z, b);
    }

    bool placeDoor(const RayHit& h) {
        int x, y, z;
        if (!placeTarget(h, x, y, z)) return false;
        if (!replaceable(world_->get(x, y + 1, z)) || !info(world_->get(x, y - 1, z)).solid) return false;
        if (player_.overlapsBlock(x, y, z) || player_.overlapsBlock(x, y + 1, z)) return false;
        // The panel faces the elf: looking along Z puts the panel along X.
        const Vec3 f = cam_.forward();
        const bool alongX = std::fabs(f.z) >= std::fabs(f.x);
        world_->set(x, y, z, doorBlock(alongX, false, false));
        world_->set(x, y + 1, z, doorBlock(alongX, true, false));
        return true;
    }

    // =========================================================================================
    // Items in the world
    // =========================================================================================
    const std::shared_ptr<Mesh>& itemMesh(ItemId id) {
        auto it = itemMeshes_.find(id);
        if (it == itemMeshes_.end()) it = itemMeshes_.emplace(id, makeItemMesh(id)).first;
        return it->second;
    }

    void spawnPickup(const Stack& s, const Vec3& at, const Vec3& vel, float delay = 0.4f) {
        if (s.empty()) return;
        if (pickups_.size() > 240) { // keep things tidy: the oldest goes
            reg_.destroy(pickups_.front().e);
            pickups_.erase(pickups_.begin());
        }
        Pickup p;
        p.stack = s;
        p.pos = at;
        p.vel = vel + Vec3((random01() - 0.5f) * 2.0f, 2.5f + random01(), (random01() - 0.5f) * 2.0f);
        p.delay = delay;
        p.spin = random01() * 6.28f;
        p.e = reg_.create();
        reg_.add<Transform>(p.e).position = at;
        MeshRenderer& mr = reg_.add<MeshRenderer>(p.e);
        mr.mesh = itemMesh(s.id);
        mr.material.texture = atlas_;
        mr.material.albedo = Vec3(1.0f);
        mr.material.specular = 0.1f;
        mr.material.emissive = Vec3(0.06f);
        mr.castsShadow = true;
        pickups_.push_back(p);
    }

    void dropFromSlot(Stack& s, int count) {
        if (s.empty()) return;
        Stack out = s;
        out.count = std::min(count, s.count);
        if (survival()) {
            s.count -= out.count;
            if (s.count <= 0) s.clear();
        }
        const Vec3 f = cam_.forward();
        spawnPickup(out, eye() - Vec3(0, 0.3f, 0) + f * 0.6f, f * 5.0f, 1.5f);
    }

    void updatePickups(float dt) {
        const Vec3 centre = player_.pos + Vec3(0, 0.9f, 0);
        bool chime = false;
        auto cell = [](float v) { return static_cast<int>(std::floor(v)); };
        for (std::size_t i = 0; i < pickups_.size();) {
            Pickup& p = pickups_[i];
            p.age += dt;
            p.delay -= dt;
            p.spin += dt * 1.6f;
            const Vec3 to = centre - p.pos;
            const float d = length(to);
            bool gone = p.age > 300.0f || p.pos.y < -5.0f;
            if (!gone && p.delay <= 0 && screen_ != Screen::Dead && d < 2.4f) {
                p.pos += to * std::min(1.0f, dt * 9.0f); // drawn to the elf
                p.vel = Vec3();
                if (d < 0.9f) {
                    const int left = inventory_.add(p.stack.id, p.stack.count, p.stack.wear);
                    if (left < p.stack.count) chime = true;
                    p.stack.count = left;
                    if (left == 0) gone = true;
                    else p.delay = 2.0f; // the pack is full
                }
            } else if (!gone) {
                p.vel.y -= 18.0f * dt;
                Vec3 next = p.pos + p.vel * dt;
                if (world_->solidAt(cell(next.x), cell(p.pos.y), cell(next.z))) { // bumped into a wall
                    next.x = p.pos.x;
                    next.z = p.pos.z;
                    p.vel.x = p.vel.z = 0;
                }
                const int gy = cell(next.y - 0.15f);
                if (p.vel.y <= 0 && world_->solidAt(cell(next.x), gy, cell(next.z))) {
                    next.y = gy + 1.15f;
                    p.vel = Vec3(p.vel.x * 0.5f, 0, p.vel.z * 0.5f);
                }
                if (isLiquid(world_->get(cell(next.x), cell(next.y), cell(next.z)))) p.vel.y = std::min(p.vel.y + 30.0f * dt, 1.0f);
                p.pos = next;
            }
            if (gone) {
                reg_.destroy(p.e);
                pickups_.erase(pickups_.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            Transform& t = reg_.get<Transform>(p.e);
            const bool block = itemInfo(p.stack.id).isBlock;
            t.position = p.pos + Vec3(0, 0.08f * std::sin(p.age * 2.5f) + (block ? 0.0f : 0.05f), 0);
            t.rotation = Quat::fromAxisAngle({0, 1, 0}, p.spin);
            t.scale = Vec3(block ? 0.26f : 0.42f);
            ++i;
        }
        if (chime) sound_->play(Sfx::Pickup, 0.45f, 0.15f);
    }

    void returnCarried() {
        if (carried_.empty()) return;
        if (!survival()) { // creative: whatever was in hand just goes back to the palette
            carried_.clear();
            return;
        }
        const int left = inventory_.add(carried_.id, carried_.count, carried_.wear);
        if (left > 0) {
            Stack rest = carried_;
            rest.count = left;
            dropFromSlot(rest, left);
        }
        carried_.clear();
    }

    // =========================================================================================
    // Crafting
    // =========================================================================================
    void refreshStations() {
        if (!world_) return;
        stations_[0] = world_->blockNear(player_.pos + Vec3(0, 1, 0), 4, B::Tinker);
        stations_[1] = world_->blockNear(player_.pos + Vec3(0, 1, 0), 4, B::Hearth);
    }
    bool stationReady(Station s) const {
        return s == Station::Hand || (s == Station::Tinker && stations_[0]) || (s == Station::Hearth && stations_[1]);
    }
    bool canCraft(const Recipe& r) const {
        if (!stationReady(r.station)) return false;
        for (const Ingredient& in : r.inputs)
            if (inventory_.count(in.id) < in.count) return false;
        return true;
    }
    bool craft(const Recipe& r) {
        if (!canCraft(r)) return false;
        for (const Ingredient& in : r.inputs) inventory_.remove(in.id, in.count);
        const int left = inventory_.add(r.output, r.count);
        if (left > 0) spawnPickup({r.output, left, 0}, eye(), cam_.forward() * 2.0f, 1.0f);
        sound_->play(Sfx::Craft, 0.7f, 0.05f);
        return true;
    }

    // =========================================================================================
    // Survival: health, hunger, warmth, breath
    // =========================================================================================
    void damage(float amount, const char* cause) {
        if (!survival() || screen_ == Screen::Dead || amount <= 0) return;
        health_ -= amount;
        hurtFlash_ = 0.45f;
        excitement_ = std::min(1.0f, excitement_ + 0.5f);
        sound_->play(Sfx::Hurt, 0.8f);
        if (health_ <= 0) die(cause);
    }

    void die(const char* cause) {
        health_ = 0;
        deathCause_ = cause;
        sound_->play(Sfx::Faint, 0.9f, 0.0f);
        // Everything carried tumbles out where the elf fainted.
        for (Stack& s : inventory_.slots)
            if (!s.empty()) {
                spawnPickup(s, player_.pos + Vec3(0, 1.0f, 0), Vec3(), 2.0f);
                s.clear();
            }
        if (!inventory_.worn.empty()) {
            spawnPickup(inventory_.worn, player_.pos + Vec3(0, 1.0f, 0), Vec3(), 2.0f);
            inventory_.worn.clear();
        }
        returnCarried();
        setScreen(Screen::Dead);
    }

    // How warm the surroundings are: negative is cold, positive is hot.
    float ambientWarmth() const {
        const int x = static_cast<int>(std::floor(player_.pos.x)), z = static_cast<int>(std::floor(player_.pos.z));
        float a = 0;
        switch (world_->biomeAt(x, z)) {
        case Biome::Meadow: a = 6; break;
        case Biome::Forest: a = 3; break;
        case Biome::Glade: a = 4; break;
        case Biome::Shore: a = 2; break;
        case Biome::Dunes: a = 12; break;
        case Biome::Peaks: a = -14; break;
        }
        a -= std::max(0.0f, player_.pos.y - 80.0f) * 0.25f; // thin cold air up high
        const float sunUp = std::sin((timeOfDay_ - 0.25f) * 2.0f * PI);
        a += sunUp > 0 ? sunUp * 4.0f : sunUp * 14.0f;             // nights are cold, deserts most of all
        if (player_.inWater) a -= 12.0f;
        if (player_.pos.y < 30.0f) a = a * 0.5f + 2.0f;            // caves keep an even temperature
        if (nearHearth_) a += 26.0f;
        else if (nearLantern_) a += 7.0f;
        if (!inventory_.worn.empty()) a += 15.0f;
        return a;
    }

    void updateSurvival(float dt, float ambient) {
        if (!survival() || screen_ == Screen::Dead) return;
        // Body warmth drifts towards what the surroundings allow.
        const float target = clampf(55.0f + ambient * 2.5f, 0.0f, 100.0f);
        warmth_ += (target - warmth_) * std::min(1.0f, dt * 0.05f);
        // Hunger: a slow steady burn, more when cold, paid for by "exhaustion".
        exhaustion_ += dt * (0.02f + (warmth_ < 30 ? 0.03f : 0.0f));
        while (exhaustion_ >= 1.0f) {
            exhaustion_ -= 1.0f;
            hunger_ = std::max(0.0f, hunger_ - 1.0f);
        }
        // Healing when well fed; starving, freezing, overheating and drowning hurt.
        regenTimer_ += dt;
        if (regenTimer_ >= 2.5f) {
            regenTimer_ = 0;
            if (hunger_ >= 14 && health_ < MaxHealth && warmth_ >= 20 && warmth_ <= 92) {
                health_ = std::min(MaxHealth, health_ + 1);
                exhaustion_ += 0.6f;
            }
        }
        harmTimer_ += dt;
        if (harmTimer_ >= 3.0f) {
            harmTimer_ = 0;
            if (hunger_ <= 0) damage(1, "STARVED");
            else if (warmth_ < 12) damage(1, "FROZE");
            else if (warmth_ > 95) damage(1, "OVERHEATED");
        }
        if (player_.headInWater) {
            breath_ -= dt;
            if (breath_ <= 0) {
                breath_ = 0;
                drownTimer_ += dt;
                if (drownTimer_ >= 1.0f) {
                    drownTimer_ = 0;
                    damage(2, "RAN OUT OF AIR");
                }
            }
        } else {
            breath_ = std::min(MaxBreath, breath_ + dt * 4.0f);
            drownTimer_ = 0;
        }
    }

    // =========================================================================================
    // World updates
    // =========================================================================================
    void spawnBurst(const Vec3& at, BlockId b) { spawnBurstColor(at, tileColor(atlasPixels_, info(b).tileSide), info(b).glow); }

    void spawnBurstColor(const Vec3& at, const Vec3& color, float glow) {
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
            mr.material.emissive = color * glow;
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
        if (player_.headInWater && !thirdPerson_ && screen_ != Screen::Title) {
            zenith = horizon = Vec3(0.05f, 0.22f, 0.36f) * (0.3f + 0.7f * day);
            renderer_.fogDensity = 0.07f;
        }
        renderer_.skyZenith = zenith;
        renderer_.skyHorizon = horizon;
    }

    bool isNight() const { return timeOfDay_ < 0.22f || timeOfDay_ > 0.78f; }

    // Picks the music mood and the background ambience from where the elf is and what is going on.
    void updateAudioScene(float dt) {
        const Vec3 at = screen_ == Screen::Title ? camPos_ : player_.pos;
        const int x = static_cast<int>(std::floor(at.x)), z = static_cast<int>(std::floor(at.z));
        const Biome biome = world_->biomeAt(x, z);
        const bool underground = at.y < static_cast<float>(world_->terrainHeight(x, z)) - 5.0f;
        const float sunUp = std::sin((timeOfDay_ - 0.25f) * 2.0f * PI);
        const float day = clampf(sunUp * 3.0f + 0.3f, 0.0f, 1.0f);
        const float dawn = std::max(0.0f, 1.0f - std::fabs(sunUp - 0.25f) * 3.0f); // birds sing most in the early morning

        Mood mood = Mood::Meadow;
        if (screen_ == Screen::Title) mood = Mood::Title;
        else if (underground) mood = Mood::Caves;
        else if (isNight()) mood = Mood::Night;
        else switch (biome) {
            case Biome::Forest: mood = Mood::Whisperwood; break;
            case Biome::Glade: mood = Mood::ShroomGlade; break;
            case Biome::Dunes: mood = Mood::Dunes; break;
            case Biome::Peaks: mood = Mood::Frostpeaks; break;
            default: mood = Mood::Meadow; break;
            }

        // Intensity: getting hurt, fighting and low health make the music busier for a while.
        excitement_ = std::max(0.0f, excitement_ - dt * 0.04f);
        float intensity = excitement_;
        if (survival() && health_ < MaxHealth * 0.3f) intensity = std::max(intensity, 0.6f);

        AmbienceLevels a;
        if (underground) {
            a.drips = 0.8f;
            a.wind = 0.05f;
        } else {
            float windBase = 0.2f;
            float birds = 0.0f, leaves = 0.1f, insects = 0.0f;
            switch (biome) {
            case Biome::Meadow: birds = 0.6f; leaves = 0.15f; insects = 0.8f; break;
            case Biome::Forest: birds = 0.9f; leaves = 0.55f; insects = 0.7f; windBase = 0.15f; break;
            case Biome::Glade: birds = 0.45f; leaves = 0.35f; insects = 0.9f; break;
            case Biome::Shore: birds = 0.35f; insects = 0.5f; windBase = 0.35f; break;
            case Biome::Dunes: birds = 0.05f; leaves = 0.0f; insects = 0.3f; windBase = 0.5f; break;
            case Biome::Peaks: birds = 0.1f; leaves = 0.0f; insects = 0.0f; windBase = 0.75f; break;
            }
            a.wind = clampf(windBase + std::max(0.0f, at.y - 85.0f) * 0.02f, 0.0f, 1.0f);
            a.birds = birds * day * (0.6f + 0.6f * dawn);
            a.insects = insects * (1.0f - day);
            a.leaves = leaves;
            a.water = nearWater_ || player_.inWater ? 0.6f : 0.0f;
        }
        sound_->update(dt, mood, intensity, a);
    }

    void updateCamera(float dt) {
        if (screen_ == Screen::Title) { // a slow look around the world behind the menu
            cam_.yaw += dt * 0.04f;
            cam_.pitch = -0.08f;
            camPos_ = player_.pos + Vec3(0, 3.5f, 0);
            cam_.position = camPos_;
            return;
        }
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
        fluidTimer_ += dt;
        if (fluidTimer_ >= 0.25f) {
            fluidTimer_ = 0;
            world_->tickFluids(600);
        }
        updateSky(dt);
        updateCamera(dt);
        updateParticles(dt);
        updatePickups(dt);
        const bool paused = screen_ == Screen::Paused || screen_ == Screen::Settings;
        if (!paused) animals_->update(*world_, player_.pos, dt, *sound_, camPos_, cam_.right());
        updateAudioScene(dt);
        messageTimer_ -= dt;
        nameTimer_ -= dt;
        helpTimer_ -= dt;
        animTime_ += dt;
        hurtFlash_ = std::max(0.0f, hurtFlash_ - dt);

        // Warmth sources nearby (checked twice a second).
        stationTimer_ -= dt;
        if (stationTimer_ <= 0) {
            stationTimer_ = 0.5f;
            nearHearth_ = world_->blockNear(player_.pos + Vec3(0, 1, 0), 5, B::Hearth);
            nearWater_ = world_->blockNear(player_.pos + Vec3(0, 1, 0), 6, B::Water);
            nearLantern_ = !world_->lanternsNear(player_.pos + Vec3(0, 1, 0), 4.5f, 1).empty();
            if (screen_ == Screen::Inventory) refreshStations();
        }
        if (screen_ == Screen::Playing || screen_ == Screen::Inventory) updateSurvival(dt, ambientWarmth());

        // Elf pose and visibility.
        action_ = std::max(0.0f, action_ - dt * 5.0f);
        const float speed = std::sqrt(player_.vel.x * player_.vel.x + player_.vel.z * player_.vel.z);
        elf_.pose(reg_, player_.pos, cam_.yaw, player_.walkPhase, std::min(speed / 4.4f, 1.0f),
                  std::sin(action_ * PI) * (action_ > 0 ? 1.0f : 0.0f), !player_.onGround && !player_.flying && !player_.inWater);
        elf_.setVisible(reg_, thirdPerson_ && screen_ != Screen::Title);
        elf_.setTint(reg_, Vec3(0.8f, 0.05f, 0.02f) * (hurtFlash_ * 1.5f));

        // Target outline: brightens as the block gets mined.
        MeshRenderer& omr = reg_.get<MeshRenderer>(outline_);
        omr.visible = target_.hit && screen_ == Screen::Playing;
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
        const bool showWisp = wispOn_ && screen_ != Screen::Title;
        reg_.get<MeshRenderer>(wisp_).visible = showWisp;
        reg_.get<PointLight>(wisp_).intensity = showWisp ? 5.0f : 0.0f;

        // The nearest lanterns and hearths light their surroundings.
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

    // =========================================================================================
    // Drawing: HUD, inventory, menus
    // =========================================================================================
    struct Ui {
        std::vector<OverlayQuad> q;
        Vec2 mouse;
        bool click = false, rclick = false, shift = false;
        float s = 2; // font pixel size
        void rect(float x, float y, float w, float h, const Vec3& c, float a = 1.0f) {
            OverlayQuad o;
            o.x = x;
            o.y = y;
            o.w = w;
            o.h = h;
            o.color = c;
            o.alpha = a;
            q.push_back(o);
        }
        bool over(float x, float y, float w, float h) const { return mouse.x >= x && mouse.x < x + w && mouse.y >= y && mouse.y < y + h; }
        void text(const std::string& t, float x, float y, float scale, const Vec3& c, float a = 1.0f) { drawText(q, t, x, y, scale, c, a); }
        void textCentered(const std::string& t, float cx, float y, float scale, const Vec3& c, float a = 1.0f) {
            drawText(q, t, cx - textWidth(t, scale) * 0.5f, y, scale, c, a);
        }
    };

    void icon(Ui& ui, ItemId id, float x, float y, float size, float alpha = 1.0f) {
        if (id == I::None) return;
        OverlayQuad o;
        o.x = x;
        o.y = y;
        o.w = o.h = size;
        o.texture = atlas_.get();
        o.alpha = alpha;
        tileUV(itemInfo(id).icon, o.uv0, o.uv1);
        ui.q.push_back(o);
    }

    // One inventory slot: frame, item, count and wear bar.
    void slotBox(Ui& ui, const Stack& st, float x, float y, float size, bool highlight, float alpha = 1.0f) {
        ui.rect(x, y, size, size, highlight ? Vec3(0.98f, 0.85f, 0.45f) : Vec3(0.25f, 0.3f, 0.25f), (highlight ? 1.0f : 0.85f) * alpha);
        const float pad = std::round(size * 0.07f);
        ui.rect(x + pad, y + pad, size - pad * 2, size - pad * 2, Vec3(0.13f, 0.16f, 0.13f), alpha);
        if (st.empty()) return;
        const float ipad = std::round(size * 0.16f);
        icon(ui, st.id, x + ipad, y + ipad, size - ipad * 2, alpha);
        const float ts = std::max(1.0f, std::round(size / 18.0f));
        if (st.count > 1 && survival()) {
            const std::string n = std::to_string(st.count);
            ui.text(n, x + size - pad - textWidth(n, ts) - ts, y + size - pad - ts * 6, ts, Vec3(1.0f), alpha);
        }
        const ItemInfo& ii = itemInfo(st.id);
        if (ii.durability > 0 && st.wear > 0) {
            const float frac = 1.0f - static_cast<float>(st.wear) / ii.durability;
            ui.rect(x + ipad, y + size - ipad * 0.9f, size - ipad * 2, ts, Vec3(0.1f), alpha);
            ui.rect(x + ipad, y + size - ipad * 0.9f, (size - ipad * 2) * frac, ts, mix3(Vec3(0.9f, 0.2f, 0.1f), Vec3(0.3f, 0.9f, 0.3f), frac), alpha);
        }
    }

    bool button(Ui& ui, const std::string& label, float cx, float y, float w, float h, bool enabled = true) {
        const float x = cx - w * 0.5f;
        const bool hot = enabled && ui.over(x, y, w, h);
        ui.rect(x, y, w, h, hot ? Vec3(0.98f, 0.85f, 0.45f) : Vec3(0.3f, 0.36f, 0.3f), 0.95f);
        ui.rect(x + ui.s * 0.6f, y + ui.s * 0.6f, w - ui.s * 1.2f, h - ui.s * 1.2f, hot ? Vec3(0.34f, 0.3f, 0.16f) : Vec3(0.12f, 0.15f, 0.12f), 0.95f);
        const float ts = ui.s * 1.3f;
        ui.textCentered(label, cx, y + (h - ts * 5) * 0.5f, ts, enabled ? Vec3(1.0f, 0.96f, 0.85f) : Vec3(0.5f));
        if (hot && ui.click) {
            sound_->play(Sfx::Click, 0.6f, 0.0f);
            return true;
        }
        return false;
    }

    void draw() {
        const int w = window_.width(), h = window_.height();
        renderer_.render(reg_, cam_, w, h);

        Ui ui;
        ui.s = std::max(2.0f, std::round(h / 300.0f));
        Input& in = window_.input();
        ui.mouse = window_.cursorPos();
        ui.click = in.mousePressed(Mouse::Left);
        ui.rclick = in.mousePressed(Mouse::Right);
        ui.shift = in.keyDown(Key::LeftShift);
        if (!opt_.screenshot.empty()) ui.mouse = Vec2(-1000, -1000);

        if (screen_ != Screen::Title) drawHud(ui, w, h);
        switch (screen_) {
        case Screen::Title: drawTitle(ui, w, h); break;
        case Screen::Paused: drawPause(ui, w, h); break;
        case Screen::Inventory: drawInventory(ui, w, h); break;
        case Screen::Settings: drawSettings(ui, w, h); break;
        case Screen::Dead: drawDead(ui, w, h); break;
        case Screen::Playing:
            if (!window_.cursorCaptured() && opt_.screenshot.empty()) {
                const std::string m = "CLICK TO PLAY";
                ui.textCentered(m, w * 0.5f, h * 0.6f, ui.s * 2, Vec3(1.0f));
            }
            break;
        }
        renderer_.crosshair = screen_ == Screen::Playing;
        renderer_.drawOverlay(ui.q, w, h);
    }

    void drawHud(Ui& ui, int w, int h) {
        const float s = ui.s;
        if (player_.headInWater && !thirdPerson_) ui.rect(0, 0, static_cast<float>(w), static_cast<float>(h), Vec3(0.1f, 0.35f, 0.6f), 0.35f);
        if (hurtFlash_ > 0) ui.rect(0, 0, static_cast<float>(w), static_cast<float>(h), Vec3(0.8f, 0.05f, 0.02f), hurtFlash_ * 0.6f);
        if (survival() && warmth_ < 22) // frost creeping in at the edges
            for (int i = 0; i < 6; ++i) {
                const float t = (22 - warmth_) / 22.0f * (1.0f - i / 6.0f) * 0.12f, b = h * 0.02f * (i + 1);
                ui.rect(0, 0, static_cast<float>(w), b, Vec3(0.75f, 0.88f, 1.0f), t);
                ui.rect(0, h - b, static_cast<float>(w), b, Vec3(0.75f, 0.88f, 1.0f), t);
            }

        // Title and status, top-left.
        float y = s * 3;
        ui.text("ELFSTEAD", s * 3, y, s * 1.5f, Vec3(0.6f, 0.95f, 0.5f));
        ui.text(survival() ? "SURVIVAL" : "CREATIVE", s * 3 + textWidth("ELFSTEAD", s * 1.5f) + s * 4, y + s * 1.5f, s, Vec3(0.75f, 0.8f, 0.7f));
        y += s * 10;
        const int bx = static_cast<int>(std::floor(player_.pos.x)), bz = static_cast<int>(std::floor(player_.pos.z));
        ui.text(std::string(biomeName(world_->biomeAt(bx, bz))) + "  " + fmtTime(timeOfDay_), s * 3, y, s, Vec3(0.95f, 0.9f, 0.75f));
        y += s * 7;
        if (survival()) {
            // Warmth gauge: blue (freezing) .. green (comfortable) .. red (overheating).
            const char* word = warmth_ < 12 ? "FREEZING" : warmth_ < 30 ? "CHILLY" : warmth_ < 75 ? "COMFY" : warmth_ < 90 ? "WARM" : "TOO HOT";
            ui.text("WARMTH", s * 3, y, s, Vec3(0.85f));
            const float gx = s * 3 + textWidth("WARMTH ", s), gw = s * 40;
            for (int i = 0; i < 20; ++i) {
                const float t = i / 19.0f;
                const Vec3 c = t < 0.5f ? mix3(Vec3(0.3f, 0.55f, 1.0f), Vec3(0.4f, 0.85f, 0.4f), t * 2) : mix3(Vec3(0.4f, 0.85f, 0.4f), Vec3(1.0f, 0.35f, 0.2f), t * 2 - 1);
                ui.rect(gx + i * gw / 20, y + s, gw / 20 - 1, s * 3, c, 0.75f);
            }
            ui.rect(gx + gw * warmth_ / 100.0f - s * 0.5f, y - s * 0.5f, s, s * 6, Vec3(1.0f));
            ui.text(word, gx + gw + s * 3, y, s, warmth_ < 30 ? Vec3(0.6f, 0.8f, 1.0f) : warmth_ > 90 ? Vec3(1.0f, 0.55f, 0.4f) : Vec3(0.75f, 0.95f, 0.7f));
            y += s * 7;
            if (!inventory_.worn.empty()) {
                ui.text("WEARING FLEECE CLOAK", s * 3, y, s, Vec3(0.85f, 0.8f, 0.65f));
                y += s * 7;
            }
        }
        if (showDebug_ || settings_.showFps) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "FPS %d", fpsShown_);
            ui.text(buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
        }
        if (showDebug_) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "XYZ %d %d %d", bx, static_cast<int>(std::floor(player_.pos.y)), bz);
            ui.text(buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
            std::snprintf(buf, sizeof buf, "CHUNKS %zu  DRAWS %d  ANIMALS %zu", world_->loadedChunks(), renderer_.drawCalls(), animals_->count());
            ui.text(buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
            std::snprintf(buf, sizeof buf, "SEED %u  EDITS %zu", world_->seed(), world_->editCount());
            ui.text(buf, s * 3, y, s, Vec3(0.85f));
            y += s * 7;
            if (!sound_->nowPlaying().empty()) ui.text("MUSIC: " + sound_->nowPlaying(), s * 3, y, s, Vec3(0.85f));
        }

        // Hotbar.
        const float slot = std::round(h / 15.0f), gap = std::round(slot * 0.12f);
        const float barW = slot * 9 + gap * 8;
        const float x0 = (w - barW) * 0.5f, y0 = h - slot - gap * 2;
        ui.rect(x0 - gap, y0 - gap, barW + gap * 2, slot + gap * 2, Vec3(0.08f, 0.1f, 0.08f), 0.55f);
        for (int i = 0; i < 9; ++i) {
            const float sx = x0 + i * (slot + gap);
            const bool sel = i == selected_;
            const float grow = sel ? gap * 0.6f : 0;
            slotBox(ui, inventory_.slots[i], sx - grow, y0 - grow, slot + grow * 2, sel);
            ui.text(std::to_string(i + 1), sx + s * 1.5f, y0 + s * 1.5f, std::max(1.0f, s * 0.6f), Vec3(0.9f), 0.8f);
        }
        float above = y0 - gap * 2;
        if (survival()) {
            // Health (red) on the left, hunger (amber) on the right, breath (blue) when under water.
            const float pip = std::round(slot * 0.3f), pg = std::round(pip * 0.25f);
            const float py = above - pip;
            for (int i = 0; i < 10; ++i) {
                const float hx = x0 + i * (pip + pg);
                const float fill = clampf(health_ - i * 2, 0, 2) / 2.0f;
                ui.rect(hx, py, pip, pip, Vec3(0.15f, 0.05f, 0.05f), 0.8f);
                if (fill > 0) ui.rect(hx + 1, py + 1, (pip - 2) * fill, pip - 2, health_ <= 6 && std::fmod(animTime_, 0.6f) < 0.3f ? Vec3(1.0f, 0.6f, 0.6f) : Vec3(0.9f, 0.18f, 0.2f));
                const float ux = x0 + barW - (i + 1) * (pip + pg) + pg;
                const float ufill = clampf(hunger_ - i * 2, 0, 2) / 2.0f;
                ui.rect(ux, py, pip, pip, Vec3(0.15f, 0.1f, 0.04f), 0.8f);
                if (ufill > 0) ui.rect(ux + 1 + (pip - 2) * (1 - ufill), py + 1, (pip - 2) * ufill, pip - 2, Vec3(0.95f, 0.62f, 0.2f));
                if (player_.headInWater || breath_ < MaxBreath) {
                    const float bfill = clampf(breath_ - i, 0, 1);
                    if (bfill > 0) ui.rect(ux + pip * 0.15f, py - pip - pg + pip * 0.15f, pip * 0.7f, pip * 0.7f, Vec3(0.55f, 0.8f, 1.0f), bfill);
                }
            }
            ui.text("HEALTH", x0, py - s * 6.5f, s, Vec3(0.95f, 0.75f, 0.75f), 0.85f);
            ui.text("FOOD", x0 + barW - textWidth("FOOD", s), py - s * 6.5f, s, Vec3(0.95f, 0.85f, 0.65f), 0.85f);
            above = py - s * 8 - (player_.headInWater ? pip : 0);
        }
        if (nameTimer_ > 0 && !held().empty()) {
            const std::string name = upper(itemInfo(held().id).name);
            ui.textCentered(name, w * 0.5f, above - s * 8, s * 1.2f, Vec3(1.0f, 0.95f, 0.8f), std::min(1.0f, nameTimer_ * 2));
        }
        if (messageTimer_ > 0) ui.textCentered(message_, w * 0.5f, h * 0.25f, s * 1.5f, Vec3(1.0f, 0.9f, 0.6f), std::min(1.0f, messageTimer_ * 2));
        if (screen_ == Screen::Playing && (mineProgress_ > 0) && target_.hit) {
            const float bw = s * 30;
            ui.rect(w * 0.5f - bw * 0.5f, h * 0.5f + s * 8, bw, s * 2, Vec3(0.1f), 0.6f);
            ui.rect(w * 0.5f - bw * 0.5f, h * 0.5f + s * 8, bw * std::min(1.0f, mineProgress_), s * 2, Vec3(1.0f, 0.85f, 0.4f), 0.9f);
        }

        if ((showHelp_ || helpTimer_ > 0) && screen_ == Screen::Playing) {
            static const char* lines[] = {
                "WASD MOVE   SPACE JUMP / SWIM   SHIFT SPRINT",
                "LEFT HOLD MINE / HIT   RIGHT PLACE / USE / EAT",
                "E INVENTORY AND CRAFTING   Q DROP   1-9 SLOT",
                "RIGHT CLICK DOORS TO OPEN, TABLES TO CRAFT",
                "V CAMERA   L WISP   F FLY (CREATIVE)   F5 SAVE",
                "F1 HELP   F3 INFO   ESC PAUSE AND SETTINGS",
            };
            const float alpha = showHelp_ ? 1.0f : std::min(1.0f, helpTimer_);
            float ly = h * 0.1f;
            const float pw = textWidth(lines[1], s) + s * 8, px = (w - pw) * 0.5f;
            ui.rect(px, ly - s * 4, pw, s * 7 * 6 + s * 6, Vec3(0.05f, 0.07f, 0.05f), 0.55f * alpha);
            for (const char* l : lines) {
                ui.text(l, px + s * 4, ly, s, Vec3(0.95f, 0.92f, 0.8f), alpha);
                ly += s * 7;
            }
        }
    }

    void dimBackground(Ui& ui, int w, int h, float a = 0.55f) { ui.rect(0, 0, static_cast<float>(w), static_cast<float>(h), Vec3(0.02f, 0.03f, 0.02f), a); }

    void drawTitle(Ui& ui, int w, int h) {
        dimBackground(ui, w, h, 0.35f);
        const float s = ui.s;
        ui.textCentered("ELFSTEAD", w * 0.5f, h * 0.16f, s * 7, Vec3(0.6f, 0.95f, 0.5f));
        ui.textCentered("A SMALL ELF IN A BIG WORLD OF BLOCKS", w * 0.5f, h * 0.16f + s * 40, s * 1.5f, Vec3(0.95f, 0.88f, 0.65f));
        const float bw = s * 110, bh = s * 13, gap = s * 4;
        float y = h * 0.42f;
        const bool canContinue = !worldIsPreview_ && !savePath_.empty();
        if (canContinue) {
            const std::string label = std::string("CONTINUE (") + (survival() ? "SURVIVAL" : "CREATIVE") + ")";
            if (button(ui, label, w * 0.5f, y, bw, bh)) pending_ = Action::Continue;
            y += bh + gap;
        }
        if (button(ui, "NEW SURVIVAL WORLD", w * 0.5f, y, bw, bh)) pending_ = Action::NewSurvival;
        y += bh + gap;
        if (button(ui, "NEW CREATIVE WORLD", w * 0.5f, y, bw, bh)) pending_ = Action::NewCreative;
        y += bh + gap;
        if (button(ui, "SETTINGS", w * 0.5f, y, bw, bh)) {
            settingsReturn_ = Screen::Title;
            setScreen(Screen::Settings);
        }
        y += bh + gap;
        if (button(ui, "QUIT", w * 0.5f, y, bw, bh)) pending_ = Action::Quit;
        ui.textCentered("MUSIC AND ART MADE BY CODE  -  ELF AND ANIMALS MODELLED IN BLENDER", w * 0.5f, h - s * 10, s, Vec3(0.7f, 0.75f, 0.65f));
    }

    void drawPause(Ui& ui, int w, int h) {
        dimBackground(ui, w, h);
        const float s = ui.s;
        ui.textCentered("PAUSED", w * 0.5f, h * 0.22f, s * 4, Vec3(1.0f, 0.95f, 0.8f));
        const float bw = s * 110, bh = s * 13, gap = s * 4;
        float y = h * 0.38f;
        if (button(ui, "BACK TO THE GAME", w * 0.5f, y, bw, bh)) pending_ = Action::Continue;
        y += bh + gap;
        if (button(ui, "SETTINGS", w * 0.5f, y, bw, bh)) {
            settingsReturn_ = Screen::Paused;
            setScreen(Screen::Settings);
        }
        y += bh + gap;
        if (button(ui, "SAVE AND GO TO TITLE", w * 0.5f, y, bw, bh)) pending_ = Action::ToTitle;
        y += bh + gap;
        if (button(ui, "SAVE AND QUIT", w * 0.5f, y, bw, bh)) pending_ = Action::Quit;
    }

    void drawDead(Ui& ui, int w, int h) {
        ui.rect(0, 0, static_cast<float>(w), static_cast<float>(h), Vec3(0.25f, 0.02f, 0.02f), 0.55f);
        const float s = ui.s;
        ui.textCentered("YOU FAINTED", w * 0.5f, h * 0.3f, s * 5, Vec3(1.0f, 0.85f, 0.8f));
        ui.textCentered(deathCause_, w * 0.5f, h * 0.3f + s * 32, s * 1.6f, Vec3(1.0f, 0.75f, 0.7f));
        ui.textCentered("YOUR THINGS ARE WAITING WHERE YOU FELL", w * 0.5f, h * 0.3f + s * 44, s * 1.2f, Vec3(0.95f, 0.85f, 0.8f));
        if (button(ui, "WAKE UP AT HOME", w * 0.5f, h * 0.55f, s * 110, s * 13)) pending_ = Action::Respawn;
        if (button(ui, "SAVE AND GO TO TITLE", w * 0.5f, h * 0.55f + s * 17, s * 110, s * 13)) {
            resetPlayerStatsOnly();
            player_.pos = spawn_;
            pending_ = Action::ToTitle;
        }
    }

    void drawSettings(Ui& ui, int w, int h) {
        dimBackground(ui, w, h, 0.7f);
        const float s = ui.s;
        ui.textCentered("SETTINGS", w * 0.5f, h * 0.12f, s * 4, Vec3(1.0f, 0.95f, 0.8f));
        const float rowH = s * 15, labelX = w * 0.5f - s * 120, valueX = w * 0.5f + s * 50;
        float y = h * 0.25f;
        bool changed = false;
        auto row = [&](const std::string& label, const std::string& value, int& delta) {
            ui.text(label, labelX, y + s * 3, s * 1.5f, Vec3(0.95f, 0.92f, 0.8f));
            if (button(ui, "-", valueX - s * 28, y, s * 12, s * 12)) delta = -1;
            ui.textCentered(value, valueX, y + s * 3, s * 1.5f, Vec3(1.0f, 0.85f, 0.45f));
            if (button(ui, "+", valueX + s * 28, y, s * 12, s * 12)) delta = 1;
            y += rowH;
        };
        auto pct = [](float v) { return std::to_string(static_cast<int>(std::round(v * 100))) + "%"; };
        int d = 0;
        row("MUSIC VOLUME", pct(settings_.music), d);
        if (d) settings_.music = clampf(settings_.music + d * 0.1f, 0, 1), changed = true;
        d = 0;
        row("SOUND VOLUME", pct(settings_.sfx), d);
        if (d) settings_.sfx = clampf(settings_.sfx + d * 0.1f, 0, 1), changed = true;
        d = 0;
        row("MOUSE SENSITIVITY", pct(settings_.sensitivity), d);
        if (d) settings_.sensitivity = clampf(settings_.sensitivity + d * 0.1f, 0.2f, 3.0f), changed = true;
        d = 0;
        row("VIEW DISTANCE", std::to_string(settings_.viewDistance) + " CHUNKS", d);
        if (d) settings_.viewDistance = std::clamp(settings_.viewDistance + d, 5, 16), changed = true;
        d = 0;
        row("FIELD OF VIEW", std::to_string(static_cast<int>(settings_.fov)), d);
        if (d) settings_.fov = clampf(settings_.fov + d * 5.0f, 50, 100), changed = true;
        d = 0;
        row("SHOW FPS", settings_.showFps ? "ON" : "OFF", d);
        if (d) settings_.showFps = !settings_.showFps, changed = true;
        if (settingsReturn_ != Screen::Title) {
            d = 0;
            row("GAME MODE (THIS WORLD)", survival() ? "SURVIVAL" : "CREATIVE", d);
            if (d) {
                mode_ = survival() ? GameMode::Creative : GameMode::Survival;
                if (survival()) player_.flying = false;
                else resetPlayerStatsOnly();
            }
        }
        if (changed) {
            applySettings();
            if (!opt_.fresh) settings_.save(savesDir_ / "settings.cfg");
        }
        if (button(ui, "DONE", w * 0.5f, y + s * 8, s * 80, s * 13)) setScreen(settingsReturn_);
    }

    void drawInventory(Ui& ui, int w, int h) {
        dimBackground(ui, w, h, 0.45f);
        const float s = ui.s;
        const float slot = std::round(h / 15.0f), gap = std::round(slot * 0.1f);
        const float gridW = 9 * slot + 8 * gap;
        const float rightW = survival() ? 5 * slot + 4 * gap : 9 * slot + 8 * gap;
        const float panelW = gridW + rightW + slot * 1.6f, panelH = slot * 7.6f;
        const float px = (w - panelW) * 0.5f, py = (h - panelH) * 0.45f;
        ui.rect(px, py, panelW, panelH, Vec3(0.06f, 0.08f, 0.06f), 0.92f);
        ui.rect(px, py, panelW, s * 0.8f, Vec3(0.55f, 0.85f, 0.45f), 0.9f);
        const float gx = px + slot * 0.5f, gy = py + slot * 0.9f;
        ui.text("PACK", gx, gy - s * 8, s * 1.3f, Vec3(0.9f, 0.95f, 0.8f));
        std::string tooltip;

        auto clickSlot = [&](Stack& st, bool right) {
            if (ui.shift && !right && !st.empty() && &st != &inventory_.worn) { // quick move between hotbar and pack
                const int idx = static_cast<int>(&st - inventory_.slots);
                const int from = idx < 9 ? 9 : 0, to = idx < 9 ? Inventory::Size : 9;
                for (int k = from; k < to && !st.empty(); ++k) {
                    Stack& dst = inventory_.slots[k];
                    if (dst.empty()) std::swap(dst, st);
                    else if (dst.id == st.id && itemInfo(st.id).maxStack > 1) {
                        const int put = std::min(st.count, itemInfo(st.id).maxStack - dst.count);
                        dst.count += put;
                        st.count -= put;
                        if (st.count <= 0) st.clear();
                    }
                }
                return;
            }
            if (carried_.empty()) {
                if (st.empty()) return;
                if (right && st.count > 1) {
                    carried_ = st;
                    carried_.count = (st.count + 1) / 2;
                    st.count -= carried_.count;
                } else {
                    carried_ = st;
                    st.clear();
                }
            } else if (st.empty() || st.id == carried_.id) {
                const int maxStack = itemInfo(carried_.id).maxStack;
                const int room = st.empty() ? maxStack : maxStack - st.count;
                const int put = std::min(right ? 1 : carried_.count, room);
                if (put <= 0) {
                    if (!right) std::swap(st, carried_);
                    return;
                }
                if (st.empty()) st = {carried_.id, 0, carried_.wear};
                st.count += put;
                carried_.count -= put;
                if (carried_.count <= 0) carried_.clear();
            } else {
                std::swap(st, carried_);
            }
            sound_->play(Sfx::Click, 0.4f, 0.1f);
        };

        bool overPanel = ui.over(px, py, panelW, panelH);
        // Pack rows (9..35), then the hotbar (0..8) a little apart.
        for (int i = 0; i < Inventory::Size; ++i) {
            const int row = i < 9 ? 3 : (i - 9) / 9, col = i % 9;
            const float sx = gx + col * (slot + gap), sy = gy + row * (slot + gap) + (i < 9 ? gap * 3 : 0);
            Stack& st = inventory_.slots[i];
            const bool hot = ui.over(sx, sy, slot, slot);
            slotBox(ui, st, sx, sy, slot, hot || (i == selected_ && i < 9));
            if (hot) {
                if (!st.empty()) tooltip = upper(itemInfo(st.id).name);
                if (ui.click || ui.rclick) clickSlot(st, ui.rclick);
            }
        }
        // The worn slot (cloak).
        {
            const float sx = gx, sy = gy + 4 * (slot + gap) + gap * 4;
            ui.text("WORN", sx + slot + gap, sy + (slot - s * 5) * 0.5f, s * 1.2f, Vec3(0.85f, 0.85f, 0.75f));
            const bool hot = ui.over(sx, sy, slot, slot);
            slotBox(ui, inventory_.worn, sx, sy, slot, hot);
            if (inventory_.worn.empty()) ui.text("CLOAK", sx + slot * 0.18f, sy + slot * 0.4f, std::max(1.0f, s * 0.6f), Vec3(0.5f));
            if (hot) {
                tooltip = inventory_.worn.empty() ? "A FLEECE CLOAK GOES HERE: IT KEEPS YOU WARM" : upper(itemInfo(inventory_.worn.id).name);
                if (ui.click && (carried_.empty() || carried_.id == I::Cloak)) std::swap(inventory_.worn, carried_);
            }
        }

        // Right side: crafting (survival) or the full block palette (creative).
        const float rx = gx + gridW + slot * 0.6f, ry = gy;
        if (survival()) {
            std::string stationsLine = "CRAFTING";
            ui.text(stationsLine, rx, ry - s * 8, s * 1.3f, Vec3(0.9f, 0.95f, 0.8f));
            const auto& list = recipes();
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Recipe& r = list[i];
                const int col = static_cast<int>(i % 5), row = static_cast<int>(i / 5);
                const float sx = rx + col * (slot + gap), sy = ry + row * (slot + gap);
                const bool ok = canCraft(r), hot = ui.over(sx, sy, slot, slot);
                Stack shown{r.output, r.count, 0};
                slotBox(ui, shown, sx, sy, slot, hot, ok ? 1.0f : 0.35f);
                if (!stationReady(r.station)) ui.rect(sx + slot - s * 3, sy + s, s * 2, s * 2, r.station == Station::Hearth ? Vec3(1.0f, 0.5f, 0.2f) : Vec3(0.8f, 0.6f, 0.35f));
                if (hot) {
                    std::string needs;
                    for (const Ingredient& in : r.inputs) needs += (needs.empty() ? "" : ", ") + std::to_string(in.count) + " " + upper(itemInfo(in.id).name);
                    tooltip = upper(itemInfo(r.output).name) + (r.count > 1 ? " X" + std::to_string(r.count) : "") + "  <  " + needs;
                    if (r.station != Station::Hand) tooltip += std::string("  (AT A ") + stationName(r.station) + ")";
                    if (ui.click) {
                        int times = ui.shift ? 8 : 1;
                        bool any = false;
                        while (times-- > 0 && craft(r)) any = true;
                        if (!any) flash(stationReady(r.station) ? "MISSING INGREDIENTS" : std::string("NEEDS A ") + stationName(r.station) + " NEARBY");
                    }
                }
            }
            const float ly = ry + 5 * (slot + gap) + gap;
            ui.text(stations_[0] ? "TINKER'S TABLE: NEAR" : "TINKER'S TABLE: NOT NEAR", rx, ly, s, stations_[0] ? Vec3(0.6f, 0.95f, 0.5f) : Vec3(0.6f));
            ui.text(stations_[1] ? "HEARTH: NEAR" : "HEARTH: NOT NEAR", rx, ly + s * 7, s, stations_[1] ? Vec3(1.0f, 0.7f, 0.4f) : Vec3(0.6f));
        } else {
            ui.text("ALL BLOCKS AND ITEMS", rx, ry - s * 8, s * 1.3f, Vec3(0.9f, 0.95f, 0.8f));
            const auto& pal = creativePalette();
            for (std::size_t i = 0; i < pal.size(); ++i) {
                const float sx = rx + (i % 9) * (slot + gap), sy = ry + (i / 9) * (slot + gap);
                const bool hot = ui.over(sx, sy, slot, slot);
                slotBox(ui, {pal[i], 1, 0}, sx, sy, slot, hot);
                if (hot) {
                    tooltip = upper(itemInfo(pal[i]).name);
                    if (ui.click) {
                        carried_ = {pal[i], itemInfo(pal[i]).maxStack, 0};
                        sound_->play(Sfx::Click, 0.4f, 0.1f);
                    }
                }
            }
        }
        // Clicking outside the panel while carrying something drops it into the world.
        if (!overPanel && (ui.click || ui.rclick) && !carried_.empty()) {
            dropFromSlot(carried_, ui.rclick ? 1 : carried_.count);
            if (!survival()) carried_.clear();
        }
        const std::string hint = survival() ? "CLICK: PICK UP / PUT DOWN   RIGHT: HALF   SHIFT: QUICK MOVE   CLICK OUTSIDE: DROP"
                                            : "CLICK A BLOCK ON THE RIGHT, THEN A SLOT, TO PUT IT IN YOUR BAR";
        ui.textCentered(hint, w * 0.5f, py + panelH + s * 4, s, Vec3(0.85f, 0.85f, 0.75f));
        if (!tooltip.empty()) {
            const float tw = textWidth(tooltip, s * 1.2f) + s * 6;
            const float tx = std::min(ui.mouse.x + s * 6, w - tw - s), ty = ui.mouse.y + s * 8;
            ui.rect(tx, ty, tw, s * 10, Vec3(0.03f, 0.04f, 0.03f), 0.92f);
            ui.text(tooltip, tx + s * 3, ty + s * 2.5f, s * 1.2f, Vec3(1.0f, 0.95f, 0.8f));
        }
        if (!carried_.empty()) slotBox(ui, carried_, ui.mouse.x - slot * 0.5f, ui.mouse.y - slot * 0.5f, slot, false, 0.9f);
    }

    // =========================================================================================
    Options opt_;
    Window window_;
    Renderer renderer_;
    Registry reg_;
    Camera cam_;
    Settings settings_;
    fs::path assets_, savesDir_;
    std::string savePath_;
    std::vector<unsigned char> atlasPixels_;
    std::shared_ptr<Texture> atlas_;
    std::unique_ptr<SoundBank> sound_;
    std::unique_ptr<World> world_;
    std::unique_ptr<Animals> animals_;
    std::shared_ptr<Mesh> cube_, sphere_;
    std::map<ItemId, std::shared_ptr<Mesh>> itemMeshes_;
    ElfRig elf_;
    Player player_;
    Entity outline_ = NullEntity, wisp_ = NullEntity;
    std::vector<Entity> lanternLights_ = std::vector<Entity>(6, NullEntity);
    std::vector<Particle> particles_;
    std::vector<Pickup> pickups_;
    RayHit target_;
    Vec3 camPos_, spawn_;
    Inventory inventory_;
    Stack carried_;
    GameMode mode_ = GameMode::Creative;
    Screen screen_ = Screen::Playing, settingsReturn_ = Screen::Title;
    Action pending_ = Action::None;
    bool worldIsPreview_ = false, quit_ = false;
    bool stations_[2] = {false, false};
    bool nearHearth_ = false, nearLantern_ = false, nearWater_ = false;
    float excitement_ = 0.0f;
    float health_ = MaxHealth, hunger_ = MaxHunger, warmth_ = 55, breath_ = MaxBreath, exhaustion_ = 0;
    float regenTimer_ = 0, harmTimer_ = 0, drownTimer_ = 0, hurtFlash_ = 0, stationTimer_ = 0, fluidTimer_ = 0;
    std::string deathCause_;
    int selected_ = 0;
    int mineX_ = 0, mineY_ = -1, mineZ_ = 0;
    float mineProgress_ = 0, swingTimer_ = 1, placeCooldown_ = 0, hitCooldown_ = 0, action_ = 0, stepDistance_ = 0;
    float timeOfDay_ = 0.3f, animTime_ = 0;
    float messageTimer_ = 0, nameTimer_ = 0, helpTimer_ = 14.0f;
    std::string message_;
    bool thirdPerson_ = false, wispOn_ = true, wispInit_ = false, showHelp_ = false, showDebug_ = false;
    int fpsShown_ = 0;
    int burstSeed_ = 0;
    unsigned rng_ = 4242;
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
