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

/**
 * The InputConsumer::consume function return type on my device (SM-A366E)
 *  with android 17 isn't the same as AOSP(status_t aka int), so we need to write the hook function in Assembly.
 *  in my device the @consume implementation uses sret, so the return is at x8
 *  SamsungAndroidInputHook.s fixes it by preserving the x8, see SamsungAndroidInputHook.s.
 * 
 *  those symbols are used by SamsungAndroidInputHook.s, so they need to be extern "C" and hidden
 */
extern "C"
{

// android::InputConsumer::consume trampoline
_Hidden void *gInputConsumerConsumeTrampoline = nullptr;

// called by the assembly stub in SamsungAndroidInputHook.s.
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

// implemented in SamsungAndroidInputHook.s
extern void _asmHookSamsungAndroidInputConsumerConsume();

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
                                      reinterpret_cast<void *>(_asmHookSamsungAndroidInputConsumerConsume),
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
