#include "ScannerPanel.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <string>
#include <vulkui/adaptive.h>

#include "VulkUIExt.hpp"
#include "Strings.hpp"

namespace Sonne
{

namespace
{

enum Id : VulkUIID
{
    IdRail = 1, // one for each page
    IdScanPage = 10,
    IdResultList,
    IdSavedList,
    IdValue,
    IdNewValue,
    IdNewScan,
    IdFilter,
    IdSaveAll,
    IdScanBar,
    IdResultBar,
    IdSavedBar,
    IdRemoveAll,
    IdEditPage,
    IdEditBar,
    IdWrite,
    IdCancel,
    IdBase,
    IdOffset,
    IdAddPointer,
    IdLibrary,
    IdFixedPage,
    IdFixedBar,
    IdAdd,
    IdLibraryList,
    IdLibraryBar,
    IdLibraryCancel,
    IdType = 100,     // one for each
    IdEditType = 200, // the same
    IdFixedType = 300,
    IdPointers = 400, // two for each one
    IdLibraries = 0x8000, // one for each
    IdResults = 0x10000, // three for each row on the screen, by its index
    IdSaved = 0x40000000
};

constexpr std::size_t MaxResults = 150;
constexpr float RowDp = 38.0f;
constexpr float RailDp = 52.0f;
constexpr float ButtonDp = 30.0f;
constexpr float ValueRefresh = 0.25f; // seconds: the values may change by themselves
constexpr double LibraryRefresh = 1.0; // the game may still be loading them
constexpr float ScanRefresh = 0.1f;   // the scan ends in another thread

// Changes selected, an index of Scanner::Types.
void chooseType(VulkUI *ui, VulkUIID id, VulkUIColumn &page, int &selected, bool enabled)
{
    // the signed ones, the unsigned ones and the others
    static constexpr int Rows[][2] = {{0, 4}, {4, 4}, {8, 2}};

    float const gap = vulkui_dp(ui, 3);
    float const height = vulkui_dp(ui, 26);
    auto const all = vulkui_next(&page, 3 * height + 2 * gap);
    float y = all.y;
    for (auto const &[first, count] : Rows)
    {
        for (int i = 0; i < count; ++i)
        {
            int const type = first + i;
            if (VulkUIExt::button(ui,
                              id + static_cast<VulkUIID>(type),
                              vulkui_split({all.x, y, all.w, height}, i, count, gap),
                              {.label = Scanner::Types[static_cast<std::size_t>(type)].name,
                               .look = type == selected ? VulkUIExt::Look::Filled : VulkUIExt::Look::Tonal,
                               .disabled = !enabled}))
            {
                selected = type;
                vulkui_animate(ui);
            }
        }
        y += height + gap;
    }
}

void showError(VulkUI *ui, VulkUIColumn &page, std::string const &error)
{
    float const height = vulkui_paragraph_height(ui, VULKUI_BODY_SMALL, page.w, error.c_str());
    auto const place = vulkui_next(&page, height);
    vulkui_paragraph(ui, VULKUI_BODY_SMALL, place.x, place.y, place.w, vulkui_theme(ui)->error, error.c_str());
}

void scrollbar(VulkUI *ui, VulkUIID id, VulkUIRect area, VulkUIID list)
{
    float const width = vulkui_dp(ui, 8);
    // in the margin, at the right of what is in the list
    vulkui_scrollbar(ui, id, {area.x + area.w + width / 2, area.y, width, area.h}, list);
}

/**
 * A list of rows of the same height that only draws the ones on the screen:
 * there may be a lot of addresses.
 *
 * @drawRows: gets the first one, how many, and a function with the place of each one
 */
template <typename Fn>
void rows(VulkUI *ui,
          VulkUIID id,
          VulkUIID bar,
          VulkUIRect area,
          std::size_t count,
          float height,
          Fn drawRows)
{
    auto list = vulkui_scroll_begin(ui, id, area, 0);
    auto const top = list.y;
    auto const first = static_cast<std::size_t>(std::max(0.0f, (area.y - top) / height));
    if (first < count)
    {
        auto const fit = static_cast<std::size_t>(area.h / height) + 2;
        drawRows(first,
                 std::min(fit, count - first),
                 [&](std::size_t row)
                 {
                     return VulkUIRect{list.x, top + static_cast<float>(row) * height, list.w, height};
                 });
    }
    list.y = top + static_cast<float>(count) * height;
    vulkui_scroll_end(ui, id, &list);
    scrollbar(ui, bar, area, id);
}

} // namespace

ScannerPanel::ScannerPanel(Process &process, Keypad &keypad)
    : _process{process},
      _keypad{keypad}
{
}

ScannerPanel::~ScannerPanel()
{
    stopTyping();
}

bool ScannerPanel::isTyping() const
{
    return _keypad.isOpen(_text) || _keypad.isOpen(_newText) || _keypad.isOpen(_base) || _keypad.isOpen(_offset) ||
           std::ranges::any_of(_pointers, [&](auto const &text)
                               { return _keypad.isOpen(text.data()); });
}

void ScannerPanel::stopTyping()
{
    _keypad.close(_text);
    _keypad.close(_newText);
    _keypad.close(_base);
    _keypad.close(_offset);
    for (auto const &text : _pointers)
        _keypad.close(text.data());
}

void ScannerPanel::stopEditing()
{
    _editing.reset();
    _keypad.close(_newText);
}

void ScannerPanel::draw(VulkUI *ui, char const *title)
{
    auto const &frame = *vulkui_current_frame(ui);
    auto const &theme = *vulkui_theme(ui);
    VulkUIRect const all{0, 0, frame.width, frame.height};
    float const radius = vulkui_dp(ui, 16);
    float const header = vulkui_dp(ui, HeaderDp);
    float const side = vulkui_dp(ui, 34); // for a button

    vulkui_draw_rect(ui, all, radius, theme.surface_container);
    vulkui_push_round_clip(ui, all, radius);
    vulkui_label(ui, VULKUI_LABEL_LARGE, {side, 0, all.w - 2 * side, header}, VULKUI_CENTER, theme.on_surface_variant, title, false);
    vulkui_divider(ui, {0, header, all.w, vulkui_dp(ui, 1)});
    drawContent(ui, {0, header, all.w, all.h - header});
    vulkui_pop_clip(ui);
    vulkui_draw_outline(ui, all, radius, vulkui_dp(ui, 1), theme.outline_variant);
}

void ScannerPanel::drawContent(VulkUI *ui, VulkUIRect all)
{
    auto const state = Scanner::state();
    float const pad = vulkui_dp(ui, 10);
    if (state.changes != _changes)
    {
        _changes = state.changes; // it was of another process
        stopEditing();
        _choosingLibrary = false;
        if (_library)
        {
            // the same app may have it again, in another place
            auto const name = _library->name();
            _library.reset();
            for (auto const &library : _process.libraries())
                if (!_library && library.name() == name)
                    _library = library;
        }
    }

    float const rail = vulkui_dp(ui, RailDp);
    float const status = vulkui_dp(ui, 22);
    float const line = vulkui_dp(ui, 1);
    VulkUIRect const area{all.x + rail + pad, all.y, all.w - rail - 2 * pad, std::max(0.0f, all.h - status)};
    if (_editing)
        drawEditor(ui, area);
    else if (_page == 0)
        drawScan(ui, area, state);
    else if (_page == 1)
        drawResults(ui, area, state);
    else if (_page == 2)
        drawSaved(ui, area, state);
    else if (_choosingLibrary)
        drawLibraries(ui, area);
    else
        drawFixed(ui, area);

    drawRail(ui, {all.x, all.y, rail, area.h}, state);
    vulkui_draw_rect(ui, {all.x + rail, all.y, line, area.h}, 0, vulkui_theme(ui)->outline_variant);
    float const y = all.y + all.h - status;
    vulkui_divider(ui, {all.x, y, all.w, line});
    drawStatus(ui, {all.x + pad, y, all.w - 2 * pad, status}, state);

    if (state.scanning)
        vulkui_animate_after(ui, ScanRefresh);
}

void ScannerPanel::drawRail(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    struct Page
    {
        char const *label;
        VulkUIIcon icon;
        std::size_t count;
    };
    Page const pages[] = {{Str::TabScan, VULKUI_ICON_SEARCH, 0},
                          {Str::TabResults, VULKUI_ICON_FORMAT_LIST_BULLETED, state.resultCount},
                          {Str::TabSaved, VULKUI_ICON_BOOKMARK, state.savedCount},
                          {Str::TabFixed, VULKUI_ICON_LINK, 0}};

    auto const &theme = *vulkui_theme(ui);
    float const height = vulkui_dp(ui, 48);
    float y = area.y + vulkui_dp(ui, 4);
    for (int i = 0; i < 4; ++i)
    {
        auto const &page = pages[i];
        VulkUIRect const place{area.x, y, area.w, height};
        auto const id = IdRail + static_cast<VulkUIID>(i);
        if (vulkui_clicked(ui, id, place))
        {
            if (_page != i)
                stopTyping();
            _page = i;
            _choosingLibrary = false;
            stopEditing();
            vulkui_animate(ui);
        }

        bool const on = _page == i;
        VulkUIRect const pill{place.x + vulkui_dp(ui, 8), y + vulkui_dp(ui, 4), place.w - vulkui_dp(ui, 16), vulkui_dp(ui, 24)};
        if (on || vulkui_is_held(ui, id))
            vulkui_draw_rect(ui, pill, pill.h / 2, on ? theme.secondary_container : theme.surface_container_highest);
        float const size = vulkui_dp(ui, 18);
        VulkUIRect const icon{pill.x + (pill.w - size) / 2, pill.y + (pill.h - size) / 2, size, size};
        vulkui_icon(ui,
                    page.icon + (on ? VULKUI_ICON_FILLED : 0),
                    icon,
                    on ? theme.on_secondary_container : theme.on_surface_variant);
        if (page.count > 99) // the longest one still fits before the line
            vulkui_badge(ui, {icon.x + vulkui_dp(ui, 2), icon.y - vulkui_dp(ui, 2), icon.w, icon.h}, "99+");
        else if (page.count)
            vulkui_badge(ui, {icon.x + vulkui_dp(ui, 6), icon.y - vulkui_dp(ui, 2), icon.w, icon.h}, std::to_string(page.count).c_str());
        vulkui_label(ui,
                     VULKUI_LABEL_SMALL,
                     {place.x, pill.y + pill.h, place.w, vulkui_dp(ui, 16)},
                     VULKUI_CENTER,
                     on ? theme.on_surface : theme.on_surface_variant,
                     page.label,
                     false);
        y += height;
    }
}

bool ScannerPanel::drawValue(VulkUI *ui,
                             VulkUIID id,
                             VulkUIRect place,
                             char *text,
                             std::size_t size,
                             int kind,
                             bool enabled,
                             char const *label,
                             char const *shown)
{
    auto const &theme = *vulkui_theme(ui);
    _keypad.sync(text, text, size, kind);
    bool const open = _keypad.isOpen(text);
    bool const clicked = vulkui_clicked(ui, id, place) && enabled;
    if (clicked)
    {
        if (open)
            _keypad.close(text);
        else
            _keypad.open(text, text, kind);
        vulkui_animate(ui);
    }

    float const pad = vulkui_dp(ui, 8);
    float const icon = vulkui_dp(ui, 18);
    float const radius = vulkui_dp(ui, 10);
    vulkui_draw_rect(ui, place, radius, theme.surface_container_highest);
    if (open)
        vulkui_draw_outline(ui, place, radius, vulkui_dp(ui, 1.5f), theme.primary);
    vulkui_icon(ui,
                VULKUI_ICON_KEYBOARD,
                {place.x + pad, place.y + (place.h - icon) / 2, icon, icon},
                open ? theme.primary : theme.on_surface_variant);
    float x = place.x + 2 * pad + icon;
    if (label)
    {
        float const width = vulkui_dp(ui, 56);
        vulkui_label(ui, VULKUI_LABEL_MEDIUM, {x, place.y, width, place.h}, VULKUI_LEFT, theme.on_surface_variant, label, false);
        x += width;
    }
    auto const number = kind == Scanner::KindAddress ? std::string{"0x"} + text : std::string{text};
    vulkui_label(ui,
                 label ? VULKUI_BODY_MEDIUM : VULKUI_TITLE_MEDIUM,
                 {x, place.y, place.x + place.w - pad - x, place.h},
                 VULKUI_RIGHT,
                 theme.on_surface,
                 shown ? shown : number.c_str(),
                 false);
    return clicked;
}

void ScannerPanel::drawScan(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    bool const idle = !state.scanning;
    bool const hasResults = state.resultCount > 0;
    float const button = vulkui_dp(ui, ButtonDp);
    float const gap = vulkui_dp(ui, 6);

    auto page = vulkui_scroll_begin(ui, IdScanPage, area, gap);
    page.y += gap;

    drawValue(ui,
              IdValue,
              vulkui_next(&page, vulkui_dp(ui, 34)),
              _text,
              sizeof _text,
              Scanner::Types[static_cast<std::size_t>(_type)].kind,
              idle);
    chooseType(ui, IdType, page, _type, idle);

    auto const type = Scanner::Types[static_cast<std::size_t>(_type)];
    Scanner::Pattern pattern{};
    std::string error;
    bool const valid = Scanner::makePattern(_text, type.kind, type.size, pattern, error);

    if (!valid)
        showError(ui, page, error);

    if (VulkUIExt::button(ui, IdNewScan, vulkui_next(&page, button), {.label = Str::BtnNewScan, .look = VulkUIExt::Look::Filled, .disabled = !idle}))
    {
        Scanner::clearResults();
        if (valid)
            Scanner::startInitialScan(_process, pattern, type.size, type.kind);
        else
            Scanner::setStatus(error);
        vulkui_animate(ui); // the state above is already old
    }
    auto const last = vulkui_next(&page, button);
    if (VulkUIExt::button(ui,
                      IdFilter,
                      vulkui_split(last, 0, 2, gap),
                      {.label = Str::BtnFilter, .look = VulkUIExt::Look::Tonal, .disabled = !(idle && hasResults && valid)}))
    {
        Scanner::startRefineScan(_process, pattern, type.size);
        vulkui_animate(ui);
    }
    if (VulkUIExt::button(ui,
                      IdSaveAll,
                      vulkui_split(last, 1, 2, gap),
                      {.label = Str::BtnSaveAll, .look = VulkUIExt::Look::Outlined, .disabled = !(idle && hasResults)}))
    {
        Scanner::saveAllResults();
        vulkui_animate(ui);
    }

    vulkui_scroll_end(ui, IdScanPage, &page);
    scrollbar(ui, IdScanBar, area, IdScanPage);
}

void ScannerPanel::drawResults(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    auto const count = std::min(state.resultCount, MaxResults);

    if (count < state.resultCount)
    {
        auto const &theme = *vulkui_theme(ui);
        float const height = vulkui_dp(ui, 20);
        auto const showing = std::format("Showing {} of {}", count, state.resultCount);
        vulkui_label(ui, VULKUI_LABEL_SMALL, {area.x, area.y, area.w, height}, VULKUI_LEFT, theme.on_surface_variant, showing.c_str(), false);
        area.y += height;
        area.h = std::max(0.0f, area.h - height);
    }

    rows(ui,
         IdResultList,
         IdResultBar,
         area,
         count,
         vulkui_dp(ui, RowDp),
         [&](std::size_t first, std::size_t n, auto placeOf)
         {
             auto const visible = Scanner::results(first, n);
             for (std::size_t i = 0; i < visible.size(); ++i)
             {
                 auto const id = IdResults + 3 * static_cast<VulkUIID>(first + i);
                 if (drawEntry(ui, id, placeOf(first + i), visible[i], false))
                     Scanner::save(visible[i]);
             }
         });
}

void ScannerPanel::drawFixed(VulkUI *ui, VulkUIRect area)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 6);
    float const button = vulkui_dp(ui, ButtonDp);

    VulkUIRect const add{area.x, area.y + area.h - button - gap, area.w, button};
    area.h = std::max(0.0f, area.h - button - 2 * gap);
    auto page = vulkui_scroll_begin(ui, IdFixedPage, area, gap);
    page.y += gap;

    auto base = vulkui_next(&page, button);
    base.w -= button + gap;
    auto const library = _library ? _library->name() : std::string{};
    if (drawValue(ui, IdBase, base, _base, sizeof _base, Scanner::KindAddress, true, Str::LabelBase, _library ? library.c_str() : nullptr))
        _library.reset(); // it is typed now
    if (VulkUIExt::button(ui, IdLibrary, {base.x + base.w + gap, base.y, button, button}, {.icon = VULKUI_ICON_FORMAT_LIST_BULLETED, .look = VulkUIExt::Look::Tonal}))
    {
        stopTyping();
        _libraries = _process.libraries();
        _choosingLibrary = true;
        vulkui_animate(ui);
    }

    // each line has a button at its end
    auto const line = [&](VulkUIRect &end)
    {
        auto place = vulkui_next(&page, button);
        place.w -= button + gap;
        end = {place.x + place.w + gap, place.y, button, button};
        return place;
    };
    VulkUIRect end{};
    auto const offset = line(end);
    drawValue(ui, IdOffset, offset, _offset, sizeof _offset, Scanner::KindAddress, true, Str::LabelOffset);
    if (VulkUIExt::button(ui, IdAddPointer, end, {.icon = VULKUI_ICON_ADD, .look = VulkUIExt::Look::Tonal, .disabled = _pointerCount == _pointers.size()}))
    {
        auto &text = _pointers[_pointerCount++];
        std::strcpy(text.data(), "0");
        _keypad.open(text.data(), text.data(), Scanner::KindAddress);
        vulkui_animate(ui);
    }
    auto removed = _pointerCount;
    for (std::size_t i = 0; i < _pointerCount; ++i)
    {
        auto &text = _pointers[i];
        auto const id = IdPointers + 2 * static_cast<VulkUIID>(i);
        auto const place = line(end);
        drawValue(ui, id, place, text.data(), text.size(), Scanner::KindAddress, true, Str::LabelPointer);
        if (VulkUIExt::button(ui, id + 1, end, {.icon = VULKUI_ICON_CLOSE}))
            removed = i;
    }
    if (removed < _pointerCount)
    {
        stopTyping(); // the texts are about to move
        std::copy(_pointers.begin() + removed + 1, _pointers.begin() + _pointerCount, _pointers.begin() + removed);
        --_pointerCount;
        vulkui_animate(ui);
    }

    auto const under = vulkui_next(&page, vulkui_dp(ui, 14));
    chooseType(ui, IdFixedType, page, _fixedType, true);
    vulkui_scroll_end(ui, IdFixedPage, &page);
    scrollbar(ui, IdFixedBar, area, IdFixedPage);

    auto const &type = Scanner::Types[static_cast<std::size_t>(_fixedType)];
    Scanner::Entry entry{0, type.size, type.kind};
    Addr start = 0;
    bool valid = (_library || Scanner::parseAddress(_base, start)) && Scanner::parseAddress(_offset, entry.offset);
    for (std::size_t i = 0; valid && i < _pointerCount; ++i)
        valid = Scanner::parseAddress(_pointers[i].data(), entry.pointers.emplace_back());
    std::string value = Str::ErrEnterValue;
    bool readable = false;
    if (valid)
    {
        if (_library)
        {
            start = _library->base;
            entry.library = library;
        }
        entry.address = start + entry.offset;
        readable = Scanner::describe(_process, entry, value);
        if (auto const address = Scanner::addressOf(_process, entry))
            value = std::format("0x{:X}  {}", address, value);
        vulkui_animate_after(ui, ValueRefresh);
    }
    vulkui_label(ui, VULKUI_BODY_SMALL, under, VULKUI_LEFT, readable ? theme.on_surface_variant : theme.error, value.c_str(), false);

    if (VulkUIExt::button(ui, IdAdd, add, {.label = Str::BtnAdd, .icon = VULKUI_ICON_BOOKMARK, .look = VulkUIExt::Look::Filled, .disabled = !valid || (!readable && !_pointerCount)}))
    {
        // a pointer may lead nowhere only for now, as in the menu of a game
        Scanner::setStatus(Scanner::nameOf(entry) + " saved.");
        Scanner::save(entry); // after it: the file may fail
        vulkui_animate(ui);
    }
}

