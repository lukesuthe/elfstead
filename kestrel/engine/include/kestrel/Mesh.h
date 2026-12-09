// GPU triangle mesh + primitive generators + Wavefront OBJ loader.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kestrel/Math.h"

namespace ke {

struct Vertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;
    Vec3 color{1, 1, 1}; // multiplies the material albedo (vertex colours, baked AO, OBJ material colours)
    float glow = 0.0f;   // self-illumination: adds albedo * glow on top of lighting
};

class Mesh {
public:
    // Uploads the geometry to the GPU. Triangles must be counter-clockwise when seen from outside.
    Mesh(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices);
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    void draw() const;
    int indexCount() const { return indexCount_; }
    Vec3 boundsMin() const { return min_; }
    Vec3 boundsMax() const { return max_; }

    // Unit primitives centred on the origin.
    static std::shared_ptr<Mesh> cube();                                 // 1 x 1 x 1
    static std::shared_ptr<Mesh> sphere(int stacks = 24, int slices = 32); // diameter 1 (radius 0.5)
    static std::shared_ptr<Mesh> plane();                                // 1 x 1 in XZ, facing +Y

    // Loads a Wavefront .obj (positions, optional normals/uvs, any polygon faces).
    // Normals are generated when the file has none. If the file names a .mtl library, each
    // material's diffuse colour (Kd) becomes the vertex colour of its faces.
    // Throws std::runtime_error if unreadable.
    static std::shared_ptr<Mesh> loadOBJ(const std::string& path);

private:
    unsigned int vao_ = 0, vbo_ = 0, ebo_ = 0;
    int indexCount_ = 0;
    Vec3 min_, max_;
};

} // namespace ke
