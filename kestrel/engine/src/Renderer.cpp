#include "kestrel/Renderer.h"

#include <glad/glad.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "kestrel/Mesh.h"
#include "kestrel/Texture.h"

namespace ke {
namespace {

const char* kMainVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aColor; // rgb = vertex colour, a = glow
uniform mat4 uModel;
uniform mat4 uNormalMat;
uniform mat4 uViewProj;
uniform mat4 uLightVP;
out vec3 vWorldPos;
out vec3 vNormal;
out vec4 vLightPos;
out vec2 vUV;
out vec4 vColor;
void main() {
    vec4 world = uModel * vec4(aPos, 1.0);
    vWorldPos = world.xyz;
    vUV = aUV;
    vColor = aColor;
    vNormal = mat3(uNormalMat) * aNormal;
    vLightPos = uLightVP * world;
    gl_Position = uViewProj * world;
}
)";

const char* kMainFS = R"(#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec4 vLightPos;
in vec2 vUV;
in vec4 vColor;
out vec4 FragColor;

uniform int uUseTexture;
uniform sampler2D uTexture;
uniform float uAlphaCutoff;

uniform vec3 uCamPos;
uniform vec3 uAlbedo;
uniform vec3 uEmissive;
uniform float uSpecular;
uniform float uShininess;
uniform float uChecker;

uniform vec3 uSunDir;      // unit vector pointing towards the sun
uniform vec3 uSunColor;    // colour * intensity
uniform vec3 uSkyAmbient;
uniform vec3 uGroundAmbient;
uniform int uShadows;
uniform sampler2DShadow uShadowMap;

const int MAX_LIGHTS = 8;
uniform int uNumLights;
uniform vec3 uLightPos[MAX_LIGHTS];
uniform vec3 uLightColor[MAX_LIGHTS];
uniform float uLightRadius[MAX_LIGHTS];

uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uExposure;
uniform float uOpacity;

float shadowFactor(vec3 N, vec3 L) {
    if (uShadows == 0) return 1.0;
    vec3 p = vLightPos.xyz / vLightPos.w * 0.5 + 0.5;
    if (p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return 1.0;
    float bias = max(0.0030 * (1.0 - dot(N, L)), 0.0008);
    vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
    float lit = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            lit += texture(uShadowMap, vec3(p.xy + vec2(x, y) * texel, p.z - bias));
    return lit / 9.0;
}

vec3 shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo) {
    float ndl = max(dot(N, L), 0.0);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), uShininess) * uSpecular * (uShininess + 8.0) / 25.0;
    return (albedo + vec3(spec)) * radiance * ndl;
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);

    vec3 albedo = uAlbedo * vColor.rgb;
    if (uUseTexture != 0) {
        vec4 tex = texture(uTexture, vUV);
        if (tex.a < uAlphaCutoff) discard;
        albedo *= tex.rgb;
    }
    if (!gl_FrontFacing) N = -N; // lit correctly when a two-sided surface is seen from behind
    if (uChecker > 0.0) {
        vec3 cell = floor(vWorldPos * uChecker + 0.001);
        albedo *= mix(0.72, 1.0, mod(cell.x + cell.y + cell.z, 2.0));
    }

    // Hemisphere ambient: sky colour from above, ground bounce from below.
    vec3 color = albedo * mix(uGroundAmbient, uSkyAmbient, N.y * 0.5 + 0.5);

    // Sun.
    color += shade(N, V, uSunDir, uSunColor, albedo) * shadowFactor(N, uSunDir);

    // Point lights with a smooth falloff that reaches zero at the light's radius.
    for (int i = 0; i < uNumLights; ++i) {
        vec3 toLight = uLightPos[i] - vWorldPos;
        float d = length(toLight);
        float x = d / uLightRadius[i];
        float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
        float atten = window * window / (d * d + 1.0);
        color += shade(N, V, toLight / max(d, 1e-4), uLightColor[i] * atten, albedo);
    }

    color += uEmissive + albedo * vColor.a;

    // Exponential-squared distance fog.
    float dist = length(uCamPos - vWorldPos);
    float fog = 1.0 - exp(-pow(dist * uFogDensity, 2.0));
    color = mix(color, uFogColor, fog);

    color = vec3(1.0) - exp(-color * uExposure); // tone map
    FragColor = vec4(pow(color, vec3(1.0 / 2.2)), uOpacity); // gamma
}
)";

const char* kDepthVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUV;
uniform mat4 uModel;
uniform mat4 uLightVP;
out vec2 vUV;
void main() { vUV = aUV; gl_Position = uLightVP * uModel * vec4(aPos, 1.0); }
)";

const char* kDepthFS = R"(#version 330 core
in vec2 vUV;
uniform int uUseTexture;
uniform sampler2D uTexture;
uniform float uAlphaCutoff;
void main() {
    if (uUseTexture != 0 && texture(uTexture, vUV).a < uAlphaCutoff) discard;
}
)";

