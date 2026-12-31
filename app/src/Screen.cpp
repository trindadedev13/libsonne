#include "Screen.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>
#include <utility>
#include <vulkui/adaptive.h>

namespace Sonne
{

namespace
{

enum Id : VulkUIID
{
    IdPage = 1,
    IdSearch,
    IdBusy,
    IdMessage,
    IdRetry,
    IdPull,
    IdBackground,
    IdApps = 0x10000000 // one for each process, by its pid
};

// dp, as the lists of iOS
constexpr float RowDp = 64;
constexpr float RadiusDp = 26;
constexpr float SideDp = 17;
constexpr float IconDp = 42;
constexpr float RefreshDp = 48; // the space of the spinner

bool matches(std::string_view name, std::string_view search)
{
    auto const same = [](unsigned char a, unsigned char b)
    {
        return std::tolower(a) == std::tolower(b);
    };
    return search.empty() || !std::ranges::search(name, search, same).empty();
}

// A part of a group: the rounded corners are only where it begins and where it ends.
void drawCard(VulkUI *ui, VulkUIRect place, bool isFirst, bool isLast, VulkUIColor color)
{
    float const radius = vulkui_dp(ui, RadiusDp);
    float const top = isFirst ? radius : 0;
    float const bottom = isLast ? radius : 0;
    float const radii[]{top, top, bottom, bottom};
    vulkui_draw_smooth(ui, place, radii, color, color);
}

// Returns where it is.
VulkUIRect drawHeader(VulkUI *ui, VulkUIColumn *page, char const *title)
{
    float const side = vulkui_dp(ui, SideDp);
    page->y += vulkui_dp(ui, 8);
    auto place = vulkui_next(page, vulkui_dp(ui, 28));
    place.x += side;
    place.w -= 2 * side;
    vulkui_label(ui, VULKUI_GLASS_BODY, place, VULKUI_LEFT, vulkui_theme(ui)->on_surface_variant, title, true);
    page->y -= vulkui_dp(ui, 4);
    return place;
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

    if (!state.busy)
        _refreshing = false;

    VulkUIItem refresh{};
    refresh.label = "Refresh";
    refresh.icon = VULKUI_ICON_REFRESH;
    refresh.disabled = state.busy;
    VulkUIPage look{};
    look.title = "Sonne";
    look.actions = &refresh;
    look.n = 1;

    auto page = vulkui_page_begin(ui, IdPage, &look);
    page.gap = vulkui_dp(ui, 8);
    float refreshY = page.y;
    if (state.listed)
    {
        vulkui_search(ui, IdSearch, vulkui_next(&page, vulkui_dp(ui, 44)), _search, sizeof _search, "Search");
        refreshY = page.y;
        page.y += vulkui_spring(ui, IdPull, 1, _refreshing ? vulkui_dp(ui, RefreshDp) : 0, VULKUI_SPRING_FLAT);
        drawApps(ui, &page, state);
    }
    else
    {
        drawNoApps(ui, &page, state);
    }
    page.y += frame->inset_keyboard;
    bool ask = vulkui_page_end(ui, IdPage, &page, &look) == 0;
    if (state.listed)
        ask |= vulkui_pull_to_refresh(ui, IdPull, {0, refreshY, frame->width, frame->height - refreshY}, IdPage, &_refreshing);
    if (ask && !state.busy)
    {
        _refreshing = true;
        _target.refresh();
        vulkui_animate(ui);
    }

    auto area = vulkui_page_area(ui, false);
    area.h = std::min(area.h, frame->height - frame->inset_keyboard);
    if (!_message.empty() && vulkui_message(ui, IdMessage, area, _message.c_str(), nullptr) != VULKUI_WAITING)
        _message.clear();
    // it ends in another thread
    if (state.busy || _attaching)
        vulkui_animate_after(ui, 0.05f);
    return attached;
}

void Screen::drawApps(VulkUI *ui, VulkUIColumn *page, Target::State const &state)
{
    std::vector<std::string> packages;
    for (auto const &app : state.apps)
        packages.push_back(packageOf(app.name));
    _apps.load(packages);
    if (_apps.loading())
        vulkui_animate_after(ui, 0.05f);

    std::array<std::vector<RunningApp const *>, 3> found; // by kind
    for (auto const &app : state.apps)
    {
        auto const *info = _apps.info(packageOf(app.name));
        if (!info)
            return; // soon; without it the list would jump
        if (matches(app.name, _search) || matches(info->label, _search))
            found[static_cast<std::size_t>(info->kind)].push_back(&app);
    }
    auto const &[games, apps, background] = found;

    auto const &theme = *vulkui_theme(ui);
    if (games.empty() && apps.empty() && background.empty())
        vulkui_label(ui,
                     VULKUI_GLASS_BODY,
                     vulkui_next(page, vulkui_dp(ui, 120)),
                     VULKUI_CENTER,
                     theme.on_surface_variant,
                     _search[0] ? "No results" : "No app is running",
                     false);
    if (!games.empty())
    {
        drawHeader(ui, page, "Games");
        drawGroup(ui, page, games, state);
    }
    if (!apps.empty())
    {
        drawHeader(ui, page, "Apps");
        drawGroup(ui, page, apps, state);
    }
    if (!background.empty())
    {
        // there may be many of them, and what is searched has to be seen
        bool const canHide = !_search[0] && (!games.empty() || !apps.empty());
        auto const title = "Background (" + std::to_string(background.size()) + ")";
        auto const place = drawHeader(ui, page, title.c_str());
        if (canHide)
        {
            float const size = vulkui_dp(ui, 24);
            vulkui_icon(ui,
                        _showBackground ? VULKUI_ICON_EXPAND_LESS : VULKUI_ICON_EXPAND_MORE,
                        {place.x + place.w - size, place.y + (place.h - size) / 2, size, size},
                        theme.primary);
            float const more = vulkui_dp(ui, 8); // for the finger
            if (vulkui_clicked(ui, IdBackground, {place.x, place.y - more, place.w, place.h + 2 * more}))
            {
                _showBackground = !_showBackground;
                vulkui_animate(ui);
            }
        }
        if (_showBackground || !canHide)
            drawGroup(ui, page, background, state);
    }
}

void Screen::drawGroup(VulkUI *ui, VulkUIColumn *page, std::vector<RunningApp const *> const &apps, Target::State const &state)
{
    float const row = vulkui_dp(ui, RowDp);
    auto const group = vulkui_next(page, row * static_cast<float>(apps.size()));
    drawCard(ui, group, true, true, vulkui_theme(ui)->surface_container);
    for (std::size_t i = 0; i < apps.size(); ++i)
    {
        VulkUIRect const place{group.x, group.y + row * static_cast<float>(i), group.w, row};
        if (place.y + row >= 0 && place.y <= vulkui_current_frame(ui)->height)
            drawApp(ui, place, i == 0, i + 1 == apps.size(), *apps[i], state);
    }
}

void Screen::drawApp(VulkUI *ui, VulkUIRect place, bool isFirst, bool isLast, RunningApp const &app, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    auto const id = IdApps + static_cast<VulkUIID>(app.pid);
    auto const package = packageOf(app.name);
    auto const &label = _apps.info(package)->label;
    auto const pid = std::to_string(app.pid);
    if (vulkui_clicked(ui, id, place) && !state.busy)
    {
        _attaching = true;
        _message.clear();
        _target.attach(app);
        vulkui_animate(ui);
    }
    if (vulkui_is_held(ui, id))
        drawCard(ui, place, isFirst, isLast, theme.surface_container_highest);

    float const side = vulkui_dp(ui, SideDp);
    float const icon = vulkui_dp(ui, IconDp);
    drawIcon(ui, {place.x + side, place.y + (place.h - icon) / 2, icon, icon}, package);

    float const mark = vulkui_dp(ui, 22);
    VulkUIRect const end{place.x + place.w - side - mark, place.y + (place.h - mark) / 2, mark, mark};
    if (app == state.attached)
        vulkui_icon(ui, VULKUI_ICON_CHECK, end, theme.primary);
    else
        vulkui_icon(ui, VULKUI_ICON_CHEVRON_RIGHT, end, theme.outline);

    float const x = place.x + side + icon + vulkui_dp(ui, 13);
    float const width = end.x - vulkui_dp(ui, 8) - x;
    float const inset = vulkui_dp(ui, 10);
    float const middle = place.h * 0.54f;
    vulkui_label(ui,
                 VULKUI_GLASS_BODY,
                 {x, place.y + inset, width, middle - inset},
                 VULKUI_LEFT,
                 theme.on_surface,
                 label.empty() ? app.name.c_str() : label.c_str(),
                 false);
    vulkui_label(ui,
                 VULKUI_GLASS_FOOTNOTE,
                 {x, place.y + middle, width, place.h - middle - inset},
                 VULKUI_LEFT,
                 theme.on_surface_variant,
                 (label.empty() ? "PID " + pid : app.name + " \u00B7 " + pid).c_str(),
                 false);
    if (!isLast)
    {
        float const thin = std::max(1.0f, std::round(vulkui_dp_exact(ui, 0.8f)));
        vulkui_draw_rect(ui, {x, place.y + place.h - thin, place.x + place.w - side - x, thin}, 0, theme.outline_variant);
    }
}

void Screen::drawIcon(VulkUI *ui, VulkUIRect place, std::string const &package)
{
    auto found = _icons.find(package);
    if (found == _icons.end())
        if (auto const *pixels = _apps.icon(package))
            found = _icons.emplace(package, pixels->empty() ? 0 : vulkui_image_create(ui, pixels->data(), AppSource::IconSize, AppSource::IconSize)).first;
    if (found != _icons.end() && found->second)
    {
        vulkui_draw_image(ui, found->second, place, 0); // it already has the shape of the phone
        return;
    }
    auto const &theme = *vulkui_theme(ui);
    float const size = place.w * 0.6f;
    float const radius = place.w * 0.23f;
    float const radii[]{radius, radius, radius, radius};
    vulkui_draw_smooth(ui, place, radii, theme.surface_container_highest, theme.surface_container_highest);
    vulkui_icon(ui, VULKUI_ICON_PACKAGE_2, {place.x + (place.w - size) / 2, place.y + (place.h - size) / 2, size, size}, theme.on_surface_variant);
}

void Screen::drawNoApps(VulkUI *ui, VulkUIColumn *page, Target::State const &state)
{
    auto const &theme = *vulkui_theme(ui);
    auto const line = [&](VulkUIFont font, float height, VulkUIColor color, char const *text, bool bold = false)
    {
        vulkui_label(ui, font, vulkui_next(page, vulkui_dp(ui, height)), VULKUI_CENTER, color, text, bold);
    };
    bool const waiting = state.busy || !state.messages;

    page->y += vulkui_current_frame(ui)->height * 0.14f;
    auto const top = vulkui_next(page, vulkui_dp(ui, 64));
    if (waiting)
    {
        float const size = vulkui_dp(ui, 36);
        vulkui_spinner(ui, IdBusy, {top.x + (top.w - size) / 2, top.y + (top.h - size) / 2, size, size});
        line(VULKUI_GLASS_TITLE_2, 32, theme.on_background, "Waiting for Root", true);
        line(VULKUI_GLASS_SUBHEADLINE, 22, theme.on_surface_variant, "Allow it if the phone asks.");
        return;
    }
    vulkui_icon(ui, VULKUI_ICON_LOCK | VULKUI_ICON_FILLED, top, theme.on_surface_variant);
    line(VULKUI_GLASS_TITLE_2, 32, theme.on_background, "Sonne Needs Root", true);
    line(VULKUI_GLASS_SUBHEADLINE, 22, theme.on_surface_variant, "Allow it in Magisk or KernelSU and try again.");
    line(VULKUI_GLASS_FOOTNOTE, 20, theme.error, state.message.c_str());
    page->y += vulkui_dp(ui, 12);
    float const width = std::min(page->w, vulkui_dp(ui, 220));
    auto const button = vulkui_next(page, vulkui_dp(ui, 50));
    if (vulkui_button(ui, IdRetry, {button.x + (button.w - width) / 2, button.y, width, button.h}, "Try Again", VULKUI_PRIMARY, true))
        _target.refresh();
}

} // namespace Sonne
