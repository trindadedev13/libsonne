#pragma once

#include <map>
#include <string>
#include <vector>
#include <vulkui/vulkui.h>

#include "Apps.hpp"
#include "Target.hpp"

namespace Sonne
{

// The whole screen of the app: the processes, to choose one. The scanner floats over its app.
class Screen
{
public:
    Screen(Target &target, Apps &apps)
        : _target{target},
          _apps{apps},
          _messagesSeen{target.state().messages}
    {
    }

    // Returns true when the process that was clicked is attached.
    bool draw(VulkUI *);
    // Shows it at the bottom for a while.
    void say(std::string message);

private:
    // What goes in the page: they add to its column.
    void drawApps(VulkUI *, VulkUIColumn *, Target::State const &);
    void drawNoApps(VulkUI *, VulkUIColumn *, Target::State const &);
    void drawGroup(VulkUI *, VulkUIColumn *, std::vector<RunningApp const *> const &, Target::State const &);
    void drawApp(VulkUI *, VulkUIRect place, bool isFirst, bool isLast, RunningApp const &, Target::State const &);
    void drawIcon(VulkUI *, VulkUIRect place, std::string const &package);

    Target &_target;
    Apps &_apps;
    std::map<std::string, VulkUIImage> _icons; // by package; 0: it has none
    char _search[96]{};
    bool _attaching = false;
    bool _refreshing = false;     // this screen asked for the list
    bool _showBackground = false; // the processes without a screen
    int _messagesSeen;
    std::string _message; // empty: none
};

} // namespace Sonne
