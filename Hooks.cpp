#include "Hooks.hpp"

#include <dlfcn.h>
#include <unistd.h>

#include "And64InlineHook.hpp"
#include "Config.hpp"
#include "Logger.hpp"
#include "State.hpp"

namespace Sonne
{

static void hookRaylibDrawText(const char *text, int x, int y, int fontSize, Raylib::Color color)
{
    auto &trampolines = State::getInstance().getHookState().trampolines;
    trampolines.raylibDrawText("by trindadedev", x, y, 30, color);
}

static void hookRaylibDrawTextEx(Raylib::Font font,
                                 const char *text,
                                 Raylib::Vector2 pos,
                                 float fontSize,
                                 float spacing,
                                 Raylib::Color tint)
{
    auto &trampolines = State::getInstance().getHookState().trampolines;
    trampolines.raylibDrawTextEx(font, "by trindadedev", pos, fontSize, spacing, tint);
}

static void hookRaylibDrawTextPro(Raylib::Font font,
                                  const char *text,
                                  Raylib::Vector2 pos,
                                  Raylib::Vector2 origin,
                                  float rotation,
                                  float fontSize,
                                  float spacing,
                                  Raylib::Color tint)
{
    auto &trampolines = State::getInstance().getHookState().trampolines;
    trampolines.raylibDrawTextPro(
        font, "by trindadedev", pos, origin, rotation, fontSize, spacing, tint);
}

bool HookState::loadAddrs()
{
    // 60s loop
    for (auto i = 0; i < 60; i++)
    {
        auto lib = State::getInstance().getSelfProcess().findLibraryAddr("libmain.so");
        if (lib != 0)
        {
            libMainBaseAddr = lib;
            break;
        }
        sleep(1);
    }
    return libMainBaseAddr != 0;
}

namespace Offsets
{

constexpr auto drawText = []
{
    if constexpr (!Config::external)
    {
        return 0x18ef6c;
    }
    return 0x18af6c;
}();

constexpr auto drawTextEx = []
{
    if constexpr (!Config::external)
    {
        return 0x18f12c;
    }
    return 0x18b12c;
}();

constexpr auto drawTextPro = []
{
    if constexpr (!Config::external)
    {
        return 0x18f5fc;
    }
    return 0x18b5fc;
}();

} // namespace Offsets

bool HookState::apply(void)
{
    auto &logger = State::getInstance().getLogger();

    // NOTE: you MUST use HookState#loadAddrs when external is enable.
    // when not external, get the base addr of this library
    if constexpr (!Config::external)
    {
        Dl_info info{};
        if (!dladdr(reinterpret_cast<void *>(&hookRaylibDrawText), &info) || !info.dli_fbase)
        {
            logger.e("dladdr failed: ", dlerror());
            return false;
        }
        libMainBaseAddr = reinterpret_cast<uintptr_t>(info.dli_fbase);
    }

    if (libMainBaseAddr == 0)
    {
        logger.e("libMainBaseAddr is 0");
        return false;
    }

    void *raylibDrawText = reinterpret_cast<void *>(libMainBaseAddr + Offsets::drawText);
    void *raylibDrawTextEx = reinterpret_cast<void *>(libMainBaseAddr + Offsets::drawTextEx);
    void *raylibDrawTextPro = reinterpret_cast<void *>(libMainBaseAddr + Offsets::drawTextPro);

    a64HookFunction(
        raylibDrawText, (void *)hookRaylibDrawText, (void **)&trampolines.raylibDrawText);
    a64HookFunction(
        raylibDrawTextEx, (void *)hookRaylibDrawTextEx, (void **)&trampolines.raylibDrawTextEx);
    a64HookFunction(
        raylibDrawTextPro, (void *)hookRaylibDrawTextPro, (void **)&trampolines.raylibDrawTextPro);

    return true;
}

} // namespace Sonne
