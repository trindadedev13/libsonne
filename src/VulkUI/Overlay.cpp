// The overlay with VulkUI, that draws with Vulkan, over a game that draws with OpenGL ES.
//
//   UI thread:   ScannerPanel -> Vulkan -> AImageReader -> pending frame
//   game thread: eglSwapBuffers hook -> pending frame -> EGLImage -> GlCompositor
//   input:       InputConsumer hook -> queue of touches -> UI thread
//
// The UI has a thread of its own so that the game never waits for Vulkan. The surface is only as
// large as the panel, and moving it does not need a new frame. The keypad is another window, with
// the same: a thread, a surface and a place.
//
// No thread_local here: MergeLibs can not merge a library with TLS.

#include "Overlay.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <EGL/eglext.h>
#include <android/hardware_buffer.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <pthread.h>
#include <sys/system_properties.h>

#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkui/adaptive.h>
#include <vulkui/vulkan.h>

#include "GlCompositor.hpp"
#include "Keypad.hpp"
#include "ScannerPanel.hpp"
#include "Strings.hpp"

namespace Sonne::Overlay
{

namespace
{

constexpr int MaxFailures = 3;
constexpr uint32_t ThemeColor = 0xFFB300; // Sonne: sun
// the one on the screen, the pending one and the one that is being acquired
constexpr int MaxImages = 3;

struct Size
{
    int width = 0;
    int height = 0;

    bool operator==(Size const &) const = default;
};

// ---- frames ----

using Reader = std::shared_ptr<AImageReader>;

// An image that the UI thread drew. It keeps the reader, whose end would destroy the image.
struct Frame
{
    Frame(Reader imageReader, AImage *readImage, Size imageSize)
        : reader{std::move(imageReader)},
          image{readImage},
          size{imageSize}
    {
    }

    ~Frame()
    {
        AImage_deleteAsync(image, releaseFence); // it closes the fence
    }

    Frame(Frame const &) = delete;
    Frame &operator=(Frame const &) = delete;

