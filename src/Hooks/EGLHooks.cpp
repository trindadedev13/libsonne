#include <EGL/egl.h>
#include <cstdlib>
#include <format>
#include <unistd.h>
#include <Dobby/Dobby.h>

#include "Elf.hpp"
#include "Hooks.hpp"
#include "ImGuiOverlay.hpp"
#include "Logger.hpp"
#include "Process.hpp"

namespace Sonne::Hooks
{

namespace
{

static struct Trampolines
{
    EGLBoolean (*eglSwapBuffers)(EGLDisplay, EGLSurface) = nullptr;
    EGLSurface (*eglCreateWindowSurface)(EGLDisplay, EGLConfig, EGLNativeWindowType, EGLint const *) = nullptr;
} gTrampolines;

// O Dobby aplica o patch no codigo antes de gravar o ponteiro do trampolim.
// Como os hooks sao instalados numa thread separada com o app ja rodando,
// a thread do jogo pode entrar no hook com o trampolim ainda nulo.
// Espera (ate ~500ms) o ponteiro ficar disponivel em vez de chamar nullptr.
template <class Fn>
Fn waitTrampoline(Fn &slot, char const *name)
{
    for (int i = 0; i < 5000; ++i)
    {
        Fn fn = __atomic_load_n(&slot, __ATOMIC_ACQUIRE);
        if (fn)
            return fn;
        usleep(100);
    }
    getGlobalLogger().e(std::format("trampoline '{}' still null after wait (slot={})",
                                    name,
                                    static_cast<void *>(&slot)));
    return nullptr;
}

EGLBoolean EGLAPIENTRY hookEglSwapBuffers(EGLDisplay display, EGLSurface surface)
{
    auto &logger = getGlobalLogger();
    auto fn = waitTrampoline(gTrampolines.eglSwapBuffers, "eglSwapBuffers");
    if (!fn)
        abort();

    renderImGuiOverlay(Process::getSelf(logger), logger, display, surface);
    return fn(display, surface);
}

EGLSurface EGLAPIENTRY hookEglCreateWindowSurface(EGLDisplay display,
                                                  EGLConfig config,
                                                  EGLNativeWindowType window,
                                                  EGLint const *attributes)
{
    auto fn = waitTrampoline(gTrampolines.eglCreateWindowSurface, "eglCreateWindowSurface");
    if (!fn)
        abort();

    auto const surface = fn(display, config, window, attributes);
    getGlobalLogger().i(std::format("eglCreateWindowSurface hit: window={} surface={}",
                                    static_cast<void *>(window),
                                    static_cast<void *>(surface)));
    if (surface != EGL_NO_SURFACE)
        setImGuiAndroidWindow(reinterpret_cast<ANativeWindow *>(window));
    return surface;
}

} // namespace

bool installEglHooks(Process &process, ILogger &logger)
{
    bool eglSwapOk = false;
    bool eglWindowOk = false;
    void *swapTarget = nullptr;
    void *windowTarget = nullptr;

    Elf libEglElf{process, "libEGL.so"};
    if (libEglElf.valid())
    {
        auto const swapAddress = libEglElf.getSym("eglSwapBuffers");
        if (swapAddress)
            swapTarget = reinterpret_cast<void *>(swapAddress);

        auto const windowAddress = libEglElf.getSym("eglCreateWindowSurface");
        if (windowAddress)
            windowTarget = reinterpret_cast<void *>(windowAddress);
    }

    if (swapTarget)
    {
        auto const hookResult = DobbyHook(swapTarget,
                                          reinterpret_cast<void *>(hookEglSwapBuffers),
                                          reinterpret_cast<void **>(&gTrampolines.eglSwapBuffers));
        eglSwapOk = hookResult == 0 && gTrampolines.eglSwapBuffers != nullptr;
    }

    if (windowTarget)
    {
        auto const hookResult = DobbyHook(windowTarget,
                                          reinterpret_cast<void *>(hookEglCreateWindowSurface),
                                          reinterpret_cast<void **>(&gTrampolines.eglCreateWindowSurface));
        eglWindowOk = hookResult == 0 && gTrampolines.eglCreateWindowSurface != nullptr;
    }

    bool const ok = eglSwapOk && eglWindowOk;
    if (ok)
        logger.i("EGL swap and window-surface hooks installed");
    else
        logger.e("could not install EGL swap/window-surface hooks");
    return ok;
}

} // namespace Sonne::Hooks
