# Kestrel

A small 3D game engine in C++17 and OpenGL 3.3, with a playable first-person physics demo.

- **Rendering** – forward renderer, Blinn-Phong shading, a shadow-mapped sun, up to 8 point lights, hemisphere ambient, fog, procedural sky, tone mapping, 4x MSAA, textures with alpha cut-out, vertex colours and glow, see-through materials, frustum culling, 2D overlay quads for HUDs
- **Physics** – fixed-timestep rigid bodies (spheres and axis-aligned boxes), impulse solver with restitution, friction, warm starting, rolling spheres, raycasts
- **Scene** – sparse-set entity-component system, parent/child transforms, cube/sphere/plane primitives, Wavefront OBJ loader (with .mtl diffuse colours)
- **Platform** – window, keyboard and mouse input through GLFW

## Build

You need CMake 3.16+, a C++17 compiler and Git. GLFW is downloaded automatically on the first configure; everything else is in this folder.

**Windows** (Visual Studio 2019 or newer with the "Desktop development with C++" workload):

```
cmake -S . -B build
cmake --build build --config Release
build\Release\kestrel_demo.exe
```

**Linux Mint / Ubuntu**:

```
sudo apt install build-essential cmake git xorg-dev libgl1-mesa-dev
cmake -S . -B build
cmake --build build -j
./build/kestrel_demo
```

**macOS** (Xcode command line tools, plus `brew install cmake`):

```
cmake -S . -B build
cmake --build build -j
./build/kestrel_demo
```

Run the headless tests with `./build/kestrel_tests` (`build\Release\kestrel_tests.exe` on Windows).

## Demo controls

| Input | Action |
| --- | --- |
| W A S D | Move |
| Mouse | Look |
| Space | Jump |
| Shift | Sprint |
| Left click | Throw a ball |
| Right click | Force-push whatever you aim at |
| E | Drop a crate |
| R | Reset the scene |
| Esc | Release the mouse; press again to quit |

## Layout

```
engine/include/kestrel/   public headers (include "kestrel/Kestrel.h" for everything)
  Math.h        Vec3, Mat4, Quat (header-only)
  ECS.h         Registry, entities, component views (header-only)
  Components.h  Transform, Parent, MeshRenderer, Material, PointLight, Collider, RigidBody
  Physics.h     PhysicsWorld: update(), raycast(), contacts()
  Renderer.h    Renderer: sun, sky, fog, shadows, render()
  Mesh.h        Mesh: primitives and loadOBJ()
  Shader.h      GLSL program wrapper
  Texture.h     RGBA texture from pixels in memory
  Camera.h      yaw/pitch perspective camera
  Window.h      Window and Input
engine/src/               implementation
demo/main.cpp             the sandbox demo
tests/tests.cpp           math, ECS and physics tests (no GPU needed)
vendor/glad/              OpenGL function loader (generated)
```

## A minimal program

```cpp
#include "kestrel/Kestrel.h"
using namespace ke;

int main() {
    Window window(1280, 720, "Hello Kestrel");
    Renderer renderer;
    Registry reg;
    PhysicsWorld physics;
    auto cube = Mesh::cube();

    Entity ground = reg.create();
    reg.add<Transform>(ground).position = {0, -0.5f, 0};
    reg.get<Transform>(ground).scale = {20, 1, 20};
    reg.add<MeshRenderer>(ground).mesh = cube;
    reg.add<Collider>(ground, Collider::box({10, 0.5f, 10}));

    Entity crate = reg.create();
    reg.add<Transform>(crate).position = {0, 5, 0};
    reg.add<MeshRenderer>(crate).mesh = cube;
    reg.add<Collider>(crate, Collider::box(Vec3(0.5f)));
    reg.add<RigidBody>(crate).mass = 2;

    Camera cam;
    cam.position = {0, 2, 8};
    double last = window.time();
    while (!window.shouldClose()) {
        window.pollEvents();
        double now = window.time();
        physics.update(reg, static_cast<float>(now - last));
        last = now;
        renderer.render(reg, cam, window.width(), window.height());
        window.swapBuffers();
    }
}
```

## Known limits

- Box colliders are axis-aligned and never rotate, so crates slide and stack but do not tumble. Spheres roll.
- Colliders ignore the Transform's rotation and scale; set `halfExtents` / `radius` in world units.
- Collision detection tests every pair of bodies, which is fine up to a few hundred.
- Textures are created from pixels in memory; there is no image file loading.
- One shadow map follows the camera and covers about 32 m around it.
- Entity ids are recycled without a generation counter, so do not keep an `Entity` after destroying it.
- No audio, skeletal animation, built-in font, or scene files.
