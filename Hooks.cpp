#include "Hooks.hpp"

#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <sys/mman.h>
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

// Since WorldGetSeed is too small, we manually patch it
// Instead of usinf And64InlineHook
static bool patchWorldGetSeed(void *fn, uint32_t seed) // seed <= 0xFFFF
{
    // new instructions
    uint32_t code[2] = {
        0x52800000u | ((seed & 0xFFFFu) << 5), // mov w0, #seed
        0xD65F03C0u                            // ret
    };

    // page size
    auto ps = static_cast<uintptr_t>(getpagesize());

    // calculate page
    auto page = reinterpret_cast<uintptr_t>(fn) & ~(ps - 1);

    // allow read, write and execute
    if (mprotect(reinterpret_cast<void *>(page), ps * 2, PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return false;

    // copy the code into the fn (replace original insttuctions)
    std::memcpy(fn, code, sizeof code);
    __builtin___clear_cache(reinterpret_cast<char *>(fn),
                            reinterpret_cast<char *>(fn) + sizeof code);

    // remove write permission
    mprotect(reinterpret_cast<void *>(page), ps * 2, PROT_READ | PROT_EXEC);
    return true;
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

    void *pmWorldGetSeed = reinterpret_cast<void *>(elf.getSym("WorldGetSeed"));
    if (pmWorldGetSeed)
        patchWorldGetSeed(pmWorldGetSeed, 10000);

    return true;
}

} // namespace Sonne