void ScannerPanel::drawLibraries(VulkUI *ui, VulkUIRect area)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 6);
    float const button = vulkui_dp(ui, ButtonDp);
    VulkUIRect const cancel{area.x, area.y + area.h - button - gap, area.w, button};
    area.h = std::max(0.0f, area.h - button - 2 * gap);

    if (_libraries.empty())
        vulkui_label(ui, VULKUI_BODY_SMALL, area, VULKUI_CENTER, theme.on_surface_variant, Str::NoLibraries, false);
    rows(ui,
         IdLibraryList,
         IdLibraryBar,
         area,
         _libraries.size(),
         vulkui_dp(ui, 32),
         [&](std::size_t first, std::size_t n, auto placeOf)
         {
             for (auto i = first; i < std::min(first + n, _libraries.size()); ++i)
             {
                 auto const place = placeOf(i);
                 auto const id = IdLibraries + static_cast<VulkUIID>(i);
                 if (vulkui_clicked(ui, id, place))
                 {
                     _library = _libraries[i];
                     _choosingLibrary = false;
                     _keypad.open(_offset, _offset, Scanner::KindAddress); // what comes next
                     vulkui_animate(ui);
                 }
                 if (vulkui_is_held(ui, id))
                     vulkui_draw_rect(ui, place, vulkui_dp(ui, 8), theme.surface_container_highest);
                 vulkui_label(ui, VULKUI_BODY_MEDIUM, place, VULKUI_LEFT, theme.on_surface, _libraries[i].name().c_str(), false);
             }
         });
    if (VulkUIExt::button(ui, IdLibraryCancel, cancel, {.label = Str::BtnCancel, .look = VulkUIExt::Look::Outlined}))
    {
        _choosingLibrary = false;
        vulkui_animate(ui);
    }
}

