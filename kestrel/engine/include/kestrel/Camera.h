// First-person style perspective camera driven by yaw/pitch angles.
#pragma once
#include "kestrel/Math.h"

namespace ke {

struct Camera {
    Vec3 position{0, 1.6f, 5};
    float yaw = 0;   // radians; 0 looks down -Z, positive turns right
    float pitch = 0; // radians; positive looks up
    float fovY = radians(62.0f);
    float zNear = 0.05f;
    float zFar = 300.0f;

    Vec3 forward() const {
        return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
    }
    Vec3 right() const { return {std::cos(yaw), 0, std::sin(yaw)}; }

    // Apply a mouse movement (in pixels). Pitch is clamped just short of straight up/down.
    void look(float dx, float dy, float sensitivity = 0.0022f) {
        yaw += dx * sensitivity;
        pitch = clampf(pitch - dy * sensitivity, -1.55f, 1.55f);
    }

    Mat4 view() const { return Mat4::lookAt(position, position + forward(), {0, 1, 0}); }
    Mat4 projection(float aspect) const { return Mat4::perspective(fovY, aspect, zNear, zFar); }
};

} // namespace ke