    Reader reader;
    AImage *image;
    Size size;
    int releaseFence = -1; // when the GPU stops reading the image
};

Reader makeReader(Size size)
{
    AImageReader *reader = nullptr;
    if (AImageReader_newWithUsage(size.width,
                                  size.height,
                                  AIMAGE_FORMAT_RGBA_8888,
                                  AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
                                  MaxImages,
                                  &reader) != AMEDIA_OK)
        return nullptr;
    return {reader, AImageReader_delete};
}

// The last image that was presented, already finished: this waits for the GPU.
std::unique_ptr<Frame> acquireFrame(Reader const &reader, Size size)
{
    std::unique_ptr<Frame> frame;
    AImage *image = nullptr;
    // it should be there as soon as vkQueuePresentKHR() returns
    for (int tries = 0; tries < 100 && !frame; ++tries)
    {
        if (tries > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        if (AImageReader_acquireNextImage(reader.get(), &image) == AMEDIA_OK)
            frame = std::make_unique<Frame>(reader, image, size);
    }
    return frame;
}

// ---- what the threads share ----

struct Window
{
    Size sizeDp;    // wanted, if it fits
    float headerDp; // dragging from here moves it
    bool visible;

    std::condition_variable changed{}; // for its UI thread
    bool started = false;
    bool redraw = false; // something else changed

    Size size{}; // wanted, in pixels
    std::unique_ptr<Frame> pending{};
    std::vector<VulkUITouch> touches{}; // relative to the window

    // on the screen; without a size it is not there yet
    Size shown{};
    float x = 0;
    float y = 0;
};

struct Shared
{
    std::mutex mutex;
    Size screen;

    // from the back to the front
    Window panel{{static_cast<int>(ScannerPanel::WidthDp), static_cast<int>(ScannerPanel::HeightDp)}, ScannerPanel::HeaderDp, true};
    Window keypad{{static_cast<int>(Keypad::WidthDp), static_cast<int>(Keypad::HeightDp)}, Keypad::HeaderDp, false};
    std::array<Window *, 2> windows{&panel, &keypad};

    // The gesture started on this one: until its end the game gets nothing of it, not even from
    // the other fingers.
    Window *claimed = nullptr;
    // the finger that started it, or -1 if it was already lifted
    int finger = -1;
    bool dragging = false;
    float grabX = 0;
    float grabY = 0;
};

// Never destroyed: the UI thread is still using it when the process ends.
Shared &shared()
{
    static auto *instance = new Shared;
    return *instance;
}

float density()
{
    static float const value = []
    {
        char text[PROP_VALUE_MAX]{};
        int dpi = 0;
        if (__system_property_get("ro.sf.lcd_density", text) > 0)
            dpi = std::atoi(text);
        return static_cast<float>(dpi > 0 ? dpi : 420) / 160.0f;
    }();
    return value;
}

// shared().mutex has to be locked
void keepOnScreen(Shared const &s, Window &w)
{
    w.x = std::clamp(w.x, 0.0f, std::max(0.0f, static_cast<float>(s.screen.width - w.size.width)));
    w.y = std::clamp(w.y, 0.0f, std::max(0.0f, static_cast<float>(s.screen.height - w.size.height)));
}

Keypad &keypad()
{
    static auto *instance = new Keypad;
    return *instance;
}

// After something was typed, or the keypad was opened or closed. In any UI thread.
void updateKeypad()
{
    bool const open = keypad().isOpen();
    auto &s = shared();
    std::lock_guard lock{s.mutex};
    auto &panel = s.panel;
    auto &keys = s.keypad;
    if (open && !keys.visible)
    {
        // next to the panel, or under it: where it fits
        float const gap = 8 * density();
        float const right = panel.x + panel.size.width + gap;
        float const left = panel.x - keys.size.width - gap;
        if (right + keys.size.width <= s.screen.width || left >= 0)
        {
            keys.x = right + keys.size.width <= s.screen.width ? right : left;
            keys.y = panel.y;
        }
        else
        {
            float const under = panel.y + panel.size.height + gap;
            keys.x = panel.x;
            keys.y = under + keys.size.height <= s.screen.height ? under : panel.y - keys.size.height - gap;
        }
        keepOnScreen(s, keys);
    }
    keys.visible = open;
    if (!open)
        keys.shown = {};
    for (auto *window : s.windows)
    {
        window->redraw = true;
        window->changed.notify_one();
    }
}

// ---- UI thread ----

std::vector<char> readFont()
{
    // plain TrueType, the only thing VulkUI reads
    for (auto const *path : {"/system/fonts/Roboto-Regular.ttf",
                             "/system/fonts/RobotoStatic-Regular.ttf",
                             "/system/fonts/DroidSans.ttf"})
    {
        std::ifstream file{path, std::ios::binary};
        std::vector<char> data{std::istreambuf_iterator<char>{file}, {}};
        if (!data.empty())
            return data;
    }
    return {};
}

VkResult createSurface(VkInstance instance,
                       PFN_vkGetInstanceProcAddr getProc,
                       void *window,
                       VkSurfaceKHR *surface)
{
    auto const create = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
        getProc(instance, "vkCreateAndroidSurfaceKHR"));
    if (!create)
        return VK_ERROR_EXTENSION_NOT_PRESENT;

    VkAndroidSurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    info.window = static_cast<ANativeWindow *>(window);
    return create(instance, &info, nullptr, surface);
}

struct DestroyUi
{
    void operator()(VulkUI *ui) const
    {
        vulkui_destroy(ui);
    }
};

class Ui
{
public:
    // draw: what is in the window, in all of it
    Ui(Window &window, ILogger &logger, std::function<void(VulkUI *)> draw)
        : _window{window},
          _logger{logger},
          _draw{std::move(draw)}
    {
    }

    void run()
    {
        auto const font = readFont();
        VulkUIConfig config{};
        config.font = font.data();
        config.font_size = font.size();
        config.density = density();
        _ui.reset(font.empty() ? nullptr : vulkui_create(&config));
        if (!_ui)
        {
            _logger.e("VulkUI: no usable font in /system/fonts");
            return;
        }

        while (_failures < MaxFailures)
        {
            auto const [wanted, touches] = waitForWork();
            if (wanted != _size && !attach(wanted))
            {
                fail();
                continue;
            }
            for (auto const &touch : touches)
                describe(&touch);
            // also after a finger is lifted, so that nothing stays pressed
            describe(nullptr);
            if (!present())
                fail();
            if (int const revision = keypad().revision(); revision != _revision)
            {
                _revision = revision;
                updateKeypad();
            }
        }

        _logger.e("VulkUI: giving up, there will be no overlay");
        detach();
        std::lock_guard lock{shared().mutex};
        _window.pending.reset();
        _window.shown = {}; // the game gets all the touches
        _window.visible = false;
    }

private:
    // Until there is something new to draw and the last frame was taken: the game sets the pace.
    std::pair<Size, std::vector<VulkUITouch>> waitForWork()
    {
        auto &w = _window;
        std::unique_lock lock{shared().mutex};
        auto const news = [&]
        {
            return !w.touches.empty() || w.size != _size || w.redraw;
        };
        if (_wait < 0)
            w.changed.wait(lock, news);
        else
            w.changed.wait_for(lock, std::chrono::duration<float>{_wait}, news);
        w.changed.wait(lock, [&]
                       { return !w.pending; });
        w.redraw = false;
        return {w.size, std::exchange(w.touches, {})};
    }

