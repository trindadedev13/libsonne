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
    Screen(Target &target, Process &process, Keypad &keypad)
        : _target{target},
          _panel{process, keypad},
          _keypad{keypad},
          _messagesSeen{target.state().messages}
    {
    }

    // Returns true if the button of the window over the other apps was clicked.
    bool draw(VulkUI *);

private:
    void drawPicker(VulkUI *, VulkUIRect area, Target::State const &);
    void drawApps(VulkUI *, VulkUIRect area, Target::State const &);
    void drawNoApps(VulkUI *, VulkUIRect area, Target::State const &);
    // The keypad, that floats over the rest of the screen.
    void drawKeypad(VulkUI *, VulkUIRect area);
    bool drawScanner(VulkUI *, VulkUIRect area, Target::State const &);

    Target &_target;
    ScannerPanel _panel;
    Keypad &_keypad;
    char _search[96]{};
    bool _choosing = true;
    bool _attaching = false;
    float _keypadX = -1; // its place, or less than 0 if it was never moved
    float _keypadY = -1;
    bool _draggingKeypad = false;
    float _grabX = 0;
    float _grabY = 0;
    double _checked = 0; // when
    int _messagesSeen;
    bool _showsMessage = false;
};

} // namespace Sonne