void ScannerPanel::drawSaved(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    if (double const now = vulkui_current_frame(ui)->time; now - _searched >= LibraryRefresh)
    {
        _searched = now;
        Scanner::findFixed(_process);
    }

    if (state.savedCount)
    {
        // under the list, far from the buttons of the first rows
        float const gap = vulkui_dp(ui, 6);
        float const button = vulkui_dp(ui, ButtonDp);
        area.h = std::max(0.0f, area.h - button - 2 * gap);
        if (VulkUIExt::button(ui,
                          IdRemoveAll,
                          {area.x, area.y + area.h + gap, area.w, button},
                          {.label = Str::BtnRemoveAll, .icon = VULKUI_ICON_DELETE, .look = VulkUIExt::Look::Outlined}))
        {
            Scanner::removeAllSaved();
            vulkui_animate(ui);
            return; // state is already old
        }
    }

    rows(ui,
         IdSavedList,
         IdSavedBar,
         area,
         state.savedCount,
         vulkui_dp(ui, RowDp),
         [&](std::size_t first, std::size_t n, auto placeOf)
         {
             auto const visible = Scanner::saved(first, n);
             for (std::size_t i = 0; i < visible.size(); ++i)
             {
                 auto const id = IdSaved + 3 * static_cast<VulkUIID>(first + i);
                 if (drawEntry(ui, id, placeOf(first + i), visible[i], true))
                     Scanner::removeSaved(visible[i]);
             }
         });
}

