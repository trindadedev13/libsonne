#include "Screen.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <vulkui/md3.h>

#include "Scanner.hpp"
#include "VulkUI/Compact.hpp"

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
    IdKeypad,
    IdKeypadHeader,
    IdApps = 0x21000000 // one for each process, by its pid
};

constexpr double AlivePeriod = 1.0; // seconds
constexpr float BarDp = 44.0f;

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
    {
        _panel.stopTyping();
        drawPicker(ui, area, state);
    }
    else
    {
        toFloat = drawScanner(ui, area, state);
        if (toFloat)
            _panel.stopTyping(); // the other window needs it
        if (_panel.isTyping())
            drawKeypad(ui, area);
        else
            _draggingKeypad = false;
    }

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
    float const icon = vulkui_dp(ui, 40);
    VulkUIColumn page{area.x + gap, area.y, area.w - 2 * gap, vulkui_dp(ui, 4)};

    auto const title = vulkui_next(&page, vulkui_dp(ui, BarDp));
    vulkui_label(ui, VULKUI_TITLE_MEDIUM, title, VULKUI_LEFT, theme.on_background, "Attach to a process", false);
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

void Screen::drawKeypad(VulkUI *ui, VulkUIRect area)
{
    VulkUIRect place{_keypadX, _keypadY, vulkui_dp(ui, Keypad::WidthDp), vulkui_dp(ui, Keypad::HeightDp)};
    float const header = vulkui_dp(ui, Keypad::HeaderDp + 6);
    float const margin = vulkui_dp(ui, 16);
    if (_keypadX < 0)
    {
        place.x = area.x + area.w - place.w - margin;
        place.y = area.y + area.h - place.h - 3 * margin;
    }
    place.x = std::clamp(place.x, area.x, std::max(area.x, area.x + area.w - place.w));
    place.y = std::clamp(place.y, area.y, std::max(area.y, area.y + area.h - place.h));

    if (!vulkui_popup_begin(ui, IdKeypad, place))
        return;
    VulkUIRect const handle{place.x, place.y, place.w, header};
    vulkui_clicked(ui, IdKeypadHeader, handle); // so that nothing else takes the finger
    if (auto const *touch = vulkui_touch(ui))
    {
        if (touch->pressed && vulkui_touches(ui, handle))
        {
            _draggingKeypad = true;
            _grabX = touch->x - place.x;
            _grabY = touch->y - place.y;
        }
        else if (_draggingKeypad && touch->down)
        {
            _keypadX = std::max(0.0f, touch->x - _grabX);
            _keypadY = std::max(0.0f, touch->y - _grabY);
            vulkui_animate(ui);
        }
        if (!touch->down)
            _draggingKeypad = false;
    }
    _keypad.draw(ui, place);
    vulkui_popup_end(ui);
}

bool Screen::drawScanner(VulkUI *ui, VulkUIRect area, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    float const height = vulkui_dp(ui, BarDp);
    float const icon = vulkui_dp(ui, 40);
    float const side = vulkui_dp(ui, 4);
    float const y = area.y + (height - icon) / 2;

    bool const back = m3_icon_button(ui, IdBack, {area.x + side, y, icon, icon}, VULKUI_ICON_ARROW_BACK, nullptr);
    bool const toFloat =
        m3_icon_button(ui, IdFloat, {area.x + area.w - side - icon, y, icon, icon}, VULKUI_ICON_OPEN_IN_NEW, nullptr);
    float const x = area.x + side + icon + side;
    float const width = area.w - 2 * (side + icon + side);
    vulkui_label(ui, VULKUI_TITLE_SMALL, {x, y, width, icon * 0.55f}, VULKUI_LEFT, theme.on_background, state.attached.name.c_str(), false);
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

    if (!back && _panel.isTyping() && vulkui_back_pressed(ui))
    {
        _panel.stopTyping();
        vulkui_animate(ui);
    }
    else if (back || vulkui_back_pressed(ui))
    {
        _choosing = true;
        _target.refresh();
        vulkui_animate(ui);
    }
    return toFloat;
}

} // namespace Sonne
