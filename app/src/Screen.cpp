#include "Screen.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>
#include <vulkui/adaptive.h>

namespace Sonne
{

namespace
{

enum Id : VulkUIID
{
    IdRefresh = 1,
    IdSearch,
    IdClear,
    IdBusy,
    IdList,
    IdListBar,
    IdMessage,
    IdRetry,
    IdApps = 0x10000000 // one for each process, by its pid
};

bool matches(std::string_view name, std::string_view search)
{
    auto const same = [](unsigned char a, unsigned char b)
    {
        return std::tolower(a) == std::tolower(b);
    };
    return search.empty() || !std::ranges::search(name, search, same).empty();
}

} // namespace

void Screen::say(std::string message)
{
    _message = std::move(message);
}

bool Screen::draw(VulkUI *ui)
{
    auto const *frame = vulkui_current_frame(ui);
    auto const &theme = *vulkui_theme(ui);
    auto const state = _target.state();
    float const bottom = std::max(frame->inset_bottom, frame->inset_keyboard);
    VulkUIRect const area{0, frame->inset_top, frame->width, std::max(0.0f, frame->height - frame->inset_top - bottom)};

    bool attached = false;
    if (_attaching && !state.busy)
    {
        _attaching = false;
        attached = state.messages == _messagesSeen && state.attached.pid;
    }
    if (state.messages != _messagesSeen)
    {
        _messagesSeen = state.messages;
        if (state.listed) // if not, it is already in the middle of the screen
            say(state.message);
    }

    float const gap = vulkui_dp(ui, 16);
    float const icon = vulkui_dp(ui, 40);
    VulkUIColumn page{area.x + gap, area.y, area.w - 2 * gap, vulkui_dp(ui, 4)};

    auto const title = vulkui_next(&page, vulkui_dp(ui, 44));
    vulkui_label(ui, VULKUI_TITLE_MEDIUM, title, VULKUI_LEFT, theme.on_background, "Attach to a process", false);
    if (vulkui_icon_button(ui,
                           IdRefresh,
                           {title.x + title.w - icon, title.y + (title.h - icon) / 2, icon, icon},
                           VULKUI_ICON_REFRESH,
                           VULKUI_NORMAL,
                           !state.busy))
        _target.refresh();

    auto search = vulkui_next(&page, vulkui_dp(ui, VULKUI_TEXT_FIELD_HEIGHT));
    if (_search[0])
    {
        search.w -= icon + vulkui_dp(ui, 4);
        if (vulkui_icon_button(ui,
                               IdClear,
                               {title.x + title.w - icon, search.y + (search.h - icon) / 2, icon, icon},
                               VULKUI_ICON_CLOSE,
                               VULKUI_NORMAL,
                               true))
        {
            _search[0] = 0;
            vulkui_animate(ui);
        }
    }
    vulkui_search(ui, IdSearch, search, _search, sizeof _search, "Search");

    auto const progress = vulkui_next(&page, vulkui_dp(ui, 4));
    if (state.busy)
        vulkui_progress(ui, IdBusy, progress, -1);

    VulkUIRect const rest{area.x, page.y, area.w, std::max(0.0f, area.y + area.h - page.y)};
    if (state.listed)
        drawApps(ui, rest, state);
    else
        drawNoApps(ui, rest, state);

    if (!_message.empty() && vulkui_message(ui, IdMessage, area, _message.c_str(), nullptr) != VULKUI_WAITING)
        _message.clear();
    // it ends in another thread
    if (state.busy || _attaching)
        vulkui_animate_after(ui, 0.05f);
    return attached;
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
        auto const id = IdApps + static_cast<VulkUIID>(app.pid);
        auto const &theme = *vulkui_theme(ui);
        auto const place = vulkui_next(&list, vulkui_dp(ui, 38));
        bool const isAttached = app == state.attached;
        bool const clicked = vulkui_clicked(ui, id, place) && !state.busy;
        vulkui_draw_rect(ui,
                         place,
                         vulkui_dp(ui, 8),
                         isAttached               ? theme.secondary_container
                         : vulkui_is_held(ui, id) ? theme.surface_container_highest
                                                  : theme.surface_container);
        float const pad = vulkui_dp(ui, 12);
        float const pidWidth = vulkui_dp(ui, 48);
        vulkui_label(ui,
                     VULKUI_BODY_MEDIUM,
                     {place.x + pad, place.y, place.w - 2 * pad - pidWidth, place.h},
                     VULKUI_LEFT,
                     isAttached ? theme.on_secondary_container : theme.on_surface,
                     app.name.c_str(),
                     false);
        vulkui_label(ui,
                     VULKUI_LABEL_SMALL,
                     {place.x + place.w - pad - pidWidth, place.y, pidWidth, place.h},
                     VULKUI_RIGHT,
                     theme.on_surface_variant,
                     pid.c_str(),
                     false);
        if (clicked)
        {
            _attaching = true;
            _message.clear();
            _target.attach(app);
            vulkui_animate(ui);
        }
    }
    vulkui_scroll_end(ui, IdList, &list);

    float const bar = vulkui_dp(ui, 8);
    vulkui_scrollbar(ui, IdListBar, {area.x + area.w - bar, area.y, bar, area.h}, IdList);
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
    if (vulkui_button(ui, IdRetry, vulkui_next(&page, vulkui_dp(ui, 48)), "Try again", VULKUI_PRIMARY, true))
        _target.refresh();
}

} // namespace Sonne