    void detach()
    {
        vulkui_detach(_ui.get()); // before the reader, that has its window
        _reader.reset();
        _size = {};
    }

    bool attach(Size size)
    {
        detach();
        _reader = makeReader(size);
        ANativeWindow *window = nullptr;
        if (!_reader || AImageReader_getWindow(_reader.get(), &window) != AMEDIA_OK)
        {
            _logger.e("VulkUI: could not create the AImageReader");
            return false;
        }

        VulkUISurface surface{};
        surface.extension = VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
        surface.create = createSurface;
        surface.arg = window;
        surface.width = static_cast<uint32_t>(size.width);
        surface.height = static_cast<uint32_t>(size.height);
        surface.sized = true;
        surface.transparent = true;
        if (!vulkui_attach(_ui.get(), &surface))
        {
            _logger.e(std::format("VulkUI: {}", vulkui_error(_ui.get())));
            return false;
        }
        _size = size;
        _logger.i(std::format("VulkUI: ready, {}x{}", size.width, size.height));
        return true;
    }

    void describe(VulkUITouch const *touch)
    {
        VulkUIFrame frame{};
        frame.width = static_cast<float>(_size.width);
        frame.height = static_cast<float>(_size.height);
        frame.dark = true;
        frame.time = std::chrono::duration<double>{
            std::chrono::steady_clock::now().time_since_epoch()}
                         .count();
        frame.touch = touch;
        vulkui_begin(_ui.get(), &frame);
        VulkUIAdaptive look{};
        look.appearance = VULKUI_ALWAYS_DARK;
        look.accent = ThemeColor;
        vulkui_adaptive(_ui.get(), &look);
        _draw(_ui.get());
        vulkui_end(_ui.get());
        _wait = vulkui_wait(_ui.get());
    }

    bool present()
    {
        auto result = vulkui_present(_ui.get());
        for (int tries = 0; result == VULKUI_RETRY && tries < 3; ++tries)
        {
            describe(nullptr);
            result = vulkui_present(_ui.get());
        }
        if (result != VULKUI_OK)
        {
            _logger.e(std::format("VulkUI: could not present: {}", vulkui_error(_ui.get())));
            return false;
        }

        auto frame = acquireFrame(_reader, _size);
        if (!frame)
        {
            _logger.e("VulkUI: the frame did not get to the AImageReader");
            return false;
        }
        _failures = 0;
        std::lock_guard lock{shared().mutex};
        _window.pending = std::move(frame);
        return true;
    }

    void fail()
    {
        ++_failures;
        detach(); // so it attaches again
        _wait = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds{200});
    }

    Window &_window;
    ILogger &_logger;
    std::function<void(VulkUI *)> _draw;
    int _revision = 0; // of the keypad
    std::unique_ptr<VulkUI, DestroyUi> _ui;
    Reader _reader;
    Size _size;
    float _wait = -1; // seconds, as vulkui_wait()
    int _failures = 0;
};

// ---- game thread ----

struct EglFunctions
{
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC getNativeClientBuffer;
    PFNEGLCREATEIMAGEKHRPROC createImage;
    PFNEGLDESTROYIMAGEKHRPROC destroyImage;
    // optional
    PFNEGLCREATESYNCKHRPROC createSync;
    PFNEGLDESTROYSYNCKHRPROC destroySync;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC dupNativeFence;

    EglFunctions()
    {
        load(getNativeClientBuffer, "eglGetNativeClientBufferANDROID");
        load(createImage, "eglCreateImageKHR");
        load(destroyImage, "eglDestroyImageKHR");
        load(createSync, "eglCreateSyncKHR");
        load(destroySync, "eglDestroySyncKHR");
        load(dupNativeFence, "eglDupNativeFenceFDANDROID");
    }

    bool valid() const
    {
        return getNativeClientBuffer && createImage && destroyImage;
    }

    // A fence for all that was asked to the GPU until now, or -1 if there is nothing to wait for.
    int fence(EGLDisplay display) const
    {
        if (createSync && destroySync && dupNativeFence)
        {
            auto const sync = createSync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, nullptr);
            if (sync != EGL_NO_SYNC_KHR)
            {
                glFlush(); // the fence does not exist before it
                int const fd = dupNativeFence(display, sync);
                destroySync(display, sync);
                if (fd >= 0)
                    return fd;
            }
        }
        glFinish();
        return -1;
    }

private:
    template <typename Fn>
    static void load(Fn &function, char const *name)
    {
        function = reinterpret_cast<Fn>(eglGetProcAddress(name));
    }
};