const char* kOverlayVS = R"(#version 330 core
layout(location = 0) in vec2 aPos;   // pixels, origin top-left
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aColor;
uniform vec3 uScreen; // xy = framebuffer size
out vec2 vUV;
out vec4 vColor;
void main() {
    vUV = aUV;
    vColor = aColor;
    gl_Position = vec4(aPos.x / uScreen.x * 2.0 - 1.0, 1.0 - aPos.y / uScreen.y * 2.0, 0.0, 1.0);
}
)";

const char* kOverlayFS = R"(#version 330 core
in vec2 vUV;
in vec4 vColor;
uniform int uUseTexture;
uniform sampler2D uTexture;
out vec4 FragColor;
void main() {
    vec4 c = vColor;
    if (uUseTexture != 0) {
        vec4 t = texture(uTexture, vUV);
        c *= vec4(pow(t.rgb, vec3(1.0 / 2.2)), t.a); // textures are sRGB: sample is linear, re-encode
    }
    if (c.a <= 0.003) discard;
    FragColor = c;
}
)";

struct Plane {
    Vec3 n;
    float d;
};

// The six clip planes of a view-projection matrix (Gribb/Hartmann), pointing inwards.
void frustumPlanes(const Mat4& m, Plane out[6]) {
    auto row = [&](int r) { return Vec4(m(r, 0), m(r, 1), m(r, 2), m(r, 3)); };
    const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    const Vec4 p[6] = {
        {r3.x + r0.x, r3.y + r0.y, r3.z + r0.z, r3.w + r0.w}, {r3.x - r0.x, r3.y - r0.y, r3.z - r0.z, r3.w - r0.w},
        {r3.x + r1.x, r3.y + r1.y, r3.z + r1.z, r3.w + r1.w}, {r3.x - r1.x, r3.y - r1.y, r3.z - r1.z, r3.w - r1.w},
        {r3.x + r2.x, r3.y + r2.y, r3.z + r2.z, r3.w + r2.w}, {r3.x - r2.x, r3.y - r2.y, r3.z - r2.z, r3.w - r2.w},
    };
    for (int i = 0; i < 6; ++i) out[i] = {p[i].xyz(), p[i].w};
}

bool boxVisible(const Plane planes[6], const Vec3& mn, const Vec3& mx) {
    for (int i = 0; i < 6; ++i) {
        const Vec3& n = planes[i].n;
        Vec3 pos(n.x >= 0 ? mx.x : mn.x, n.y >= 0 ? mx.y : mn.y, n.z >= 0 ? mx.z : mn.z);
        if (dot(n, pos) + planes[i].d < 0) return false;
    }
    return true;
}

// Full-screen triangle generated from gl_VertexID; no vertex buffers needed.
const char* kSkyVS = R"(#version 330 core
out vec2 vNdc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    vNdc = p;
    gl_Position = vec4(p, 1.0, 1.0);
}
)";

const char* kSkyFS = R"(#version 330 core
in vec2 vNdc;
out vec4 FragColor;
uniform mat4 uInvViewProj;
uniform vec3 uCamPos;
uniform vec3 uZenith;
uniform vec3 uHorizon;
uniform vec3 uGround;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform float uExposure;
void main() {
    vec4 world = uInvViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 dir = normalize(world.xyz / world.w - uCamPos);
    vec3 color = dir.y >= 0.0 ? mix(uHorizon, uZenith, pow(dir.y, 0.55))
                              : mix(uHorizon, uGround, pow(-dir.y, 0.4));
    float s = max(dot(dir, uSunDir), 0.0);
    color += uSunColor * (pow(s, 1500.0) * 4.0 + pow(s, 24.0) * 0.08);
    color = vec3(1.0) - exp(-color * uExposure);
    FragColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
)";

struct DrawItem {
    Mat4 model;
    const MeshRenderer* mr;
    Vec3 boundsMin, boundsMax; // world-space AABB
};

void bindMaterialTexture(Shader& sh, const Material& m) {
    if (m.texture) {
        m.texture->bind(1);
        sh.set("uUseTexture", 1);
        sh.set("uAlphaCutoff", m.alphaCutoff);
    } else {
        sh.set("uUseTexture", 0);
    }
}

} // namespace

Renderer::Renderer()
    : main_(kMainVS, kMainFS), depth_(kDepthVS, kDepthFS), sky_(kSkyVS, kSkyFS), overlay_(kOverlayVS, kOverlayFS) {
    glGenVertexArrays(1, &emptyVao_);

    // Overlay quads: one dynamic buffer of (pos.xy, uv, rgba) vertices, refilled every drawOverlay().
    glGenVertexArrays(1, &overlayVao_);
    glGenBuffers(1, &overlayVbo_);
    glBindVertexArray(overlayVao_);
    glBindBuffer(GL_ARRAY_BUFFER, overlayVbo_);
    const GLsizei stride = 8 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(4 * sizeof(float)));
    glBindVertexArray(0);

    // Shadow map: a depth texture we render the scene into from the sun's point of view.
    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadowSize_, shadowSize_, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    // Hardware depth comparison: texture() returns the lit fraction, bilinearly filtered.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

