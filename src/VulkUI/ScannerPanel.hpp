#pragma once

#include <optional>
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

    // Between vulkui_begin() and vulkui_end(). A panel with a title, in all of the surface.
    void draw(VulkUI *);
    // The same without the panel nor the title, for a program that has its own.
    void drawContent(VulkUI *, VulkUIRect all);

private:
    // One address of a list: its value, a button to edit it and another one. The saved ones also
    // have a box to freeze them. Returns true if the other button was clicked.
    bool drawEntry(VulkUI *, VulkUIID id, VulkUIRect row, Scanner::Entry const &, bool isSaved);
    void edit(Scanner::Entry const &, bool isSaved);

    void drawScan(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawResults(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawSaved(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawEditor(VulkUI *, VulkUIRect area);
    void drawStatus(VulkUI *, VulkUIRect area, Scanner::State const &);

    Process &_process;
    char _text[96] = "0";
    int _type = Scanner::DefaultType; // index of Scanner::Types
    int _tab = 0;
    int _changes = 0; // of Scanner::State

    std::optional<Scanner::Entry> _editing; // instead of the lists
    bool _editingSaved = false;
    char _newText[96] = "";
};

} // namespace Sonne
