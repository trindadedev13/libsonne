#pragma once

#include <optional>
#include <vulkui/vulkui.h>

#include "Keypad.hpp"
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
    static constexpr float WidthDp = 292.0f;
    static constexpr float HeightDp = 276.0f;
    static constexpr float HeaderDp = 28.0f; // dragging from here moves the panel

    // The keypad is opened here, but has to be shown by who has the windows.
    ScannerPanel(Process &process, Keypad &keypad);
    ~ScannerPanel();

    ScannerPanel(ScannerPanel const &) = delete;
    ScannerPanel &operator=(ScannerPanel const &) = delete;

    // Between vulkui_begin() and vulkui_end(). There is space for a button at each side of the title.
    // isBlurred: see VulkUIExt::drawWindow()
    void draw(VulkUI *, char const *title, bool isBlurred = false);

    // The keypad is open for a text of this panel.
    bool isTyping() const;
    void stopTyping();

private:
    void drawContent(VulkUI *, VulkUIRect all);
    void drawRail(VulkUI *, VulkUIRect area, Scanner::State const &);
    // A text with a number: a tap on it opens the keypad.
    void drawValue(VulkUI *, VulkUIID id, VulkUIRect place, char *text, std::size_t size, int kind, bool enabled);

    // One address of a list: its value, a button to edit it and another one. The saved ones also
    // have a box to freeze them. Returns true if the other button was clicked.
    bool drawEntry(VulkUI *, VulkUIID id, VulkUIRect row, Scanner::Entry const &, bool isSaved);
    void edit(Scanner::Entry const &, bool isSaved);
    void stopEditing();

    void drawScan(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawResults(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawSaved(VulkUI *, VulkUIRect area, Scanner::State const &);
    // Finds the fixed addresses that lead to a saved one.
    void drawFixed(VulkUI *, VulkUIRect area, Scanner::State const &);
    void drawBases(VulkUI *, VulkUIRect area, Scanner::State const &);
    void refreshLibraries(VulkUI *);
    void drawEditor(VulkUI *, VulkUIRect area);
    void drawStatus(VulkUI *, VulkUIRect area, Scanner::State const &);

    Process &_process;
    Keypad &_keypad;
    char _text[96] = "0";
    int _type = Scanner::DefaultType; // index of Scanner::Types
    int _page = 0;
    int _changes = 0; // of Scanner::State

    std::optional<Scanner::Entry> _editing; // instead of the lists
    bool _editingSaved = false;
    char _newText[96] = "";

    std::optional<Scanner::Entry> _base; // the saved one that the fixed ones have to lead to
    bool _choosingBase = false;
    double _searched = 0; // when, for the libraries of the fixed ones
};

} // namespace Sonne
