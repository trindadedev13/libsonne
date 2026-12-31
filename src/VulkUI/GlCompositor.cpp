#include "GlCompositor.hpp"

#include <EGL/egl.h>

namespace Sonne
{

namespace
{

// The unit square, as a strip, is the vertex attribute 0.
constexpr GLfloat Corners[] = {0, 0, 0, 1, 1, 0, 1, 1};

constexpr char const *VertexShader = R"(#version 100
attribute vec2 corner;
uniform vec4 place;
varying vec2 uv;
void main()
{
    uv = corner;
    gl_Position = vec4(place.xy + corner * place.zw, 0.0, 1.0);
}
)";

// what comes from Vulkan already has its colors multiplied by the alpha
constexpr char const *FragmentShader = R"(#version 100
precision mediump float;
uniform sampler2D image;
varying vec2 uv;
void main()
{
    gl_FragColor = texture2D(image, uv);
}
)";

GLuint compile(GLenum type, char const *source)
{
    GLuint const shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    return shader;
}

GLuint link()
{
    GLuint const vertex = compile(GL_VERTEX_SHADER, VertexShader);
    GLuint const fragment = compile(GL_FRAGMENT_SHADER, FragmentShader);
    GLuint const program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "corner");
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked)
        return program;
    glDeleteProgram(program);
    return 0;
}

GLint get(GLenum name)
{
    GLint value = 0;
    glGetIntegerv(name, &value);
    return value;
}

// Turns a capability on or off, until the end of the scope.
class Capability
{
public:
    Capability(GLenum name, bool on)
        : _name{name},
          _before{glIsEnabled(name) == GL_TRUE}
    {
        set(on);
    }

    ~Capability()
    {
        set(_before);
    }

    Capability(Capability const &) = delete;
    Capability &operator=(Capability const &) = delete;

private:
    void set(bool on)
    {
        if (on)
            glEnable(_name);
        else
            glDisable(_name);
    }

    GLenum _name;
    bool _before;
};

// The state that is not a capability; the destructor puts it back.
class SavedState
{
public:
    explicit SavedState(bool es3)
        : _es3{es3}
    {
        _program = get(GL_CURRENT_PROGRAM);
        _activeTexture = get(GL_ACTIVE_TEXTURE);
        glActiveTexture(GL_TEXTURE0);
        _texture = get(GL_TEXTURE_BINDING_2D);
        glGetIntegerv(GL_VIEWPORT, _viewport);
        glGetBooleanv(GL_COLOR_WRITEMASK, _colorMask);
        _blendSrcRgb = get(GL_BLEND_SRC_RGB);
        _blendDstRgb = get(GL_BLEND_DST_RGB);
        _blendSrcAlpha = get(GL_BLEND_SRC_ALPHA);
        _blendDstAlpha = get(GL_BLEND_DST_ALPHA);
        _blendEquationRgb = get(GL_BLEND_EQUATION_RGB);
        _blendEquationAlpha = get(GL_BLEND_EQUATION_ALPHA);
        _arrayBuffer = get(GL_ARRAY_BUFFER_BINDING);
        if (_es3)
        {
            _framebuffer = get(GL_DRAW_FRAMEBUFFER_BINDING);
            _sampler = get(GL_SAMPLER_BINDING);
            _vertexArray = get(GL_VERTEX_ARRAY_BINDING);
            glBindVertexArray(0); // the attribute 0 below is the one of this one
            glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &_divisor);
        }
        else
        {
            _framebuffer = get(GL_FRAMEBUFFER_BINDING);
        }
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &_enabled);
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_SIZE, &_size);
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_TYPE, &_type);
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &_normalized);
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &_stride);
        glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &_buffer);
        glGetVertexAttribPointerv(0, GL_VERTEX_ATTRIB_ARRAY_POINTER, &_pointer);
    }

    ~SavedState()
    {
        glBindBuffer(GL_ARRAY_BUFFER, _buffer);
        glVertexAttribPointer(0, _size, _type, _normalized, _stride, _pointer);
        if (!_enabled)
            glDisableVertexAttribArray(0);
        if (_es3)
        {
            glVertexAttribDivisor(0, _divisor);
            glBindVertexArray(_vertexArray);
            glBindSampler(0, _sampler);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _framebuffer);
        }
        else
        {
            glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer);
        }
        glBindBuffer(GL_ARRAY_BUFFER, _arrayBuffer);
        glBlendEquationSeparate(_blendEquationRgb, _blendEquationAlpha);
        glBlendFuncSeparate(_blendSrcRgb, _blendDstRgb, _blendSrcAlpha, _blendDstAlpha);
        glColorMask(_colorMask[0], _colorMask[1], _colorMask[2], _colorMask[3]);
        glViewport(_viewport[0], _viewport[1], _viewport[2], _viewport[3]);
        glBindTexture(GL_TEXTURE_2D, _texture);
        glActiveTexture(_activeTexture);
        glUseProgram(_program);
    }

    SavedState(SavedState const &) = delete;
    SavedState &operator=(SavedState const &) = delete;

private:
    bool _es3;
    GLint _program, _activeTexture, _texture, _viewport[4];
    GLboolean _colorMask[4];
    GLint _blendSrcRgb, _blendDstRgb, _blendSrcAlpha, _blendDstAlpha;
    GLint _blendEquationRgb, _blendEquationAlpha;
    GLint _arrayBuffer, _framebuffer;
    GLint _sampler = 0, _vertexArray = 0, _divisor = 0;
    GLint _enabled = 0, _size = 4, _type = GL_FLOAT, _normalized = 0, _stride = 0, _buffer = 0;
    void *_pointer = nullptr;
};

} // namespace

bool GlCompositor::begin(void *context, bool isEs3)
{
    // glIsProgram(): a new context may have the address of an old one
    if (_program && context == _context && glIsProgram(_program))
        return true;

    // what there was went away with its context
    _context = context;
    _es3 = isEs3;
    _program = link();
    _texture = 0;
    _imageChanged = true;
    return _program != 0;
}

void GlCompositor::setImage(GLeglImageOES image)
{
    _image = image;
    _imageChanged = true;
}

void GlCompositor::draw(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height)
{
    static auto const setTextureImage = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
        eglGetProcAddress("glEGLImageTargetTexture2DOES"));
    if (!_image || !_program || !setTextureImage)
        return;

    SavedState const saved{_es3};
    Capability const blend{GL_BLEND, true};
    Capability const cull{GL_CULL_FACE, false};
    Capability const depth{GL_DEPTH_TEST, false};
    Capability const stencil{GL_STENCIL_TEST, false};
    Capability const scissor{GL_SCISSOR_TEST, false};

    if (_es3)
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBindSampler(0, 0);
        glVertexAttribDivisor(0, 0);
    }
    else
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    if (!_texture)
        glGenTextures(1, &_texture);
    glBindTexture(GL_TEXTURE_2D, _texture);
    if (_imageChanged)
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        setTextureImage(GL_TEXTURE_2D, _image);
        _imageChanged = false;
    }

    glUseProgram(_program);
    glUniform1i(glGetUniformLocation(_program, "image"), 0);
    // y goes up in GL and down in the image
    glUniform4f(glGetUniformLocation(_program, "place"),
                2.0f * x / surfaceWidth - 1.0f,
                1.0f - 2.0f * y / surfaceHeight,
                2.0f * width / surfaceWidth,
                -2.0f * height / surfaceHeight);

    glViewport(0, 0, surfaceWidth, surfaceHeight);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, Corners);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // namespace Sonne
