#include "Compact.hpp"

#include <algorithm>
#include <vulkui/adaptive.h>

namespace Sonne
{

bool compactButton(VulkUI *ui, VulkUIID id, VulkUIRect place, CompactButton const &button)
{
    auto const &theme = *vulkui_theme(ui);
    bool const clicked = vulkui_clicked(ui, id, place) && !button.disabled;
    bool const held = vulkui_is_held(ui, id) && !button.disabled;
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

    float const size = vulkui_dp(ui, 18);
    float const gap = vulkui_dp(ui, 4);
    if (button.icon && !button.label)
    {
        vulkui_icon(ui,
                    button.icon,
                    {place.x + (place.w - size) / 2, place.y + (place.h - size) / 2, size, size},
                    content);
    }
    else if (button.label)
    {
        float const space = button.icon ? size + gap : 0;
        float const width = std::min(vulkui_text_width(ui, VULKUI_LABEL_MEDIUM, button.label), place.w - space - 2 * gap);
        float const x = place.x + (place.w - width - space) / 2;
        if (button.icon)
            vulkui_icon(ui, button.icon, {x, place.y + (place.h - size) / 2, size, size}, content);
        // a little more, so that a rounding does not cut it
        vulkui_label(ui, VULKUI_LABEL_MEDIUM, {x + space - 1, place.y, width + 2, place.h}, VULKUI_CENTER, content, button.label, false);
    }
    return clicked;
}

} // namespace Sonne