bool ScannerPanel::drawEntry(VulkUI *ui,
                             VulkUIID id,
                             VulkUIRect row,
                             Scanner::Entry const &entry,
                             bool isSaved)
{
    auto const &theme = *vulkui_theme(ui);
    float const button = vulkui_dp(ui, 32);
    float const y = row.y + (row.h - button) / 2;
    float const half = row.h / 2;
    float const inset = vulkui_dp(ui, 2);
    float const box = isSaved ? vulkui_dp(ui, 28) : 0;
    float const width = row.w - 2 * button - box;

    // of a long name, what matters is the end: first it loses the library, and then the start
    auto address = Scanner::nameOf(entry);
    auto const fits = [&]
    {
        return vulkui_text_width(ui, VULKUI_BODY_MEDIUM, address.c_str()) <= width;
    };
    auto const rest = address.substr(entry.library.size());
    for (auto length = entry.library.size(); length > 0 && !fits();)
        address = entry.library.substr(0, --length) + "\u2026" + rest;
    for (std::size_t cut = 1; cut < rest.size() && !fits(); ++cut)
        address = "\u2026" + rest.substr(cut);
    std::string value;
    bool const readable = Scanner::describe(_process, entry, value);
    vulkui_label(ui, VULKUI_BODY_MEDIUM, {row.x + box, row.y + inset, width, half - inset}, VULKUI_LEFT, theme.on_surface, address.c_str(), false);
    vulkui_label(ui, VULKUI_BODY_SMALL, {row.x + box, row.y + half, width, half - inset}, VULKUI_LEFT, readable ? theme.on_surface_variant : theme.error, value.c_str(), false);

    if (isSaved)
    {
        bool frozen = entry.frozen;
        // the one of Material is in the middle of 48 dp, and the one of glass at the start
        float const before = vulkui_dp(ui, vulkui_is_glass(ui) ? 0 : 16);
        if (vulkui_checkbox(ui, id + 2, {row.x - before, row.y, vulkui_dp(ui, 48), row.h}, nullptr, &frozen))
        {
            Scanner::setFrozen(_process, entry, frozen);
            vulkui_animate(ui);
        }
    }

    vulkui_animate_after(ui, ValueRefresh);
    float const x = row.x + row.w - 2 * button;
    if (VulkUIExt::button(ui, id, {x, y, button, button}, {.icon = VULKUI_ICON_EDIT, .disabled = !readable}))
    {
        edit(entry, isSaved);
        vulkui_animate(ui);
    }
    bool const clicked = VulkUIExt::button(ui,
                                       id + 1,
                                       {x + button, y, button, button},
                                       {.icon = static_cast<VulkUIIcon>(isSaved ? VULKUI_ICON_DELETE : VULKUI_ICON_BOOKMARK)});
    if (clicked)
        vulkui_animate(ui); // the list is about to change
    return clicked;
}

