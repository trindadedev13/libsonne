#include <EGL/egl.h>
#include <cstdlib>
#include <format>
#include <unistd.h>
#include <Dobby/Dobby.h>

#include "Elf.hpp"
#include "Hooks.hpp"
#include "Overlay.hpp"
#include "Logger.hpp"
#include "Process.hpp"

namespace Sonne::Hooks
{

namespace
{

static struct Trampolines
{
    EGLBoolean (*eglSwapBuffers)(EGLDisplay, EGLSurface) = nullptr;
} gTrampolines;

/**
 * Dobby applies the hook before setting the trampoline
 * so to prevent the Hook of calling null trampoline
 * we wait it get's valid.
 */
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

    Overlay::render(Process::getSelf(logger), logger, display, surface);
    return fn(display, surface);
}

} // namespace

bool installEglHooks(Process &process, ILogger &logger)
{
    bool ok = false;
    void *swapTarget = nullptr;

    Elf libEglElf{process, "libEGL.so"};
    if (libEglElf.valid())
    {
        auto const swapAddress = libEglElf.getSym("eglSwapBuffers");
        if (swapAddress)
            swapTarget = reinterpret_cast<void *>(swapAddress);
    }

    if (swapTarget)
    {
        auto const hookResult = DobbyHook(swapTarget,
                                          reinterpret_cast<void *>(hookEglSwapBuffers),
                                          reinterpret_cast<void **>(&gTrampolines.eglSwapBuffers));
        ok = hookResult == 0 && gTrampolines.eglSwapBuffers != nullptr;
    }

    if (ok)
        logger.i("EGL swap hook installed");
    else
        logger.e("could not install the EGL swap hook");
    return ok;
}

} // namespace Sonne::Hooks
