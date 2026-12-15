#pragma once

#include <cstdint>

namespace Sonne
{

namespace Raylib
{

struct Color
{
    std::uint8_t r, g, b, a;
};

struct Texture
{
    unsigned int id;
    int width, height;
    int mipmaps, format;
};

struct Rectangle;
struct GlyphInfo;

struct Font
{
    int baseSize, glyphCount, glyphPadding;
    Texture texture;
    Rectangle *rects;
    GlyphInfo *glyphInfo;
};

struct Vector2
{
    float x, y;
};

} // namespace Raylib

struct Trampolines
{
    void (*raylibDrawText)(const char *text, int x, int y, int fontSize, Raylib::Color tint) =
        nullptr;

    void (*raylibDrawTextEx)(Raylib::Font font,
                             const char *text,
                             Raylib::Vector2 pos,
                             float fontSize,
                             float spacing,
                             Raylib::Color tint) = nullptr;

    void (*raylibDrawTextPro)(Raylib::Font font,
                              const char *text,
                              Raylib::Vector2 pos,
                              Raylib::Vector2 origin,
                              float rotation,
                              float fontSize,
                              float spacing,
                              Raylib::Color tint) = nullptr;
};

struct HookState
{
    Trampolines trampolines;

    /** Wait's Config::libName load
     *  You may call this on a thread.
     */
    bool wait(void);

    /** Applies the hooks
     * use @loadAddrs first.
     */
    bool apply(void);
};

} // namespace Sonne
