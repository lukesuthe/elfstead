// Forward renderer: Blinn-Phong shading, one shadow-mapped directional light (the sun),
// up to 8 point lights, hemisphere ambient, distance fog, procedural sky, tone mapping.
#pragma once
#include "kestrel/Camera.h"
#include "kestrel/Components.h"
#include "kestrel/ECS.h"
#include "kestrel/Shader.h"

#include <vector>

namespace ke {

struct DirectionalLight {
    Vec3 direction{-0.45f, -1.0f, -0.35f}; // the direction the light travels
    Vec3 color{1.0f, 0.95f, 0.85f};
    float intensity = 2.6f;
};

// A screen-space rectangle for HUDs and menus. Coordinates are framebuffer pixels, origin top-left.
struct OverlayQuad {
    float x = 0, y = 0, w = 0, h = 0;
    Vec3 color{1, 1, 1}; // display colour (multiplies the texture if there is one)
    float alpha = 1.0f;
    const Texture* texture = nullptr; // optional
    Vec2 uv0{0, 0}, uv1{1, 1};        // texture rectangle (uv0 = top-left)
};

class Renderer {
public:
    static constexpr int MaxPointLights = 8;

    Renderer(); // needs a current OpenGL context (create the Window first)
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Scene settings; change freely between frames.
    DirectionalLight sun;
    Vec3 skyZenith{0.16f, 0.36f, 0.75f};
    Vec3 skyHorizon{0.70f, 0.82f, 0.95f};
    Vec3 groundAmbient{0.28f, 0.25f, 0.22f};
    float ambient = 0.45f;       // strength of the sky/ground fill light
    float fogDensity = 0.006f;   // 0 disables fog
    float exposure = 1.0f;
    bool shadows = true;
    float shadowRange = 32.0f;   // half-width (metres) of the area around the camera that receives shadows
    bool crosshair = false;
    bool frustumCulling = true;  // skip meshes whose bounds are outside the view (and the shadow volume)

    // Draws every entity with Transform + MeshRenderer into the default framebuffer.
    void render(Registry& reg, const Camera& camera, int width, int height);

    // Draws 2D quads on top of the frame, alpha-blended, in order. Call after render().
    void drawOverlay(const std::vector<OverlayQuad>& quads, int width, int height);

    int drawCalls() const { return drawCalls_; } // from the last render()

private:
    Shader main_, depth_, sky_, overlay_;
    unsigned int overlayVao_ = 0, overlayVbo_ = 0;
    unsigned int shadowFbo_ = 0, shadowTex_ = 0, emptyVao_ = 0;
    int shadowSize_ = 2048;
    int drawCalls_ = 0;
};

} // namespace ke
