#include "Hooks.hpp"

#include <dlfcn.h>
#include <memory>
#include <unistd.h>

#include "And64InlineHook.hpp"
#include "Elf.hpp"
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

bool HookState::wait()
{
    // 60s loop
    std::unique_ptr<Library> lib;
    for (auto i = 0; i < 60; i++)
    {
        lib = State::getInstance().getSelfProcess().findLibrary(Config::libName);
        if (lib)
            break;
        sleep(1);
    }
    return lib != nullptr;
}

bool HookState::apply(void)
{
    auto &logger = State::getInstance().getLogger();

    Elf elf{Config::libName};
    if (!elf.valid())
    {
        logger.e("failed to load {} elf", Config::libName);
        return false;
    }

    void *raylibDrawText = reinterpret_cast<void *>(elf.getSym("DrawText"));
    void *raylibDrawTextEx = reinterpret_cast<void *>(elf.getSym("DrawTextEx"));
    void *raylibDrawTextPro = reinterpret_cast<void *>(elf.getSym("DrawTextPro"));

    if (!raylibDrawText || !raylibDrawTextEx || !raylibDrawTextPro)
    {
        logger.e("failed to resolve raylib symbols");
        return false;
    }

    a64HookFunction(
        raylibDrawText, (void *)hookRaylibDrawText, (void **)&trampolines.raylibDrawText);
    a64HookFunction(
        raylibDrawTextEx, (void *)hookRaylibDrawTextEx, (void **)&trampolines.raylibDrawTextEx);
    a64HookFunction(
        raylibDrawTextPro, (void *)hookRaylibDrawTextPro, (void **)&trampolines.raylibDrawTextPro);

    return true;
}

} // namespace Sonne
