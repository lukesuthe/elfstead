// GLSL shader program wrapper.
#pragma once
#include <string>
#include <unordered_map>

#include "kestrel/Math.h"

namespace ke {

class Shader {
public:
    Shader() = default;
    // Compiles and links. Throws std::runtime_error with the GLSL log on failure.
    Shader(const std::string& vertexSrc, const std::string& fragmentSrc);
    ~Shader();
    Shader(Shader&& o) noexcept;
    Shader& operator=(Shader&& o) noexcept;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    void bind() const;
    unsigned int id() const { return program_; }

    // Uniform setters; the program must be bound. Unknown names are ignored.
    void set(const std::string& name, int v);
    void set(const std::string& name, float v);
    void set(const std::string& name, const Vec3& v);
    void set(const std::string& name, const Mat4& m);

private:
    int location(const std::string& name);
    unsigned int program_ = 0;
    std::unordered_map<std::string, int> locations_;
};

} // namespace ke
