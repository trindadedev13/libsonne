#pragma once

#include <vulkui/vulkui.h>

#include "Process.hpp"
#include "Scanner.hpp"

namespace Sonne
{

/**
 * The scanner drawn with VulkUI: fills the whole surface with a panel.
 * It knows nothing about Android nor about the game.
 */
class ScannerPanel
{
public:
    static constexpr float WidthDp = 360.0f;
    static constexpr float HeightDp = 600.0f;
    static constexpr float HeaderDp = 48.0f; // dragging from here moves the panel

    explicit ScannerPanel(Process &process);

    // Between vulkui_begin() and vulkui_end().
    void draw(VulkUI *);

private:
    void drawScan(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawResults(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawSaved(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawStatus(VulkUI *, VulkUIRect area, Scanner::State const &);

    Process &_process;
    char _text[96] = "0";
    int _kind = Scanner::KindSigned;
    int _size = 2; // index of Scanner::Sizes
    int _tab = 0;
};

} // namespace Sonne
