// 2D RGBA texture on the GPU, created from pixels in memory (no image file loading).
#pragma once
#include <memory>

namespace ke {

class Texture {
public:
    // `rgba` holds width * height * 4 bytes, rows top to bottom.
    // pixelArt: nearest-neighbour magnification (crisp texels) instead of bilinear.
    // mipLevels: how many mip levels to build (1 = none). Keep it small for texture atlases,
    //            where deep mips would blend neighbouring tiles together.
    Texture(int width, int height, const unsigned char* rgba, bool pixelArt = true, int mipLevels = 5);
    ~Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    void bind(int unit = 0) const;
    unsigned int id() const { return tex_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    unsigned int tex_ = 0;
    int width_ = 0, height_ = 0;
};

} // namespace ke
