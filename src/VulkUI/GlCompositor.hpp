#pragma once

#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

namespace Sonne
{

/**
 * Draws an EGLImage, with premultiplied alpha, over what the game drew.
 * It works in the context of the game (OpenGL ES 2 or 3) and gives it back all the state it
 * changes. Only for the thread that owns the context.
 */
class GlCompositor
{
public:
    // False if the shaders could not be built. isEs3: of the current context.
    bool begin(void *context, bool isEs3);

    // What draw() shows. nullptr: nothing.
    void setImage(GLeglImageOES image);

    // Pixels.
    struct Glass
    {
        float corner; // radius
        float blur;   // 0: there is none, and the image is all that is drawn
    };

    // x and y are the top left corner, in pixels, from the top left corner of the surface.
    // Under the image goes what the game drew there, blurred; a dark color if this can not be done.
    void draw(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height, Glass glass = {0, 0});

private:
    struct Target
    {
        GLuint texture = 0;
        int width = 0, height = 0;
    };

    void drawGlass(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height, Glass);
    bool blurBehind(int x, int y, int width, int height, float radius);
    // Also binds its texture.
    void resize(Target &, GLenum format, int width, int height);
    void bindFramebuffer(GLuint);

    void *_context = nullptr;
    bool _es3 = false;
    GLuint _program = 0;
    GLuint _texture = 0;
    GLeglImageOES _image = nullptr;
    bool _imageChanged = false;

    GLuint _shrink = 0, _blur = 0, _glass = 0; // programs
    GLuint _framebuffer = 0;
    // What is behind, smaller each time, and the one for the half of the blur.
    Target _behind, _quarter, _small, _other;
    bool _canBlur = false, _tested = false;
};

} // namespace Sonne
