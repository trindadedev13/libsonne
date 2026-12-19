#include <android/input.h>
#include <atomic>
#include <format>
#include <Dobby/Dobby.h>

#include "Annotations.hpp"
#include "Elf.hpp"
#include "Hooks.hpp"
#include "ImGuiOverlay.hpp"
#include "Logger.hpp"
#include "Process.hpp"

// InputConsumer::consume: o tipo de retorno no Android 17 nao bate com o int do AOSP antigo
// (o original escreve o resultado via x8 / sret). Por isso o hook NAO pode ser C++ comum:
// o compilador clobbera x8. O stub em assembly (AndroidInputHook.s):
//   1. preserva x0-x8 e chama o original (trampolim do Dobby);
//   2. guarda x0/x1 (retorno em registrador, se houver);
//   3. depois entrega *event ao ImGui (sonneAfterConsume).
// Os argumentos nao mudam de registrador com sret, entao x5 continua sendo AInputEvent**.
// Zeramos *event antes da chamada: so repassamos evento que o original realmente preencheu.
//
// Estes simbolos sao usados pelo AndroidInputHook.s, por isso extern "C" (sem name mangling)
// e visibilidade hidden (so visiveis dentro da libsonne.so).
extern "C"
{

// android::InputConsumer::consume trampoline
_Hidden void *gInputConsumerConsumeTrampoline = nullptr;

// called by the assembly stub in AndroidInputHook.s.
_Hidden void sonneAfterConsume(AInputEvent **event)
{
    if (!event)
        return;

    AInputEvent *ev = *event;
    if (!ev)
        return;

    // pass to imgui
    Sonne::processImGuiAndroidInputEvent(ev);
}

// implemented in AndroidInputHook.s
extern void _asmHookInputConsumerConsume();

}

namespace Sonne::Hooks
{

bool installAndroidHooks(Process &process, ILogger &logger)
{
    void *inputConsumerConsumeAddr = nullptr;
    Elf libInputElf{process, "libinput.so"};
    if (libInputElf.valid())
    {
        auto const addr = libInputElf.getSym("_ZN7android13InputConsumer7consumeEPNS_"
                                             "26InputEventFactoryInterfaceEblPjPPNS_10InputEventE");
        if (addr)
            inputConsumerConsumeAddr = reinterpret_cast<void *>(addr);
    }

    if (!inputConsumerConsumeAddr)
    {
        logger.e(std::format("InputConsumer::consume symbol not resolved (libinput valid={})",
                             libInputElf.valid()));
        logger.e("could not resolve or hook libinput InputConsumer::consume via Sonne::Elf::getSym "
                 "and DobbyHook");
        return false;
    }

    auto const hookResult = DobbyHook(inputConsumerConsumeAddr,
                                      reinterpret_cast<void *>(_asmHookInputConsumerConsume),
                                      &gInputConsumerConsumeTrampoline);
    bool const ok = hookResult == 0 && gInputConsumerConsumeTrampoline != nullptr;

    logger.i(std::format("InputConsumer::consume: target={} DobbyHook={} trampoline={} slot={}",
                         inputConsumerConsumeAddr,
                         hookResult,
                         gInputConsumerConsumeTrampoline,
                         static_cast<void *>(&gInputConsumerConsumeTrampoline)));
    if (ok)
        logger.i("libinput InputConsumer::consume hook installed; events use "
                 "ImGui_ImplAndroid_HandleInputEvent");
    else
        logger.e("could not resolve or hook libinput InputConsumer::consume via Sonne::Elf::getSym "
                 "and DobbyHook");
    return ok;
}

} // namespace Sonne
