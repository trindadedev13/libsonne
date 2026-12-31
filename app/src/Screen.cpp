#include "Screen.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <vulkui/md3.h>

#include "Scanner.hpp"

namespace Sonne
{

namespace
{

// the ones of ScannerPanel are on the same screen
enum Id : VulkUIID
{
    IdRefresh = 0x20000000,
    IdSearch,
    IdBusy,
    IdList,
    IdListBar,
    IdMessage,
    IdRetry,
    IdBack,
    IdFloat,
    IdApps = 0x21000000 // one for each process, by its pid
};

constexpr double AlivePeriod = 1.0; // seconds
constexpr float BarDp = 56.0f;

bool matches(std::string_view name, std::string_view search)
{
    auto const same = [](unsigned char a, unsigned char b)
    {
        return std::tolower(a) == std::tolower(b);
    };
    return search.empty() || !std::ranges::search(name, search, same).empty();
}

} // namespace

bool Screen::draw(VulkUI *ui)
{
    auto const *frame = vulkui_current_frame(ui);
    auto const state = _target.state();
    float const bottom = std::max(frame->inset_bottom, frame->inset_keyboard);
    VulkUIRect const area{0, frame->inset_top, frame->width, std::max(0.0f, frame->height - frame->inset_top - bottom)};

    if (_attaching && !state.busy)
    {
        _attaching = false;
        _choosing = state.messages != _messagesSeen;
    }
    if (!state.attached.pid)
        _choosing = true;

    bool toFloat = false;
    if (_choosing)
        drawPicker(ui, area, state);
    else
        toFloat = drawScanner(ui, area, state);

    if (state.messages != _messagesSeen)
    {
        _messagesSeen = state.messages;
        _showsMessage = state.listed; // if not, it is already in the middle of the screen
    }
    if (_showsMessage)
    {
        M3Snackbar bar{};
        bar.close = true;
        if (m3_snackbar(ui, IdMessage, area, state.message.c_str(), &bar) != M3_WAITING)
            _showsMessage = false;
    }
    // it ends in another thread
    if (state.busy)
        vulkui_animate_after(ui, 0.05f);
    return toFloat;
}

void Screen::drawPicker(VulkUI *ui, VulkUIRect area, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 16);
    float const icon = vulkui_dp(ui, 48);
    VulkUIColumn page{area.x + gap, area.y, area.w - 2 * gap, vulkui_dp(ui, 8)};

    auto const title = vulkui_next(&page, vulkui_dp(ui, BarDp));
    vulkui_label(ui, VULKUI_TITLE_LARGE, title, VULKUI_LEFT, theme.on_background, "Attach to a process", false);
    M3IconButton refresh{};
    refresh.disabled = state.busy;
    if (m3_icon_button(ui,
                       IdRefresh,
                       {title.x + title.w - icon, title.y + (title.h - icon) / 2, icon, icon},
                       VULKUI_ICON_REFRESH,
                       &refresh))
        _target.refresh();

    bool clear = false;
    M3TextField search{};
    search.round = true;
    search.placeholder = "Search";
    search.icon = VULKUI_ICON_SEARCH;
    if (_search[0])
    {
        search.trailing_icon = VULKUI_ICON_CLOSE;
        search.trailing_clicked = &clear;
    }
    m3_text_field(ui, IdSearch, vulkui_next(&page, m3_text_field_height(ui, page.w, &search)), _search, sizeof _search, &search);
    if (clear)
    {
        _search[0] = 0;
        vulkui_animate(ui);
    }

    auto const progress = vulkui_next(&page, vulkui_dp(ui, 4));
    if (state.busy)
        m3_linear_progress(ui, IdBusy, progress, M3_INDETERMINATE, nullptr);

    VulkUIRect const rest{area.x, page.y, area.w, std::max(0.0f, area.y + area.h - page.y)};
    if (state.listed)
        drawApps(ui, rest, state);
    else
        drawNoApps(ui, rest, state);

    if (state.attached.pid && vulkui_back_pressed(ui))
    {
        _choosing = false;
        vulkui_animate(ui);
    }
}

