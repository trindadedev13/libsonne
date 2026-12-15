#pragma once

#include <ctime>

#include "Annotations.hpp"
#include "Config.hpp"
#include "Hooks.hpp"
#include "Logger.hpp"
#include "Process.hpp"

namespace Sonne
{

_Singleton
class State
{
    TeeLogStream _teeStream;
    ILogger _logger;
    HookState _hookState;
    Process _self;

    State()
        : _teeStream{"/data/local/tmp/" + Config::targetName + ".log", Config::targetName},
          _logger{_teeStream, Config::targetName, true},
          _self(_logger, "self")
    {
    }

    State(State const &) = delete;
    State &operator=(State const &) = delete;

public:
    ILogger &getLogger(void)
    {
        return _logger;
    }

    HookState &getHookState(void)
    {
        return _hookState;
    }

    Process &getSelfProcess(void)
    {
        return _self;
    }

    static State &getInstance(void)
    {
        static State state{};
        return state;
    }
};

} // namespace Sonne