Renderer::~Renderer() {
    if (shadowFbo_) glDeleteFramebuffers(1, &shadowFbo_);
    if (shadowTex_) glDeleteTextures(1, &shadowTex_);
    if (emptyVao_) glDeleteVertexArrays(1, &emptyVao_);
    if (overlayVbo_) glDeleteBuffers(1, &overlayVbo_);
    if (overlayVao_) glDeleteVertexArrays(1, &overlayVao_);
}

void Renderer::render(Registry& reg, const Camera& camera, int width, int height) {
    drawCalls_ = 0;
    if (width <= 0 || height <= 0) return;

    // Collect everything visible, resolving the scene graph into world matrices once.
    std::vector<DrawItem> items;
    items.reserve(reg.count<MeshRenderer>());
    reg.view<MeshRenderer, Transform>([&](Entity e, MeshRenderer& mr, Transform& t) {
        if (!mr.mesh) return;
        DrawItem it;
        it.model = reg.has<Parent>(e) ? worldMatrix(reg, e) : t.matrix();
        it.mr = &mr;
        // World AABB of the mesh bounds: transform the centre, project the extents onto each axis.
        const Vec3 c = (mr.mesh->boundsMin() + mr.mesh->boundsMax()) * 0.5f;
        const Vec3 h = (mr.mesh->boundsMax() - mr.mesh->boundsMin()) * 0.5f;
        const Vec3 wc = it.model.transformPoint(c);
        Vec3 wh;
        for (int r = 0; r < 3; ++r)
            wh[r] = std::fabs(it.model(r, 0)) * h.x + std::fabs(it.model(r, 1)) * h.y + std::fabs(it.model(r, 2)) * h.z;
        it.boundsMin = wc - wh;
        it.boundsMax = wc + wh;
        items.push_back(it);
    });

    const Vec3 toSun = normalize(-sun.direction);
    const Vec3 sunRadiance = sun.color * sun.intensity;

    // ---- Pass 1: shadow map -------------------------------------------------
    Mat4 lightVP;
    if (shadows) {
        Vec3 focus = camera.position + camera.forward() * (shadowRange * 0.5f);
        Vec3 up = std::fabs(toSun.y) > 0.99f ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
        Mat4 lightView = Mat4::lookAt(focus + toSun * (shadowRange * 2.0f), focus, up);
        Mat4 lightProj = Mat4::ortho(-shadowRange, shadowRange, -shadowRange, shadowRange, 0.1f, shadowRange * 4.0f);
        lightVP = lightProj * lightView;

        glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
        glViewport(0, 0, shadowSize_, shadowSize_);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glEnable(GL_POLYGON_OFFSET_FILL); // push depths back slightly to fight shadow acne
        glPolygonOffset(1.5f, 2.0f);
        depth_.bind();
        depth_.set("uLightVP", lightVP);
        depth_.set("uTexture", 1);
        Plane lightPlanes[6];
        frustumPlanes(lightVP, lightPlanes);
        // Casters between the light volume and the sun still throw shadows into it: extend the near plane.
        lightPlanes[4].d += 1e6f;
        for (const DrawItem& it : items) {
            if (!it.mr->castsShadow) continue;
            if (frustumCulling && !boxVisible(lightPlanes, it.boundsMin, it.boundsMax)) continue;
            depth_.set("uModel", it.model);
            bindMaterialTexture(depth_, it.mr->material);
            it.mr->mesh->draw();
            ++drawCalls_;
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // ---- Pass 2: sky ----------------------------------------------------------
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClearColor(skyHorizon.x, skyHorizon.y, skyHorizon.z, 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const Mat4 viewProj = camera.projection(aspect) * camera.view();

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    sky_.bind();
    sky_.set("uInvViewProj", inverse(viewProj));
    sky_.set("uCamPos", camera.position);
    sky_.set("uZenith", skyZenith);
    sky_.set("uHorizon", skyHorizon);
    sky_.set("uGround", groundAmbient);
    sky_.set("uSunDir", toSun);
    sky_.set("uSunColor", sunRadiance);
    sky_.set("uExposure", exposure);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    ++drawCalls_;

    // ---- Pass 3: lit geometry -------------------------------------------------
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_MULTISAMPLE);

    main_.bind();
    main_.set("uViewProj", viewProj);
    main_.set("uLightVP", lightVP);
    main_.set("uCamPos", camera.position);
    main_.set("uSunDir", toSun);
    main_.set("uSunColor", sunRadiance);
    main_.set("uSkyAmbient", skyZenith * 0.5f * ambient + skyHorizon * 0.5f * ambient);
    main_.set("uGroundAmbient", groundAmbient * ambient);
    main_.set("uShadows", shadows ? 1 : 0);
    main_.set("uFogColor", skyHorizon);
    main_.set("uFogDensity", fogDensity);
    main_.set("uExposure", exposure);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    main_.set("uShadowMap", 0);
    main_.set("uTexture", 1);

    int numLights = 0;
    reg.view<PointLight, Transform>([&](Entity e, PointLight& light, Transform&) {
        if (numLights >= MaxPointLights) return;
        std::string i = "[" + std::to_string(numLights) + "]";
        main_.set("uLightPos" + i, worldMatrix(reg, e).translation());
        main_.set("uLightColor" + i, light.color * light.intensity);
        main_.set("uLightRadius" + i, light.radius);
        ++numLights;
    });
    main_.set("uNumLights", numLights);

    Plane viewPlanes[6];
    frustumPlanes(viewProj, viewPlanes);
    auto drawItem = [&](const DrawItem& it) {
        const Material& m = it.mr->material;
        bindMaterialTexture(main_, m);
        main_.set("uModel", it.model);
        main_.set("uNormalMat", transpose(inverse(it.model)));
        main_.set("uAlbedo", m.albedo);
        main_.set("uEmissive", m.emissive);
        main_.set("uSpecular", m.specular);
        main_.set("uShininess", m.shininess);
        main_.set("uChecker", m.checker);
        main_.set("uOpacity", m.opacity < 1.0f ? m.opacity : 1.0f);
        it.mr->mesh->draw();
        ++drawCalls_;
    };
    std::vector<std::pair<float, const DrawItem*>> transparent;
    for (const DrawItem& it : items) {
        if (!it.mr->visible) continue;
        if (frustumCulling && !boxVisible(viewPlanes, it.boundsMin, it.boundsMax)) continue;
        if (it.mr->material.opacity < 1.0f) {
            transparent.push_back({lengthSq((it.boundsMin + it.boundsMax) * 0.5f - camera.position), &it});
            continue;
        }
        drawItem(it);
    }
    // See-through meshes last, farthest first, blended over what is already there without writing depth.
    if (!transparent.empty()) {
        std::sort(transparent.begin(), transparent.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const auto& t : transparent) drawItem(*t.second);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glBindVertexArray(0);

    // ---- Crosshair: two tiny scissored clears, no shader needed ----------------
    if (crosshair) {
        int cx = width / 2, cy = height / 2;
        int len = height / 90 > 4 ? height / 90 : 4, thick = height > 1200 ? 2 : 1;
        glEnable(GL_SCISSOR_TEST);
        glClearColor(1, 1, 1, 1);
        glScissor(cx - len, cy - thick, len * 2, thick * 2);
        glClear(GL_COLOR_BUFFER_BIT);
        glScissor(cx - thick, cy - len, thick * 2, len * 2);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
}

void Renderer::drawOverlay(const std::vector<OverlayQuad>& quads, int width, int height) {
    if (quads.empty() || width <= 0 || height <= 0) return;
    std::vector<float> data;
    data.reserve(quads.size() * 6 * 8);
    for (const OverlayQuad& q : quads) {
        const float xs[2] = {q.x, q.x + q.w}, ys[2] = {q.y, q.y + q.h};
        const float us[2] = {q.uv0.x, q.uv1.x}, vs[2] = {q.uv0.y, q.uv1.y};
        const int corners[6][2] = {{0, 0}, {0, 1}, {1, 1}, {0, 0}, {1, 1}, {1, 0}};
        for (const auto& c : corners)
            data.insert(data.end(), {xs[c[0]], ys[c[1]], us[c[0]], vs[c[1]], q.color.x, q.color.y, q.color.z, q.alpha});
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    overlay_.bind();
    overlay_.set("uScreen", Vec3(static_cast<float>(width), static_cast<float>(height), 0));
    overlay_.set("uTexture", 1);
    glBindVertexArray(overlayVao_);
    glBindBuffer(GL_ARRAY_BUFFER, overlayVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * sizeof(float)), data.data(), GL_STREAM_DRAW);

    // One draw per run of quads sharing a texture, keeping the caller's order.
    std::size_t start = 0;
    while (start < quads.size()) {
        const Texture* tex = quads[start].texture;
        std::size_t end = start + 1;
        while (end < quads.size() && quads[end].texture == tex) ++end;
        if (tex) tex->bind(1);
        overlay_.set("uUseTexture", tex ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(start * 6), static_cast<GLsizei>((end - start) * 6));
        ++drawCalls_;
        start = end;
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

} // namespace ke