class Screen
{
public:
    void render(Process &process, ILogger &logger, EGLDisplay display, EGLSurface surface)
    {
        std::lock_guard lock{_mutex};
        if (_failed)
            return;

        auto const context = eglGetCurrentContext();
        EGLint version = 0;
        Size screen;
        if (context == EGL_NO_CONTEXT ||
            !eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION, &version) || version < 2 ||
            !eglQuerySurface(display, surface, EGL_WIDTH, &screen.width) ||
            !eglQuerySurface(display, surface, EGL_HEIGHT, &screen.height) ||
            screen.width <= 0 || screen.height <= 0)
            return;

        if (!_egl.valid())
            return fail(logger, "this EGL can not read an AHardwareBuffer");

        resize(screen);
        for (std::size_t i = 0; i < _layers.size(); ++i)
        {
            auto &layer = _layers[i];
            auto &window = *shared().windows[i];
            bool visible = false;
            auto fresh = update(process, logger, window, visible);
            if (!visible)
                continue;
            if (!layer.compositor.begin(context, version >= 3))
                return fail(logger, "could not build the shaders");
            if (fresh && !show(display, layer, std::move(fresh)))
                return fail(logger, "eglCreateImageKHR failed");
            if (!layer.frame)
                continue;

            int x = 0;
            int y = 0;
            auto const size = layer.frame->size;
            {
                std::lock_guard sharedLock{shared().mutex};
                if (window.visible)
                    window.shown = size;
                x = static_cast<int>(std::lround(window.x));
                y = static_cast<int>(std::lround(window.y));
            }
            layer.compositor.draw(screen.width, screen.height, x, y, size.width, size.height);
        }
    }

private:
    // What is on the screen of a window.
    struct Layer
    {
        GlCompositor compositor;
        EGLImageKHR image = EGL_NO_IMAGE_KHR;
        std::unique_ptr<Frame> frame;
    };

    // Tells the UI threads the size of the screen.
    void resize(Size screen)
    {
        auto &s = shared();
        std::lock_guard lock{s.mutex};
        if (screen == s.screen)
            return;
        bool const first = s.screen == Size{};
        s.screen = screen;
        if (first)
        {
            s.panel.x = screen.width * 0.04f;
            s.panel.y = screen.height * 0.04f;
        }
        for (auto *window : s.windows)
        {
            auto const fit = [](int dp, int most)
            {
                return std::max(1, static_cast<int>(std::min(dp * density(), most * 0.92f)));
            };
            window->size = {fit(window->sizeDp.width, screen.width), fit(window->sizeDp.height, screen.height)};
            keepOnScreen(s, *window);
            window->changed.notify_one();
        }
    }

    // Starts the thread of a window the first time that it is seen, and takes its last frame.
    std::unique_ptr<Frame> update(Process &process, ILogger &logger, Window &window, bool &visible)
    {
        auto &s = shared();
        std::unique_ptr<Frame> frame;
        {
            std::lock_guard lock{s.mutex};
            visible = window.visible;
            if (!visible)
                return nullptr;
            frame = std::move(window.pending);
            if (!window.started)
            {
                window.started = true;
                std::thread{[&process, &logger, &window, isKeypad = &window == &s.keypad]
                            {
                                pthread_setname_np(pthread_self(), isKeypad ? "sonne-keypad" : "sonne-ui");
                                if (isKeypad)
                                    Ui{window, logger, drawKeypad}.run();
                                else
                                    runPanel(process, logger, window);
                            }}
                    .detach();
            }
        }
        window.changed.notify_one();
        return frame;
    }

    static void drawKeypad(VulkUI *ui)
    {
        auto const *frame = vulkui_current_frame(ui);
        keypad().draw(ui, {0, 0, frame->width, frame->height});
    }

    static void runPanel(Process &process, ILogger &logger, Window &window)
    {
        // in the folder of the game: this is running as it
        auto const name = process.getName();
        Scanner::reset([]
                       { return true; },
                       "/data/data/" + name.substr(0, name.find(':')) + "/sonne.fixed");
        ScannerPanel panel{process, keypad()};
        Ui{window,
           logger,
           [&](VulkUI *ui)
           {
               panel.draw(ui, Str::WindowTitle);
           }}
            .run();
    }

    bool show(EGLDisplay display, Layer &layer, std::unique_ptr<Frame> frame)
    {
        AHardwareBuffer *buffer = nullptr;
        EGLint const attributes[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
        if (AImage_getHardwareBuffer(frame->image, &buffer) != AMEDIA_OK)
            return false;
        auto const image = _egl.createImage(display,
                                            EGL_NO_CONTEXT,
                                            EGL_NATIVE_BUFFER_ANDROID,
                                            _egl.getNativeClientBuffer(buffer),
                                            attributes);
        if (image == EGL_NO_IMAGE_KHR)
            return false;

        // Vulkan draws on the old one again once the GPU finishes the last frame that shows it
        if (layer.frame)
            layer.frame->releaseFence = _egl.fence(display);
        layer.compositor.setImage(image);
        if (layer.image != EGL_NO_IMAGE_KHR)
            _egl.destroyImage(display, layer.image);
        layer.image = image;
        layer.frame = std::move(frame);
        return true;
    }

    void fail(ILogger &logger, char const *reason)
    {
        logger.e(std::format("VulkUI: {}", reason));
        _failed = true;
        auto &s = shared();
        std::lock_guard lock{s.mutex};
        for (auto *window : s.windows)
            window->shown = {};
    }

    std::mutex _mutex; // more than one thread may have a surface
    EglFunctions _egl;
    std::array<Layer, 2> _layers; // as Shared::windows
    bool _failed = false;
};