void ScannerPanel::edit(Scanner::Entry const &entry, bool isSaved)
{
    _editing = entry;
    _editingSaved = isSaved;
    std::string value;
    if (!Scanner::readValue(_process, entry, value) || value.size() >= sizeof _newText)
        value = "0";
    std::strcpy(_newText, value.c_str());
    _keypad.open(_newText, value, entry.kind);
}

void ScannerPanel::drawEditor(VulkUI *ui, VulkUIRect area)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 6);
    float const button = vulkui_dp(ui, ButtonDp);

    // the buttons are always seen: only what is over them scrolls
    VulkUIRect const buttons{area.x, area.y + area.h - button - gap, area.w, button};
    area.h = std::max(0.0f, area.h - button - 2 * gap);

    auto page = vulkui_scroll_begin(ui, IdEditPage, area, gap);
    page.y += gap;
    auto const title = vulkui_next(&page, vulkui_dp(ui, 18));
    auto const under = vulkui_next(&page, vulkui_dp(ui, 14));
    drawValue(ui, IdNewValue, vulkui_next(&page, vulkui_dp(ui, 34)), _newText, sizeof _newText, _editing->kind, true);

    // after drawValue(), that may have changed the text
    Scanner::Pattern pattern{};
    std::string error;
    bool const valid = Scanner::makePattern(_newText, _editing->kind, _editing->size, pattern, error);
    auto const address = Scanner::nameOf(*_editing);
    std::string value;
    bool const readable = Scanner::describe(_process, *_editing, value);
    vulkui_animate_after(ui, ValueRefresh);
    vulkui_label(ui, VULKUI_TITLE_SMALL, title, VULKUI_LEFT, theme.on_surface, address.c_str(), false);
    vulkui_label(ui,
                 VULKUI_BODY_SMALL,
                 under,
                 VULKUI_LEFT,
                 valid && readable ? theme.on_surface_variant : theme.error,
                 valid ? value.c_str() : error.c_str(),
                 false);

    int const before = Scanner::typeOf(*_editing);
    int type = before;
    chooseType(ui, IdEditType, page, type, true);
    vulkui_scroll_end(ui, IdEditPage, &page);
    scrollbar(ui, IdEditBar, area, IdEditPage);

    bool const cancel = VulkUIExt::button(ui, IdCancel, vulkui_split(buttons, 0, 2, gap), {.label = Str::BtnCancel, .look = VulkUIExt::Look::Outlined});
    bool const write =
        VulkUIExt::button(ui, IdWrite, vulkui_split(buttons, 1, 2, gap), {.label = Str::BtnWrite, .look = VulkUIExt::Look::Filled, .disabled = !valid});

    if (type != before)
    {
        // the same bytes are another number now
        auto entry = *_editing;
        entry.size = Scanner::Types[static_cast<std::size_t>(type)].size;
        entry.kind = Scanner::Types[static_cast<std::size_t>(type)].kind;
        if (_editingSaved)
            Scanner::changeSaved(_process, *_editing, entry);
        edit(entry, _editingSaved);
    }
    // if it could not be written it stays open, and the status tells why
    else if (cancel || (write && Scanner::writeValue(_process, *_editing, _newText)))
        stopEditing();
    if (type != before || cancel || write)
        vulkui_animate(ui);
}

void ScannerPanel::drawStatus(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    vulkui_label(ui, VULKUI_LABEL_SMALL, area, VULKUI_LEFT, vulkui_theme(ui)->on_surface_variant, state.status.c_str(), false);
}

} // namespace Sonne
