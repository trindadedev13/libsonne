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

    // x and y are the top left corner, in pixels, from the top left corner of the surface.
    void draw(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height);

private:
    void *_context = nullptr;
    bool _es3 = false;
    GLuint _program = 0;
    GLuint _texture = 0;
    GLeglImageOES _image = nullptr;
    bool _imageChanged = false;
};

} // namespace Sonne
