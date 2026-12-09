#include "kestrel/Window.h"

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cstdio>
#include <stdexcept>
#include <vector>

namespace ke {

Window::Window(int width, int height, const std::string& title, bool vsync) {
    if (!glfwInit()) throw std::runtime_error("Failed to initialise GLFW");

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE); // required on macOS
    glfwWindowHint(GLFW_SAMPLES, 4);

    window_ = glfwCreateWindow(width, height, title.c_str(), nullptr, nullptr);
    if (!window_) {
        glfwTerminate();
        throw std::runtime_error("Failed to create a window with an OpenGL 3.3 core context");
    }
    glfwMakeContextCurrent(window_);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) {
        glfwDestroyWindow(window_);
        glfwTerminate();
        throw std::runtime_error("Failed to load OpenGL functions");
    }
    glfwSwapInterval(vsync ? 1 : 0);
    glfwSetWindowUserPointer(window_, this);

    glfwSetKeyCallback(window_, [](GLFWwindow* w, int key, int, int action, int) {
        Input& in = static_cast<Window*>(glfwGetWindowUserPointer(w))->input_;
        if (!Input::valid(key)) return;
        if (action == GLFW_PRESS) {
            in.keys_[key] = true;
            in.pressed_[key] = true;
        } else if (action == GLFW_RELEASE) {
            in.keys_[key] = false;
        }
    });
    glfwSetMouseButtonCallback(window_, [](GLFWwindow* w, int button, int action, int) {
        Input& in = static_cast<Window*>(glfwGetWindowUserPointer(w))->input_;
        if (button < 0 || button >= 8) return;
        if (action == GLFW_PRESS) {
            in.buttons_[button] = true;
            in.buttonPressed_[button] = true;
        } else if (action == GLFW_RELEASE) {
            in.buttons_[button] = false;
        }
    });
    glfwSetCursorPosCallback(window_, [](GLFWwindow* w, double x, double y) {
        Input& in = static_cast<Window*>(glfwGetWindowUserPointer(w))->input_;
        if (in.haveLast_) {
            in.delta_.x += static_cast<float>(x - in.lastX_);
            in.delta_.y += static_cast<float>(y - in.lastY_);
        }
        in.lastX_ = x;
        in.lastY_ = y;
        in.haveLast_ = true;
    });
    glfwSetScrollCallback(window_, [](GLFWwindow* w, double, double dy) {
        static_cast<Window*>(glfwGetWindowUserPointer(w))->input_.scroll_ += static_cast<float>(dy);
    });
}

Window::~Window() {
    if (window_) glfwDestroyWindow(window_);
    glfwTerminate();
}

bool Window::shouldClose() const { return glfwWindowShouldClose(window_) != 0; }
void Window::requestClose() { glfwSetWindowShouldClose(window_, GLFW_TRUE); }

void Window::pollEvents() {
    for (bool& p : input_.pressed_) p = false;
    for (bool& p : input_.buttonPressed_) p = false;
    input_.delta_ = Vec2();
    input_.scroll_ = 0;
    glfwPollEvents();
}

void Window::swapBuffers() { glfwSwapBuffers(window_); }

int Window::width() const {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    return w;
}
int Window::height() const {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    return h;
}
float Window::aspect() const {
    int w = width(), h = height();
    return h > 0 ? static_cast<float>(w) / static_cast<float>(h) : 1.0f;
}
Vec2 Window::cursorPos() const {
    double x = 0, y = 0;
    glfwGetCursorPos(window_, &x, &y);
    int ww = 0, wh = 0;
    glfwGetWindowSize(window_, &ww, &wh);
    const float sx = ww > 0 ? static_cast<float>(width()) / ww : 1.0f, sy = wh > 0 ? static_cast<float>(height()) / wh : 1.0f;
    return {static_cast<float>(x) * sx, static_cast<float>(y) * sy};
}
double Window::time() const { return glfwGetTime(); }
void Window::setTitle(const std::string& title) { glfwSetWindowTitle(window_, title.c_str()); }

bool Window::saveScreenshot(const std::string& path) const {
    int w = width(), h = height();
    if (w <= 0 || h <= 0) return false;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; --y) // OpenGL rows are bottom-up
        std::fwrite(pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 3, 1, static_cast<std::size_t>(w) * 3, f);
    std::fclose(f);
    return true;
}

void Window::setCursorCaptured(bool captured) {
    captured_ = captured;
    glfwSetInputMode(window_, GLFW_CURSOR, captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION, captured ? GLFW_TRUE : GLFW_FALSE);
    input_.haveLast_ = false; // avoid a camera jump from the cursor warp
}

} // namespace ke
