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
#include "Games/ProceduralMap.hpp"

namespace Sonne
{

static void scanThread(Process &process, ILogger &logger)
{
    // example:
    // double piAsDouble = 3.14159265358979323846;

    for (;;)
    {
        sleep(10);
        logger.i("scanning...");

        // example:
        // auto foundDoubleAddrs = process.scanOnce(piAsDouble, 8);
        // for (auto addr : foundDoubleAddrs)
            // if (process.writeAt<double>(addr, 0.0))
                // logger.i("writed double at 0x", addr);
    }
}


static void libDependentThread(Process &process, ILogger &logger)
{
    if constexpr (Config::external)
    {
        // wait's Config::libName load
        if (!process.waitLibLoad())
        {
            logger.e("timeout: {} didn't loaded", Config::libName);
            return;
        }
    }

    if constexpr (Config::patchesEnable)
    {
        // only patch seeds on procedural map
        if (Config::pkgName == PROCEDURALMAP_PKGNAME)
            ProceduralMap::patchSeeds(process, logger);
    }

    if constexpr (Config::hooksEnable)
    {
        if (!Hooks::apply(process, logger))
            logger.e("could not apply Raylib hooks");
    }
}

} // namespace Sonne

_Constructor(void)
{
    auto &logger = Sonne::getGlobalLogger();
    auto procName = Sonne::getProcessName();
    logger.i("procName=", procName);
    if (procName != "/system/bin/app_process64" &&
        procName != Sonne::Config::pkgName)
        return;

    auto pid = getpid();
    logger.i(std::format(
        "Monitor started (pid={}, procName={})", pid, Sonne::getProcessName(std::to_string(pid))));

    auto &process = Sonne::Process::getSelf(logger);
    // LibDependent thread
    std::thread{Sonne::libDependentThread, std::ref(process), std::ref(logger)}.detach();

    // Scanner thread (only if enable)
    if constexpr (Sonne::Config::scanEnable)
    {
        std::thread{Sonne::scanThread, std::ref(process), std::ref(logger)}.detach();
    }
}
