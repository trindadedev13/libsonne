#include "Hooks.hpp"

#include "Logger.hpp"
#include "Process.hpp"

namespace Sonne::Hooks
{

static bool uiHooksInstalled = false;

bool applyUi(Process &process, ILogger &logger)
{
    bool const eglOk = installEglHooks(process, logger);
    bool const androidOk = installAndroidHooks(process, logger);

    uiHooksInstalled = eglOk && androidOk;
    return uiHooksInstalled;
}

bool apply(Process &process, ILogger &logger)
{
    if (!uiHooksInstalled)
        applyUi(process, logger);

    return true;
}

} // namespace Sonne::Hooks
