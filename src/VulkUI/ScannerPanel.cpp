#include "ScannerPanel.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <string>
#include <vulkui/md3.h>

#include "Strings.hpp"

namespace Sonne
{

namespace
{

enum Id : VulkUIID
{
    IdTabs = 1,
    IdPages,
    IdScanPage,
    IdResultList,
    IdSavedList,
    IdType,
    IdNewScan,
    IdFilter,
    IdSaveAll,
    IdScanBar,
    IdResultBar,
    IdSavedBar,
    IdEditPage,
    IdEditBar,
    IdEditType,
    IdWrite,
    IdCancel,
    IdKeypad = 100, // one for each key
    IdEditKeypad = 200,
    IdResults = 0x10000, // three for each row on the screen, by its index
    IdSaved = 0x40000000
};

constexpr std::size_t MaxResults = 150;
constexpr float RowDp = 60.0f;
constexpr float ValueRefresh = 0.25f; // seconds: the values may change by themselves
constexpr float ScanRefresh = 0.1f;   // the scan ends in another thread

bool button(VulkUI *ui,
            VulkUIID id,
            VulkUIRect place,
            char const *label,
            M3ButtonStyle style,
            bool enabled)
{
    M3Button look{};
    look.style = style;
    look.disabled = !enabled;
    return m3_button(ui, id, place, label, &look);
}

// Returns the one that was clicked, or -1. selected may be none of them.
int choose(VulkUI *ui,
           VulkUIID id,
           VulkUIRect place,
           char const *const *labels,
           int count,
           int selected,
           bool enabled)
{
    M3ButtonGroup group{};
    group.labels = labels;
    group.n = count;
    group.on = selected >= 0 && selected < count ? 1u << selected : 0;
    group.size = M3_XSMALL;
    group.style = M3_TONAL;
    group.connected = true;
    group.disabled = !enabled;
    return m3_button_group(ui, id, place, &group);
}

void caption(VulkUI *ui, VulkUIColumn &column, char const *text)
{
    vulkui_label(ui,
                 VULKUI_LABEL_MEDIUM,
                 vulkui_next(&column, vulkui_dp(ui, 16)),
                 VULKUI_LEFT,
                 vulkui_theme(ui)->on_surface_variant,
                 text,
                 false);
}

// The value, and the keys to change it.
void keypad(VulkUI *ui,
            VulkUIID id,
            VulkUIColumn &page,
            char *text,
            std::size_t textSize,
            int kind,
            bool enabled)
{
    auto const &theme = *vulkui_theme(ui);
    float const buttonHeight = m3_button_height(ui, M3_SMALL);
    float const gap = page.gap;

    auto const box = vulkui_next(&page, vulkui_dp(ui, 48));
    vulkui_draw_rect(ui, box, vulkui_dp(ui, 12), theme.surface_container_highest);
    vulkui_label(ui,
                 VULKUI_TITLE_LARGE,
                 {box.x + 2 * gap, box.y, box.w - 4 * gap, box.h},
                 VULKUI_RIGHT,
                 theme.on_surface,
                 text,
                 false);

    for (int row = 0; row < 4; ++row)
    {
        auto const place = vulkui_next(&page, buttonHeight);
        for (int col = 0; col < 4; ++col)
        {
            auto const *key = Str::KeypadKeys[row][col];
            if (button(ui,
                       id + static_cast<VulkUIID>(row * 4 + col),
                       vulkui_split(place, col, 4, gap),
                       key,
                       col == 3 || row == 3 ? M3_TONAL : M3_OUTLINED,
                       enabled))
                Scanner::pressKey(text, textSize, key, kind);
        }
    }
}

void chooseType(VulkUI *ui, VulkUIID id, VulkUIColumn &page, int &selected, bool enabled)
{
    // the signed ones, the unsigned ones and the others
    static constexpr int Rows[][2] = {{0, 4}, {4, 4}, {8, 2}};

    caption(ui, page, Str::LabelType);
    for (auto const &[first, count] : Rows)
    {
        char const *labels[4]{};
        for (int i = 0; i < count; ++i)
            labels[i] = Scanner::Types[static_cast<std::size_t>(first + i)].name;
        int const hit = choose(ui,
                               vulkui_sub_id(id, static_cast<uint32_t>(first)),
                               vulkui_next(&page, m3_button_height(ui, M3_XSMALL)),
                               labels,
                               count,
                               selected - first,
                               enabled);
        if (hit >= 0)
            selected = first + hit;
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
    m3_scrollbar(ui, id, {area.x + area.w + width / 2, area.y, width, area.h}, list);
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

ScannerPanel::ScannerPanel(Process &process)
    : _process{process}
{
}

void ScannerPanel::draw(VulkUI *ui)
{
    auto const &frame = *vulkui_current_frame(ui);
    auto const &theme = *vulkui_theme(ui);
    VulkUIRect const all{0, 0, frame.width, frame.height};
    float const radius = vulkui_dp(ui, 28);
    float const pad = vulkui_dp(ui, 16);
    float const line = vulkui_dp(ui, 1);

    vulkui_draw_rect(ui, all, radius, theme.surface_container);
    vulkui_push_round_clip(ui, all, radius);

    float const y = vulkui_dp(ui, HeaderDp);
    vulkui_draw_rect(ui,
                     {(all.w - vulkui_dp(ui, 32)) / 2, vulkui_dp(ui, 6), vulkui_dp(ui, 32), vulkui_dp(ui, 4)},
                     vulkui_dp(ui, 2),
                     theme.outline);
    vulkui_label(ui,
                 VULKUI_TITLE_MEDIUM,
                 {pad, vulkui_dp(ui, 10), all.w - 2 * pad, y - vulkui_dp(ui, 10)},
                 VULKUI_CENTER,
                 theme.on_surface,
                 Str::WindowTitle,
                 true);

    drawContent(ui, {0, y, all.w, all.h - y});

    vulkui_pop_clip(ui);
    vulkui_draw_outline(ui, all, radius, line, theme.outline_variant);
}

void ScannerPanel::drawContent(VulkUI *ui, VulkUIRect all)
{
    auto const state = Scanner::state();
    float const pad = vulkui_dp(ui, 16);
    if (state.changes != _changes)
    {
        _changes = state.changes; // it was of another process
        _editing.reset();
    }

    M3Item items[3]{};
    auto const resultsLabel = std::format("{} ({})", Str::TabResults, state.resultCount);
    auto const savedLabel = std::format("{} ({})", Str::TabSaved, state.savedCount);
    items[0].label = Str::TabScan;
    items[1].label = resultsLabel.c_str();
    items[2].label = savedLabel.c_str();
    float const position = vulkui_pager_position(ui, IdPages);
    M3Tabs tabs{};
    tabs.position = &position;
    float const tabsHeight = m3_tabs_height(ui, items, 3, &tabs);
    int const hit = m3_tabs(ui, IdTabs, {all.x, all.y, all.w, tabsHeight}, items, 3, _tab, &tabs);
    if (hit >= 0)
    {
        _tab = hit;
        _editing.reset();
    }

    float const statusHeight = vulkui_dp(ui, 52);
    VulkUIRect const area{all.x, all.y + tabsHeight, all.w, std::max(0.0f, all.h - tabsHeight - statusHeight)};
    if (_editing)
    {
        drawEditor(ui, {area.x + pad, area.y, area.w - 2 * pad, area.h});
    }
    else
    {
        auto pages = vulkui_pager(ui, IdPages, area, 3, &_tab);
        while (vulkui_next_page(ui, &pages))
        {
            VulkUIRect const page{pages.area.x + pad, pages.area.y, pages.area.w - 2 * pad, pages.area.h};
            if (pages.i == 0)
                drawScan(ui, page, state);
            else if (pages.i == 1)
                drawResults(ui, page, state);
            else
                drawSaved(ui, page, state);
        }
    }

    float const y = all.y + all.h - statusHeight;
    m3_divider(ui, {all.x, y, all.w, vulkui_dp(ui, 1)});
    drawStatus(ui, {all.x + pad, y, all.w - 2 * pad, statusHeight}, state);

    if (state.scanning)
        vulkui_animate_after(ui, ScanRefresh);
}

void ScannerPanel::drawScan(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    bool const idle = !state.scanning;
    bool const hasResults = state.resultCount > 0;
    float const buttonHeight = m3_button_height(ui, M3_SMALL);
    float const gap = vulkui_dp(ui, 8);

    auto page = vulkui_scroll_begin(ui, IdScanPage, area, gap);
    page.y += gap;

    keypad(ui, IdKeypad, page, _text, sizeof _text, Scanner::Types[static_cast<std::size_t>(_type)].kind, idle);
    chooseType(ui, IdType, page, _type, idle);

    auto const type = Scanner::Types[static_cast<std::size_t>(_type)];
    Scanner::Pattern pattern{};
    std::string error;
    bool const valid = Scanner::makePattern(_text, type.kind, type.size, pattern, error);

    if (!valid)
        showError(ui, page, error);

    if (button(ui, IdNewScan, vulkui_next(&page, buttonHeight), Str::BtnNewScan, M3_FILLED, idle))
    {
        Scanner::clearResults();
        if (valid)
            Scanner::startInitialScan(_process, pattern, type.size, type.kind);
        else
            Scanner::setStatus(error);
        vulkui_animate(ui); // the state above is already old
    }
    if (button(ui,
               IdFilter,
               vulkui_next(&page, buttonHeight),
               Str::BtnFilterShort,
               M3_TONAL,
               idle && hasResults && valid))
    {
        Scanner::startRefineScan(_process, pattern, type.size);
        vulkui_animate(ui);
    }
    if (button(ui,
               IdSaveAll,
               vulkui_next(&page, buttonHeight),
               Str::BtnSaveAll,
               M3_OUTLINED,
               idle && hasResults))
    {
        Scanner::saveAllResults();
        vulkui_animate(ui);
    }

    vulkui_scroll_end(ui, IdScanPage, &page);
    scrollbar(ui, IdScanBar, area, IdScanPage);
}

void ScannerPanel::drawResults(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const captionHeight = vulkui_dp(ui, 28);
    auto const count = std::min(state.resultCount, MaxResults);

    auto const showing = std::format("Showing {} of {}", count, state.resultCount);
    vulkui_label(ui,
                 VULKUI_LABEL_MEDIUM,
                 {area.x, area.y, area.w, captionHeight},
                 VULKUI_LEFT,
                 theme.on_surface_variant,
                 showing.c_str(),
                 false);
    area.y += captionHeight;
    area.h = std::max(0.0f, area.h - captionHeight);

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

void ScannerPanel::drawSaved(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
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
    char const *const action = isSaved ? Str::BtnRemove : Str::BtnSave;
    auto const &theme = *vulkui_theme(ui);
    float const actionWidth = m3_button_width(ui, action, nullptr);
    float const editWidth = m3_button_width(ui, Str::BtnEdit, nullptr);
    float const height = m3_button_height(ui, M3_SMALL);
    float const y = row.y + (row.h - height) / 2;
    float const textWidth = row.w - actionWidth - editWidth;
    float const half = row.h / 2;
    float const inset = vulkui_dp(ui, 6);

    float const boxWidth = isSaved ? vulkui_dp(ui, 40) : 0;
    auto const address = std::format("0x{:X}", entry.address);
    std::string value;
    bool const readable = Scanner::describe(_process, entry, value);
    vulkui_label(ui, VULKUI_BODY_LARGE, {row.x + boxWidth, row.y + inset, textWidth - boxWidth, half - inset}, VULKUI_LEFT, theme.on_surface, address.c_str(), false);
    vulkui_label(ui, VULKUI_BODY_SMALL, {row.x + boxWidth, row.y + half, textWidth - boxWidth, half - inset}, VULKUI_LEFT, readable ? theme.on_surface_variant : theme.error, value.c_str(), false);

    if (isSaved)
    {
        bool frozen = entry.frozen;
        if (m3_checkbox(ui, id + 2, {row.x - vulkui_dp(ui, 8), row.y, boxWidth + vulkui_dp(ui, 4), row.h}, &frozen, nullptr))
        {
            Scanner::setFrozen(_process, entry, frozen);
            vulkui_animate(ui);
        }
    }

    vulkui_animate_after(ui, ValueRefresh);
    if (button(ui, id, {row.x + textWidth, y, editWidth, height}, Str::BtnEdit, M3_TEXT, readable))
    {
        edit(entry, isSaved);
        vulkui_animate(ui);
    }
    bool const clicked =
        button(ui, id + 1, {row.x + textWidth + editWidth, y, actionWidth, height}, action, M3_TEXT, true);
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
}

void ScannerPanel::drawEditor(VulkUI *ui, VulkUIRect area)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 8);
    float const buttonHeight = m3_button_height(ui, M3_SMALL);

    // the buttons are always seen: only what is over them scrolls
    VulkUIRect const buttons{area.x, area.y + area.h - buttonHeight - gap, area.w, buttonHeight};
    area.h = std::max(0.0f, area.h - buttonHeight - 2 * gap);

    Scanner::Pattern pattern{};
    std::string error;
    bool const valid = Scanner::makePattern(_newText, _editing->kind, _editing->size, pattern, error);
    auto const address = std::format("0x{:X}", _editing->address);
    std::string value;
    bool const readable = Scanner::describe(_process, *_editing, value);
    vulkui_animate_after(ui, ValueRefresh);

    auto page = vulkui_scroll_begin(ui, IdEditPage, area, gap);
    page.y += gap;
    vulkui_label(ui, VULKUI_TITLE_MEDIUM, vulkui_next(&page, vulkui_dp(ui, 24)), VULKUI_LEFT, theme.on_surface, address.c_str(), false);
    vulkui_label(ui,
                 VULKUI_BODY_SMALL,
                 vulkui_next(&page, vulkui_dp(ui, 16)),
                 VULKUI_LEFT,
                 valid && readable ? theme.on_surface_variant : theme.error,
                 valid ? value.c_str() : error.c_str(),
                 false);

    keypad(ui, IdEditKeypad, page, _newText, sizeof _newText, _editing->kind, true);

    int const before = Scanner::typeOf(*_editing);
    int type = before;
    chooseType(ui, IdEditType, page, type, true);
    vulkui_scroll_end(ui, IdEditPage, &page);
    scrollbar(ui, IdEditBar, area, IdEditPage);

    bool const cancel = button(ui, IdCancel, vulkui_split(buttons, 0, 2, gap), Str::BtnCancel, M3_OUTLINED, true);
    bool const write = button(ui, IdWrite, vulkui_split(buttons, 1, 2, gap), Str::BtnWrite, M3_FILLED, valid);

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
        _editing.reset();
    if (type != before || cancel || write)
        vulkui_animate(ui);
}

void ScannerPanel::drawStatus(VulkUI *ui, VulkUIRect area, Scanner::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const half = area.h / 2;
    float const inset = vulkui_dp(ui, 4);
    auto const candidates = std::format("Candidates: {}", state.resultCount);

    vulkui_label(ui, VULKUI_LABEL_MEDIUM, {area.x, area.y + inset, area.w, half - inset}, VULKUI_LEFT, theme.on_surface_variant, candidates.c_str(), false);
    vulkui_label(ui, VULKUI_BODY_SMALL, {area.x, area.y + half, area.w, half - inset}, VULKUI_LEFT, theme.on_surface, state.status.c_str(), false);
}

} // namespace Sonne
