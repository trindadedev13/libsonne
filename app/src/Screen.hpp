#pragma once

#include <vulkui/vulkui.h>

#include "Target.hpp"
#include "VulkUI/ScannerPanel.hpp"

namespace Sonne
{

// The whole screen of the app: the processes and, after one is chosen, the scanner.
class Screen
{
public:
    Screen(Target &target, Process &process)
        : _target{target},
          _panel{process},
          _messagesSeen{target.state().messages}
    {
    }

    // Returns true if the button of the window over the other apps was clicked.
    bool draw(VulkUI *);

private:
    void drawPicker(VulkUI *, VulkUIRect area, Target::State const &);
    void drawApps(VulkUI *, VulkUIRect area, Target::State const &);
    void drawNoApps(VulkUI *, VulkUIRect area, Target::State const &);
    bool drawScanner(VulkUI *, VulkUIRect area, Target::State const &);

    Target &_target;
    ScannerPanel _panel;
    char _search[96]{};
    bool _choosing = true;
    bool _attaching = false;
    double _checked = 0; // when
    int _messagesSeen;
    bool _showsMessage = false;
};

} // namespace Sonne
