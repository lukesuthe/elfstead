// Built-in components. Plain structs; attach them to entities via Registry::add<T>().
#pragma once
#include <memory>

#include "kestrel/ECS.h"
#include "kestrel/Math.h"

namespace ke {

class Mesh;
class Texture;

// Position / rotation / scale, relative to the Parent entity if there is one.
struct Transform {
    Vec3 position{0, 0, 0};
    Quat rotation{};
    Vec3 scale{1, 1, 1};

    Mat4 matrix() const { return Mat4::translate(position) * rotation.toMat4() * Mat4::scale(scale); }
};

// Scene-graph link: this entity's Transform is expressed in its parent's space.
struct Parent {
    Entity entity = NullEntity;
};

// Local-to-world matrix, walking up the Parent chain.
inline Mat4 worldMatrix(Registry& reg, Entity e) {
    Mat4 m;
    int guard = 0;
    while (e != NullEntity && reg.valid(e) && guard++ < 64) {
        if (Transform* t = reg.tryGet<Transform>(e)) m = t->matrix() * m;
        Parent* p = reg.tryGet<Parent>(e);
        e = p ? p->entity : NullEntity;
    }
    return m;
}

struct Material {
    Vec3 albedo{0.8f, 0.8f, 0.8f};
    float specular = 0.3f;    // strength of the specular highlight, 0..1
    float shininess = 32.0f;  // Blinn-Phong exponent
    Vec3 emissive{0, 0, 0};   // added on top of lighting (glowing objects)
    float checker = 0.0f;     // > 0 enables a world-space checker pattern with this many cells per metre
    std::shared_ptr<Texture> texture; // optional; sampled with the mesh UVs and multiplied into albedo
    float alphaCutoff = 0.5f;         // with a texture: texels with alpha below this are cut out (leaves, flowers)
    float opacity = 1.0f;             // < 1 draws the mesh see-through, after all opaque meshes (water, glass)
};

// Makes an entity visible. Needs a Transform on the same entity.
struct MeshRenderer {
    std::shared_ptr<Mesh> mesh;
    Material material;
    bool castsShadow = true;
    bool visible = true; // false + castsShadow = shadow only (e.g. the player's own body in first person)
};

// Omnidirectional light at the entity's world position. Up to 8 are used per frame.
struct PointLight {
    Vec3 color{1, 1, 1};
    float intensity = 5.0f;
    float radius = 10.0f; // light contribution fades to zero at this distance
};

// Collision shape, centred on the Transform position. Shapes are in world units and
// ignore Transform rotation/scale: boxes are axis-aligned.
// An entity with a Collider but no RigidBody is static, immovable geometry.
struct Collider {
    enum class Shape { Sphere, Box };
    Shape shape = Shape::Box;
    float radius = 0.5f;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float restitution = 0.2f; // bounciness; the smaller of the two colliding values is used
    float friction = 0.6f;    // combined as sqrt(a * b)

    static Collider sphere(float r, float restitution_ = 0.4f, float friction_ = 0.6f) {
        Collider c;
        c.shape = Shape::Sphere;
        c.radius = r;
        c.halfExtents = Vec3(r);
        c.restitution = restitution_;
        c.friction = friction_;
        return c;
    }
    static Collider box(const Vec3& halfExtents_, float restitution_ = 0.2f, float friction_ = 0.6f) {
        Collider c;
        c.shape = Shape::Box;
        c.halfExtents = halfExtents_;
        c.restitution = restitution_;
        c.friction = friction_;
        return c;
    }
};

// Makes a Collider dynamic: it is moved by gravity, velocity and collisions.
struct RigidBody {
    Vec3 velocity{0, 0, 0};
    Vec3 angularVelocity{0, 0, 0}; // rad/s, world space. Only spheres rotate.
    float mass = 1.0f;             // kg; <= 0 makes the body static
    float gravityScale = 1.0f;
    float linearDamping = 0.02f;
    float angularDamping = 0.3f;
    bool grounded = false;         // set by the physics step: something is supporting this body from below

    void applyImpulse(const Vec3& impulse) {
        if (mass > 0) velocity += impulse / mass;
    }
};

} // namespace ke
