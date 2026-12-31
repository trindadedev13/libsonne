#include "VulkUIExt.hpp"

#include <algorithm>

namespace Sonne::VulkUIExt
{

namespace
{

constexpr uint32_t AccentColor = 0x2193F3;

// The icon and the label, in the middle.
void contents(VulkUI *ui, VulkUIRect place, Button const &button, VulkUIFont font, bool bold, VulkUIColor color)
{
    float const size = std::min(vulkui_dp(ui, 18), place.h);
    float const gap = vulkui_dp(ui, 4);
    float const y = place.y + (place.h - size) / 2;
    if (!button.label)
    {
        if (button.icon)
            vulkui_icon(ui, button.icon, {place.x + (place.w - size) / 2, y, size, size}, color);
        return;
    }

    float const space = button.icon ? size + gap : 0;
    // bold is a bit wider
    float const wanted = vulkui_text_width(ui, font, button.label) * (bold ? 1.08f : 1.0f);
    float const width = std::min(wanted, place.w - space - 2 * gap);
    float const x = place.x + (place.w - width - space) / 2;
    if (button.icon)
        vulkui_icon(ui, button.icon, {x, y, size, size}, color);
    // a little more, so that a rounding does not cut it
    vulkui_label(ui, font, {x + space - 1, place.y, width + 2, place.h}, VULKUI_CENTER, color, button.label, bold);
}

void drawMaterial(VulkUI *ui, VulkUIRect place, Button const &button, bool held)
{
    auto const &theme = *vulkui_theme(ui);
    float const radius = std::min(vulkui_dp(ui, 10), std::min(place.w, place.h) / 2);

    VulkUIColor const behind = theme.surface_container;
    VulkUIColor fill = 0;
    VulkUIColor content = theme.primary;
    if (button.look == Look::Filled)
    {
        fill = theme.primary;
        content = theme.on_primary;
    }
    else if (button.look == Look::Tonal)
    {
        fill = theme.secondary_container;
        content = theme.on_secondary_container;
    }
    else if (button.look == Look::Outlined)
    {
        content = theme.on_surface;
    }

    if (button.disabled)
    {
        fill = fill ? vulkui_mix(behind, theme.on_surface, 0.08f) : 0;
        content = vulkui_mix(behind, theme.on_surface, 0.35f);
    }
    if (held)
        fill = vulkui_mix(fill ? fill : behind, content, 0.18f);
    if (fill)
        vulkui_draw_rect(ui, place, radius, fill);
    if (button.look == Look::Outlined)
        vulkui_draw_outline(ui, place, radius, vulkui_dp(ui, 1), theme.outline_variant);
    contents(ui, place, button, VULKUI_LABEL_MEDIUM, false, content);
}

// The ends are round, it grows under the finger, and glass is only for the ones that stand out.
void drawGlass(VulkUI *ui, VulkUIID id, VulkUIRect place, Button const &button, bool held)
{
    auto const &theme = *glass_theme(ui);
    float const press = vulkui_spring(ui, id, 0, held ? 1.0f : 0.0f, VULKUI_SPRING_FAST);
    auto const shape = vulkui_inset(place, -vulkui_dp(ui, 2) * press);
    float const radius = std::min(shape.w, shape.h) / 2;

    VulkUIColor content = theme.label;
    if (button.disabled)
    {
        if (button.look != Look::Text)
            vulkui_draw_rect(ui, shape, radius, theme.fill);
        content = theme.tertiary;
    }
    else if (button.look == Look::Filled)
    {
        glass_surface(ui, shape, radius, GLASS_PROMINENT);
        content = theme.on_accent;
    }
    else if (button.look == Look::Tonal)
    {
        glass_surface(ui, shape, radius, GLASS_REGULAR);
    }
    else if (button.look == Look::Outlined)
    {
        vulkui_draw_rect(ui, shape, radius, theme.fill);
    }
    else
    {
        content = theme.accent;
        if (held)
            vulkui_draw_rect(ui, shape, radius, theme.fill);
    }
    contents(ui, place, button, VULKUI_GLASS_CAPTION, true, content);
}

} // namespace

void useLook(VulkUI *ui, VulkUIAppearance appearance)
{
    VulkUIAdaptive look{};
    look.look = VULKUI_LOOK_GLASS;
    look.appearance = appearance;
    look.accent = AccentColor;
    vulkui_adaptive(ui, &look);
}

void drawWindow(VulkUI *ui, VulkUIRect all, bool isBlurred)
{
    auto const &theme = *vulkui_theme(ui);
    float const radius = vulkui_dp(ui, WindowRadius);
    // the text has to be read over a game that may be white
    auto const back = isBlurred ? vulkui_with_alpha(theme.surface_container, 0.78f) : theme.surface_container;
    vulkui_draw_rect(ui, all, radius, back);
    vulkui_draw_outline(ui, all, radius, vulkui_dp(ui, 1), isBlurred ? vulkui_with_alpha(theme.on_surface, 0.18f) : theme.outline_variant);
}

bool button(VulkUI *ui, VulkUIID id, VulkUIRect place, Button const &button)
{
    bool const clicked = vulkui_clicked(ui, id, place) && !button.disabled;
    bool const held = vulkui_is_held(ui, id) && !button.disabled;
    if (vulkui_is_glass(ui))
        drawGlass(ui, id, place, button, held);
    else
        drawMaterial(ui, place, button, held);
    return clicked;
}

} // namespace Sonne::VulkUIExt