// ---- input ----

void push(Window &w, VulkUITouch const &touch)
{
    // of a drag, only where the finger is now matters
    if (!w.touches.empty() && touch.down && !touch.pressed)
    {
        auto &last = w.touches.back();
        if (last.down && !last.pressed)
        {
            last = touch;
            return;
        }
    }
    w.touches.push_back(touch);
    w.changed.notify_one();
}

std::optional<std::size_t> findPointer(AInputEvent const *event, int id)
{
    auto const count = AMotionEvent_getPointerCount(event);
    for (std::size_t i = 0; i < count; ++i)
        if (AMotionEvent_getPointerId(event, i) == id)
            return i;
    return std::nullopt;
}

} // namespace

void render(Process &process, ILogger &logger, EGLDisplay display, EGLSurface surface)
{
    static auto *screen = new Screen; // as shared()
    screen->render(process, logger, display, surface);
}

bool processInputEvent(AInputEvent *event)
{
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION)
        return false;

    auto const packed = AMotionEvent_getAction(event);
    auto const action = packed & AMOTION_EVENT_ACTION_MASK;
    auto &s = shared();
    std::lock_guard lock{s.mutex};
    VulkUITouch touch{};

    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        s.finger = -1;
        s.claimed = nullptr;
        for (auto *window : s.windows)
        {
            float const x = AMotionEvent_getX(event, 0) - window->x;
            float const y = AMotionEvent_getY(event, 0) - window->y;
            if (x < 0 || y < 0 || x >= window->shown.width || y >= window->shown.height)
                continue;
            // the last one is over the others
            s.claimed = window;
            touch.x = x;
            touch.y = y;
        }
        if (!s.claimed)
            return false;

        s.finger = AMotionEvent_getPointerId(event, 0);
        s.dragging = touch.y < s.claimed->headerDp * density();
        s.grabX = touch.x;
        s.grabY = touch.y;
        if (s.dragging)
            return true;
        touch.down = touch.pressed = true;
        push(*s.claimed, touch);
        return true;
    }

    auto *const window = s.claimed;
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
        s.claimed = nullptr;
    if (!window || s.finger < 0)
        return window != nullptr;

    auto const pointer = findPointer(event, s.finger);
    if (action == AMOTION_EVENT_ACTION_MOVE && pointer)
    {
        float const x = AMotionEvent_getX(event, *pointer);
        float const y = AMotionEvent_getY(event, *pointer);
        if (s.dragging)
        {
            window->x = x - s.grabX;
            window->y = y - s.grabY;
            keepOnScreen(s, *window);
            return true;
        }
        touch.x = x - window->x;
        touch.y = y - window->y;
        touch.down = true;
    }
    else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_POINTER_UP)
    {
        auto const index = static_cast<std::size_t>(
            (packed & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
            AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
        if (pointer != index) // another finger
            return true;
        s.finger = -1;
        touch.x = AMotionEvent_getX(event, index) - window->x;
        touch.y = AMotionEvent_getY(event, index) - window->y;
        touch.released = true;
    }
    else if (action == AMOTION_EVENT_ACTION_CANCEL)
    {
        s.finger = -1;
        touch.cancelled = true;
    }
    else
    {
        return true;
    }

    if (!s.dragging)
        push(*window, touch);
    return true;
}

} // namespace Sonne::Overlay
