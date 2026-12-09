#include "kestrel/Mesh.h"

#include <glad/glad.h>

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace ke {

Mesh::Mesh(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices) {
    indexCount_ = static_cast<int>(indices.size());
    if (!vertices.empty()) {
        min_ = max_ = vertices[0].position;
        for (const Vertex& v : vertices) {
            min_ = vmin(min_, v.position);
            max_ = vmax(max_, v.position);
        }
    }
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glGenBuffers(1, &ebo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)), indices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));
    // color (vec3) and glow (float) are adjacent, so they travel as one vec4 attribute.
    static_assert(offsetof(Vertex, glow) == offsetof(Vertex, color) + sizeof(Vec3), "Vertex color/glow must be contiguous");
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, color)));
    glBindVertexArray(0);
}

Mesh::~Mesh() {
    if (ebo_) glDeleteBuffers(1, &ebo_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
}

void Mesh::draw() const {
    glBindVertexArray(vao_);
    glDrawElements(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT, nullptr);
}

std::shared_ptr<Mesh> Mesh::cube() {
    std::vector<Vertex> v;
    std::vector<std::uint32_t> idx;
    // For each face: outward normal n and a tangent u. With w = n x u, the corners
    // (-u-w, +u-w, +u+w, -u+w) run counter-clockwise when seen from outside.
    const Vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const Vec3 tangents[6] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
    for (int f = 0; f < 6; ++f) {
        Vec3 n = normals[f], u = tangents[f], w = cross(n, u);
        std::uint32_t base = static_cast<std::uint32_t>(v.size());
        const float su[4] = {-1, 1, 1, -1}, sw[4] = {-1, -1, 1, 1};
        for (int k = 0; k < 4; ++k) {
            Vertex vert;
            vert.position = (n + u * su[k] + w * sw[k]) * 0.5f;
            vert.normal = n;
            vert.uv = {su[k] * 0.5f + 0.5f, sw[k] * 0.5f + 0.5f};
            v.push_back(vert);
        }
        for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(base + i);
    }
    return std::make_shared<Mesh>(v, idx);
}

std::shared_ptr<Mesh> Mesh::sphere(int stacks, int slices) {
    std::vector<Vertex> v;
    std::vector<std::uint32_t> idx;
    for (int i = 0; i <= stacks; ++i) {
        float phi = PI * static_cast<float>(i) / static_cast<float>(stacks); // 0 at the top pole
        for (int j = 0; j <= slices; ++j) {
            float theta = 2.0f * PI * static_cast<float>(j) / static_cast<float>(slices);
            Vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            Vertex vert;
            vert.position = n * 0.5f;
            vert.normal = n;
            vert.uv = {static_cast<float>(j) / static_cast<float>(slices), static_cast<float>(i) / static_cast<float>(stacks)};
            v.push_back(vert);
        }
    }
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            std::uint32_t a = static_cast<std::uint32_t>(i * (slices + 1) + j);
            std::uint32_t b = a + static_cast<std::uint32_t>(slices + 1);
            idx.insert(idx.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    return std::make_shared<Mesh>(v, idx);
}

std::shared_ptr<Mesh> Mesh::plane() {
    std::vector<Vertex> v(4);
    const Vec3 p[4] = {{-0.5f, 0, -0.5f}, {-0.5f, 0, 0.5f}, {0.5f, 0, 0.5f}, {0.5f, 0, -0.5f}};
    for (int i = 0; i < 4; ++i) {
        v[i].position = p[i];
        v[i].normal = {0, 1, 0};
        v[i].uv = {p[i].x + 0.5f, p[i].z + 0.5f};
    }
    return std::make_shared<Mesh>(v, std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
}

std::shared_ptr<Mesh> Mesh::loadOBJ(const std::string& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot open OBJ file: " + path);

    std::vector<Vec3> positions, normals;
    std::vector<Vec2> uvs;
    std::vector<Vertex> verts;
    std::vector<std::uint32_t> idx;

    // Resolves a 1-based (or negative, relative) OBJ index into a 0-based one; -1 if absent/invalid.
    auto resolve = [](const std::string& s, std::size_t count) -> int {
        if (s.empty()) return -1;
        int i = std::atoi(s.c_str());
        if (i > 0) i -= 1;
        else if (i < 0) i += static_cast<int>(count);
        else return -1;
        return (i >= 0 && i < static_cast<int>(count)) ? i : -1;
    };

    // Material library support: diffuse colours only.
    std::unordered_map<std::string, Vec3> materialColors;
    Vec3 currentColor(1.0f);
    std::string dir;
    {
        std::size_t slash = path.find_last_of("/\\");
        if (slash != std::string::npos) dir = path.substr(0, slash + 1);
    }
    auto loadMTL = [&](const std::string& mtlPath) {
        std::ifstream mtl(mtlPath);
        if (!mtl) return; // a missing .mtl is not fatal: faces stay white
        std::string mline, current;
        while (std::getline(mtl, mline)) {
            std::istringstream ms(mline);
            std::string mtag;
            ms >> mtag;
            if (mtag == "newmtl") {
                ms >> current;
                materialColors[current] = Vec3(1.0f);
            } else if (mtag == "Kd" && !current.empty()) {
                Vec3 c(1.0f);
                ms >> c.x >> c.y >> c.z;
                materialColors[current] = c;
            }
        }
    };

    std::string line;
    while (std::getline(file, line)) {
        std::istringstream ss(line);
        std::string tag;
        ss >> tag;
        if (tag == "mtllib") {
            std::string name;
            std::getline(ss >> std::ws, name);
            while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
            loadMTL(dir + name);
        } else if (tag == "usemtl") {
            std::string name;
            ss >> name;
            auto it = materialColors.find(name);
            currentColor = it != materialColors.end() ? it->second : Vec3(1.0f);
        } else if (tag == "v") {
            Vec3 p;
            ss >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (tag == "vn") {
            Vec3 n;
            ss >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (tag == "vt") {
            Vec2 t;
            ss >> t.x >> t.y;
            uvs.push_back(t);
        } else if (tag == "f") {
            std::vector<Vertex> face;
            bool hasNormals = true;
            std::string token;
            while (ss >> token) {
                // token is one of: v, v/vt, v//vn, v/vt/vn
                std::string parts[3];
                int part = 0;
                for (char ch : token) {
                    if (ch == '/') {
                        if (++part > 2) break;
                    } else {
                        parts[part] += ch;
                    }
                }
                int pi = resolve(parts[0], positions.size());
                if (pi < 0) continue;
                Vertex vert;
                vert.position = positions[static_cast<std::size_t>(pi)];
                vert.color = currentColor;
                int ti = resolve(parts[1], uvs.size());
                if (ti >= 0) vert.uv = uvs[static_cast<std::size_t>(ti)];
                int ni = resolve(parts[2], normals.size());
                if (ni >= 0) vert.normal = normalize(normals[static_cast<std::size_t>(ni)]);
                else hasNormals = false;
                face.push_back(vert);
            }
            if (face.size() < 3) continue;
            if (!hasNormals) { // flat-shade faces that came without normals
                Vec3 n = normalize(cross(face[1].position - face[0].position, face[2].position - face[0].position));
                for (Vertex& fv : face) fv.normal = n;
            }
            // Triangulate the polygon as a fan.
            std::uint32_t base = static_cast<std::uint32_t>(verts.size());
            for (const Vertex& fv : face) verts.push_back(fv);
            for (std::uint32_t k = 1; k + 1 < face.size(); ++k) idx.insert(idx.end(), {base, base + k, base + k + 1});
        }
    }
    if (idx.empty()) throw std::runtime_error("OBJ file has no faces: " + path);
    return std::make_shared<Mesh>(verts, idx);
}

} // namespace ke
