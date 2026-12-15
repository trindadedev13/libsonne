#include <android/log.h>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <string>
#include <thread>
#include <unistd.h>

#include "Annotations.hpp"
#include "Config.hpp"
#include "Hooks.hpp"
#include "Logger.hpp"
#include "Patcher.hpp"
#include "Process.hpp"
#include "State.hpp"

namespace Sonne
{

static void inspectThread(void)
{
    auto &process = State::getInstance().getSelfProcess();
    auto &logger = State::getInstance().getLogger();
    double piAsDouble = 3.14159265358979323846;
    float piAsFloat = 3.14159265f;
    unsigned int seed = 12345;

    for (;;)
    {
        sleep(10);
        logger.i("scanning...");

        auto foundDoubleAddrs = process.scanOnce(piAsDouble, 8);
        for (auto addr : foundDoubleAddrs)
            if (process.writeAt<double>(addr, 0.0))
                logger.i("writed double at 0x", addr);

        auto foundFloatAddrs = process.scanOnce(piAsFloat, 4);
        for (auto addr : foundFloatAddrs)
            if (process.writeAt<float>(addr, 0.f))
                logger.i("writed float at 0x", addr);

        auto foundSeedAddrs = process.scanOnce(seed);
        for (auto addr : foundSeedAddrs)
            if (process.writeAt<unsigned int>(addr, 55555))
                logger.i("writed uint at 0x", addr);
    }
}

static void libDependentThread(void)
{
    auto &logger = State::getInstance().getLogger();
    auto &selfProc = State::getInstance().getSelfProcess();

    if constexpr (Config::external)
    {
        // wait's Config::libName load
        if (!selfProc.waitLibLoad())
        {
            logger.e("timeout: {} didn't loaded", Config::libName);
            return;
        }
    }

    if constexpr (Config::patchesEnable)
    {
        patchSeeds();
    }

    if constexpr (Sonne::Config::hooksEnable)
    {
        auto &hookState = State::getInstance().getHookState();
        if (!hookState.apply())
        {
            logger.e("could not apply hooks");
            return;
        }
    }
}

} // namespace Sonne

_Constructor(void)
{
    auto &logger = Sonne::State::getInstance().getLogger();
    auto procName = Sonne::getProcessName();
    logger.i("procName=", procName);
    if (procName != "/system/bin/app_process64" && procName != Sonne::Config::pkgName)
    {
        logger.i("skipping procName=", procName);
        return;
    }

    auto pid = getpid();
    logger.i(std::format(
        "Monitor started (pid={}, procName={})", pid, Sonne::getProcessName(std::to_string(pid))));

    if constexpr (Sonne::Config::scanEnable)
    {
        std::thread{Sonne::inspectThread}.detach();
    }

    // LibDependent thread
    std::thread{Sonne::libDependentThread}.detach();
}
