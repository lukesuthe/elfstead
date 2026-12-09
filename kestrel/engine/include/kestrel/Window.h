// Window + OpenGL context + input, wrapping GLFW.
#pragma once
#include <string>

#include "kestrel/Math.h"

struct GLFWwindow;

namespace ke {

// Key codes (values match GLFW, so any GLFW_KEY_* constant also works).
namespace Key {
enum : int {
    Space = 32,
    Num0 = 48, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    A = 65, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Escape = 256, Enter = 257, Tab = 258, Backspace = 259,
    Right = 262, Left = 263, Down = 264, Up = 265,
    F1 = 290, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    LeftShift = 340, LeftControl = 341, LeftAlt = 342,
};
}
namespace Mouse {
enum : int { Left = 0, Right = 1, Middle = 2 };
}

class Input {
public:
    bool keyDown(int key) const { return valid(key) && keys_[key]; }        // held
    bool keyPressed(int key) const { return valid(key) && pressed_[key]; }  // went down this frame
    bool mouseDown(int button) const { return button >= 0 && button < 8 && buttons_[button]; }
    bool mousePressed(int button) const { return button >= 0 && button < 8 && buttonPressed_[button]; }
    Vec2 mouseDelta() const { return delta_; } // pixels moved this frame
    float scroll() const { return scroll_; }

private:
    friend class Window;
    static bool valid(int k) { return k >= 0 && k < 512; }
    bool keys_[512] = {};
    bool pressed_[512] = {};
    bool buttons_[8] = {};
    bool buttonPressed_[8] = {};
    Vec2 delta_;
    float scroll_ = 0;
    double lastX_ = 0, lastY_ = 0;
    bool haveLast_ = false;
};

class Window {
public:
    // Creates the window and an OpenGL 3.3 core context. Throws std::runtime_error on failure.
    Window(int width, int height, const std::string& title, bool vsync = true);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool shouldClose() const;
    void requestClose();
    void pollEvents();  // call once at the start of each frame
    void swapBuffers(); // call once at the end of each frame

    int width() const;  // framebuffer size in pixels (correct on HiDPI displays)
    int height() const;
    float aspect() const;
    double time() const; // seconds since the window was created
    Vec2 cursorPos() const; // mouse position in framebuffer pixels, from the top-left corner

    void setTitle(const std::string& title);
    void setCursorCaptured(bool captured); // hide + lock the cursor for mouse-look
    bool cursorCaptured() const { return captured_; }

    // Writes the current back buffer to a binary .ppm image. Call before swapBuffers().
    bool saveScreenshot(const std::string& path) const;

    Input& input() { return input_; }
    GLFWwindow* handle() { return window_; }

private:
    GLFWwindow* window_ = nullptr;
    Input input_;
    bool captured_ = false;
};

} // namespace ke