void Screen::drawApps(VulkUI *ui, VulkUIRect area, Target::State const &state)
{
    float const gap = vulkui_dp(ui, 16);
    auto list = vulkui_scroll_begin(ui, IdList, {area.x + gap, area.y, area.w - 2 * gap, area.h}, vulkui_dp(ui, 2));

    std::vector<RunningApp const *> found;
    for (auto const &app : state.apps)
        if (matches(app.name, _search))
            found.push_back(&app);
    if (found.empty())
        vulkui_label(ui,
                     VULKUI_BODY_MEDIUM,
                     vulkui_next(&list, vulkui_dp(ui, 48)),
                     VULKUI_CENTER,
                     vulkui_theme(ui)->on_surface_variant,
                     _search[0] ? "No process has this name" : "No app is running",
                     false);

    for (std::size_t i = 0; i < found.size(); ++i)
    {
        auto const &app = *found[i];
        auto const pid = std::to_string(app.pid);
        M3ListItem item{};
        item.supporting = pid.c_str();
        item.on = app == state.attached;
        item.disabled = state.busy;
        item.index = static_cast<int>(i);
        item.count = static_cast<int>(found.size());
        auto const place = vulkui_next(&list, m3_list_item_height(ui, list.w, app.name.c_str(), &item));
        if (m3_list_item(ui, IdApps + static_cast<VulkUIID>(app.pid), place, app.name.c_str(), &item))
        {
            _attaching = true;
            _showsMessage = false;
            _target.attach(app);
            vulkui_animate(ui);
        }
    }
    vulkui_scroll_end(ui, IdList, &list);

    float const bar = vulkui_dp(ui, 8);
    m3_scrollbar(ui, IdListBar, {area.x + area.w - bar, area.y, bar, area.h}, IdList);
}

void Screen::drawNoApps(VulkUI *ui, VulkUIRect area, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const gap = vulkui_dp(ui, 24);
    VulkUIColumn page{area.x + gap, area.y + area.h * 0.25f, area.w - 2 * gap, vulkui_dp(ui, 12)};
    auto const line = [&](VulkUIFont font, VulkUIColor color, char const *text)
    {
        vulkui_label(ui, font, vulkui_next(&page, vulkui_dp(ui, 24)), VULKUI_CENTER, color, text, false);
    };

    if (state.busy || !state.messages)
    {
        line(VULKUI_BODY_LARGE, theme.on_surface_variant, "Waiting for root...");
        return;
    }
    line(VULKUI_TITLE_MEDIUM, theme.on_background, "Could not list the processes");
    line(VULKUI_BODY_MEDIUM, theme.on_surface_variant, "Allow root for Sonne and try again");
    line(VULKUI_BODY_SMALL, theme.error, state.message.c_str());
    if (m3_button(ui, IdRetry, vulkui_next(&page, vulkui_dp(ui, 48)), "Try again", nullptr))
        _target.refresh();
}

bool Screen::drawScanner(VulkUI *ui, VulkUIRect area, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const height = vulkui_dp(ui, BarDp);
    float const icon = vulkui_dp(ui, 48);
    float const side = vulkui_dp(ui, 4);
    float const y = area.y + (height - icon) / 2;

    bool const back = m3_icon_button(ui, IdBack, {area.x + side, y, icon, icon}, VULKUI_ICON_ARROW_BACK, nullptr);
    bool const toFloat =
        m3_icon_button(ui, IdFloat, {area.x + area.w - side - icon, y, icon, icon}, VULKUI_ICON_OPEN_IN_NEW, nullptr);
    float const x = area.x + side + icon + side;
    float const width = area.w - 2 * (side + icon + side);
    vulkui_label(ui, VULKUI_TITLE_MEDIUM, {x, y, width, icon * 0.55f}, VULKUI_LEFT, theme.on_background, state.attached.name.c_str(), false);
    auto const under = state.alive ? std::to_string(state.attached.pid) : std::string{"This process has ended"};
    vulkui_label(ui,
                 VULKUI_BODY_SMALL,
                 {x, y + icon * 0.55f, width, icon * 0.4f},
                 VULKUI_LEFT,
                 state.alive ? theme.on_surface_variant : theme.error,
                 under.c_str(),
                 false);

    _panel.drawContent(ui, {area.x, area.y + height, area.w, std::max(0.0f, area.h - height)});

    double const now = vulkui_current_frame(ui)->time;
    if (state.alive)
    {
        if (now - _checked >= AlivePeriod)
        {
            _checked = now;
            _target.checkAlive();
        }
        vulkui_animate_after(ui, static_cast<float>(AlivePeriod));
    }

    if (back || vulkui_back_pressed(ui))
    {
        _choosing = true;
        _target.refresh();
        vulkui_animate(ui);
    }
    return toFloat;
}

} // namespace Sonne
