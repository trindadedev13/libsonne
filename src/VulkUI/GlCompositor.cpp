#include "GlCompositor.hpp"

#include <EGL/egl.h>
#include <algorithm>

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

#define PRECISION                       \
    "#version 100\n"                    \
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n" \
    "precision highp float;\n"          \
    "#else\n"                           \
    "precision mediump float;\n"        \
    "#endif\n"

// To a quarter of each side: each sample is already the mean of 4 pixels.
constexpr char const *ShrinkShader = PRECISION R"(
uniform sampler2D image;
uniform vec2 pixel;
varying vec2 uv;
void main()
{
    vec3 sum = texture2D(image, uv + pixel * vec2(-1.0, -1.0)).rgb + texture2D(image, uv + pixel * vec2(1.0, -1.0)).rgb +
               texture2D(image, uv + pixel * vec2(-1.0, 1.0)).rgb + texture2D(image, uv + pixel * vec2(1.0, 1.0)).rgb;
    gl_FragColor = vec4(sum * 0.25, 1.0);
}
)";

// In one direction. sigma: in pixels.
constexpr char const *BlurShader = PRECISION R"(
uniform sampler2D image;
uniform vec2 pixel;
uniform float sigma;
varying vec2 uv;
void main()
{
    vec3 sum = vec3(0.0);
    float all = 0.0;
    for (int i = -6; i <= 6; ++i)
    {
        float at = float(i);
        float weight = exp(-at * at / (2.0 * sigma * sigma));
        sum += texture2D(image, uv + pixel * at).rgb * weight;
        all += weight;
    }
    gl_FragColor = vec4(sum / all, 1.0);
}
)";

// The colors are stronger, as in the glass of VulkUI. color.a: 1 is only the color.
constexpr char const *GlassShader = PRECISION R"(
uniform sampler2D image;
uniform vec2 size;
uniform float corner;
uniform vec4 color;
varying vec2 uv;
void main()
{
    vec3 c = texture2D(image, vec2(uv.x, 1.0 - uv.y)).rgb;
    c = clamp(mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, 1.5), 0.0, 1.0);
    c = mix(c, color.rgb, color.a);
    vec2 away = abs(uv - 0.5) * size - size * 0.5 + corner;
    float outside = length(max(away, 0.0)) + min(max(away.x, away.y), 0.0) - corner;
    float cover = clamp(0.5 - outside, 0.0, 1.0);
    gl_FragColor = vec4(c, 1.0) * cover;
}
)";

GLuint compile(GLenum type, char const *source)
{
    GLuint const shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    return shader;
}

GLuint link(char const *fragmentShader)
{
    GLuint const vertex = compile(GL_VERTEX_SHADER, VertexShader);
    GLuint const fragment = compile(GL_FRAGMENT_SHADER, fragmentShader);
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
            _readFramebuffer = get(GL_READ_FRAMEBUFFER_BINDING);
            _sampler = get(GL_SAMPLER_BINDING);
            _unpackBuffer = get(GL_PIXEL_UNPACK_BUFFER_BINDING);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0); // a new texture would come from it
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
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, _unpackBuffer);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _framebuffer);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, _readFramebuffer);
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
    GLint _readFramebuffer = 0, _unpackBuffer = 0;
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
    _program = link(FragmentShader);
    _texture = 0;
    _shrink = link(ShrinkShader);
    _blur = link(BlurShader);
    _glass = link(GlassShader);
    _framebuffer = 0;
    _behind = _quarter = _small = _other = {};
    _canBlur = _shrink && _blur && _glass;
    _tested = false;
    _imageChanged = true;
    return _program != 0;
}

void GlCompositor::setImage(GLeglImageOES image)
{
    _image = image;
    _imageChanged = true;
}

void GlCompositor::bindFramebuffer(GLuint framebuffer)
{
    // in ES 3 it is the one to read from too
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
}

void GlCompositor::resize(Target &target, GLenum format, int width, int height)
{
    if (!target.texture)
    {
        glGenTextures(1, &target.texture);
        glBindTexture(GL_TEXTURE_2D, target.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, target.texture);
    if (target.width == width && target.height == height)
        return;
    target.width = width;
    target.height = height;
    if (format == GL_RGB)
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, width, height, 0); // as the surface is
    else
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}

// From the bottom left corner. The result is in _small.
bool GlCompositor::blurBehind(int x, int y, int width, int height, float radius)
{
    if (!_canBlur)
        return false;
    if (!_tested) // what the game left there is not of this
        for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i)
            ;

    constexpr int Shrink = 4;
    auto const part = [](int size)
    {
        return std::max(1, (size + Shrink - 1) / Shrink);
    };
    resize(_behind, GL_RGB, width, height);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, width, height);
    resize(_quarter, GL_RGBA, part(width), part(height));
    resize(_small, GL_RGBA, part(_quarter.width), part(_quarter.height));
    resize(_other, GL_RGBA, _small.width, _small.height);

    if (!_framebuffer)
        glGenFramebuffers(1, &_framebuffer);
    bindFramebuffer(_framebuffer);
    Capability const blend{GL_BLEND, false};
    auto const pass = [&](GLuint program, Target const &from, Target const &to, float across, float up)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, to.texture, 0);
        glBindTexture(GL_TEXTURE_2D, from.texture);
        glViewport(0, 0, to.width, to.height);
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "image"), 0);
        glUniform4f(glGetUniformLocation(program, "place"), -1, -1, 2, 2);
        glUniform2f(glGetUniformLocation(program, "pixel"), across / from.width, up / from.height);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };
    pass(_shrink, _behind, _quarter, 1, 1);
    pass(_shrink, _quarter, _small, 1, 1);
    glUseProgram(_blur);
    glUniform1f(glGetUniformLocation(_blur, "sigma"), std::max(0.5f, radius / (Shrink * Shrink)));
    pass(_blur, _small, _other, 1, 0);
    pass(_blur, _other, _small, 0, 1);

    if (!_tested)
    {
        _tested = true;
        // a surface may be of a format that can not be copied
        _canBlur = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR;
    }
    bindFramebuffer(0);
    return _canBlur;
}

void GlCompositor::drawGlass(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height, Glass glass)
{
    bool const blurred = blurBehind(x, surfaceHeight - y - height, width, height, glass.blur);
    if (!_glass)
        return;
    glViewport(0, 0, surfaceWidth, surfaceHeight);
    glUseProgram(_glass);
    glBindTexture(GL_TEXTURE_2D, _small.texture);
    glUniform1i(glGetUniformLocation(_glass, "image"), 0);
    glUniform4f(glGetUniformLocation(_glass, "color"), 0.11f, 0.11f, 0.12f, blurred ? 0.0f : 1.0f);
    glUniform2f(glGetUniformLocation(_glass, "size"), static_cast<float>(width), static_cast<float>(height));
    glUniform1f(glGetUniformLocation(_glass, "corner"), glass.corner);
    glUniform4f(glGetUniformLocation(_glass, "place"),
                2.0f * x / surfaceWidth - 1.0f,
                1.0f - 2.0f * y / surfaceHeight,
                2.0f * width / surfaceWidth,
                -2.0f * height / surfaceHeight);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void GlCompositor::draw(int surfaceWidth, int surfaceHeight, int x, int y, int width, int height, Glass glass)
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
        glBindSampler(0, 0);
        glVertexAttribDivisor(0, 0);
    }
    bindFramebuffer(0);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, Corners);
    if (glass.blur > 0)
        drawGlass(surfaceWidth, surfaceHeight, x, y, width, height, glass);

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
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // namespace Sonne
