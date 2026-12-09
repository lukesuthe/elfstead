#include "kestrel/Shader.h"

#include <glad/glad.h>

#include <stdexcept>
#include <utility>

namespace ke {
namespace {
GLuint compile(GLenum type, const std::string& src) {
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        glDeleteShader(s);
        throw std::runtime_error(std::string(type == GL_VERTEX_SHADER ? "Vertex" : "Fragment") +
                                 " shader compile error:\n" + log);
    }
    return s;
}
} // namespace

Shader::Shader(const std::string& vertexSrc, const std::string& fragmentSrc) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertexSrc);
    GLuint fs = 0;
    try {
        fs = compile(GL_FRAGMENT_SHADER, fragmentSrc);
    } catch (...) {
        glDeleteShader(vs);
        throw;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
        glDeleteProgram(program_);
        program_ = 0;
        throw std::runtime_error(std::string("Shader link error:\n") + log);
    }
}

Shader::~Shader() {
    if (program_) glDeleteProgram(program_);
}

Shader::Shader(Shader&& o) noexcept : program_(o.program_), locations_(std::move(o.locations_)) { o.program_ = 0; }

Shader& Shader::operator=(Shader&& o) noexcept {
    if (this != &o) {
        if (program_) glDeleteProgram(program_);
        program_ = o.program_;
        locations_ = std::move(o.locations_);
        o.program_ = 0;
    }
    return *this;
}

void Shader::bind() const { glUseProgram(program_); }

int Shader::location(const std::string& name) {
    auto it = locations_.find(name);
    if (it != locations_.end()) return it->second;
    int loc = glGetUniformLocation(program_, name.c_str());
    locations_[name] = loc;
    return loc;
}

void Shader::set(const std::string& name, int v) { glUniform1i(location(name), v); }
void Shader::set(const std::string& name, float v) { glUniform1f(location(name), v); }
void Shader::set(const std::string& name, const Vec3& v) { glUniform3f(location(name), v.x, v.y, v.z); }
void Shader::set(const std::string& name, const Mat4& m) { glUniformMatrix4fv(location(name), 1, GL_FALSE, m.data()); }

} // namespace ke
