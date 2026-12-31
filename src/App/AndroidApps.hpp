#pragma once

#include <jni.h>
#include <string>

#include "Apps.hpp"

struct ANativeActivity;

namespace Sonne
{

// Brings to the front the app of a process, as a tap on its icon would. False if it has no screen.
bool launchApp(ANativeActivity *, std::string const &process);

// Asks the PackageManager. It has to live until the program ends.
class AndroidApps : public AppSource
{
public:
    // From a thread that is attached to Java. The activity may end before this.
    explicit AndroidApps(ANativeActivity const *);

    AppInfo info(std::string const &package) override;
    std::vector<std::uint8_t> icon(std::string const &package) override;

private:
    JavaVM *_vm = nullptr;
    jobject _manager = nullptr; // null: there is nothing to ask
};

} // namespace Sonne
