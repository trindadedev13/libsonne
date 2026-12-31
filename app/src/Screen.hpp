#pragma once

#include <string>
#include <vulkui/vulkui.h>

#include "Target.hpp"

namespace Sonne
{

// The whole screen of the app: the processes, to choose one. The scanner floats over its app.
class Screen
{
public:
    explicit Screen(Target &target)
        : _target{target},
          _messagesSeen{target.state().messages}
    {
    }

    // Returns true when the process that was clicked is attached.
    bool draw(VulkUI *);
    // Shows it at the bottom for a while.
    void say(std::string message);

private:
    void drawApps(VulkUI *, VulkUIRect area, Target::State const &);
    void drawNoApps(VulkUI *, VulkUIRect area, Target::State const &);

    Target &_target;
    char _search[96]{};
    bool _attaching = false;
    int _messagesSeen;
    std::string _message; // empty: none
};

} // namespace Sonne
