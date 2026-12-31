#pragma once

#include <string>

struct ANativeActivity;

namespace Sonne
{

// Brings to the front the app of a process, as a tap on its icon would. False if it has no screen.
bool launchApp(ANativeActivity *, std::string const &process);

} // namespace Sonne
