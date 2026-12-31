#include "Keypad.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <vulkui/adaptive.h>

#include "VulkUIExt.hpp"
#include "Scanner.hpp"
#include "Strings.hpp"

namespace Sonne
{

namespace
{

enum Id : VulkUIID
{
    IdDone = 0x28000000,
    IdKeys // one for each
};

} // namespace

void Keypad::open(void const *owner, std::string const &text, int kind)
{
    std::lock_guard const lock{_mutex};
    _owner = owner;
    _kind = kind;
    std::snprintf(_text, sizeof _text, "%s", text.c_str());
    ++_revision;
}

void Keypad::close()
{
    std::lock_guard const lock{_mutex};
    if (_owner)
        ++_revision;
    _owner = nullptr;
}

void Keypad::close(void const *owner)
{
    std::lock_guard const lock{_mutex};
    if (!owner || _owner != owner)
        return;
    _owner = nullptr;
    ++_revision;
}

bool Keypad::isOpen() const
{
    std::lock_guard const lock{_mutex};
    return _owner != nullptr;
}

bool Keypad::isOpen(void const *owner) const
{
    std::lock_guard const lock{_mutex};
    return owner && _owner == owner;
}

void Keypad::sync(void const *owner, char *text, std::size_t size, int kind)
{
    std::lock_guard const lock{_mutex};
    if (_owner != owner)
        return;
    _kind = kind;
    std::snprintf(text, size, "%s", _text);
}

int Keypad::revision() const
{
    std::lock_guard const lock{_mutex};
    return _revision;
}

void Keypad::draw(VulkUI *ui, VulkUIRect all)
{
    auto const &theme = *vulkui_theme(ui);
    float const radius = vulkui_dp(ui, 16);
    float const pad = vulkui_dp(ui, 8);
    float const gap = vulkui_dp(ui, 4);
    float const header = vulkui_dp(ui, HeaderDp);
    float const line = vulkui_dp(ui, 34);

    vulkui_draw_rect(ui, all, radius, theme.surface_container);
    vulkui_draw_outline(ui, all, radius, vulkui_dp(ui, 1), theme.outline_variant);
    vulkui_draw_rect(ui,
                     {all.x + (all.w - vulkui_dp(ui, 28)) / 2, all.y + vulkui_dp(ui, 7), vulkui_dp(ui, 28), vulkui_dp(ui, 3)},
                     vulkui_dp(ui, 1.5f),
                     theme.outline);

    char text[sizeof _text];
    bool isAddress = false;
    {
        std::lock_guard const lock{_mutex};
        isAddress = _kind == Scanner::KindAddress;
        std::copy(std::begin(_text), std::end(_text), text);
    }
    VulkUIRect const top{all.x + pad, all.y + header, all.w - 2 * pad, line};
    VulkUIRect const box{top.x, top.y, top.w - line - gap, line};
    vulkui_draw_rect(ui, box, vulkui_dp(ui, 10), theme.surface_container_highest);
    vulkui_label(ui, VULKUI_TITLE_MEDIUM, {box.x + pad, box.y, box.w - 2 * pad, box.h}, VULKUI_RIGHT, theme.on_surface, text, false);
    if (VulkUIExt::button(ui, IdDone, {box.x + box.w + gap, top.y, line, line}, {.icon = VULKUI_ICON_CHECK, .look = VulkUIExt::Look::Filled}))
        close();

    float const y = top.y + line + gap;
    float const height = (all.y + all.h - pad - y - 3 * gap) / 4;
    int const columns = isAddress ? 5 : 4;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < columns; ++col)
        {
            auto const *key = isAddress ? Str::HexKeys[row][col] : Str::KeypadKeys[row][col];
            VulkUIExt::Button look{.label = key, .look = col >= 3 || row == 3 ? VulkUIExt::Look::Tonal : VulkUIExt::Look::Outlined};
            if (isAddress && (key == Str::KeyDel || key == Str::KeyClear))
            {
                // the words do not fit
                look.label = nullptr;
                look.icon = key == Str::KeyDel ? VULKUI_ICON_BACKSPACE : VULKUI_ICON_DELETE;
            }
            VulkUIRect const place{top.x, y + static_cast<float>(row) * (height + gap), top.w, height};
            if (!VulkUIExt::button(ui,
                               IdKeys + static_cast<VulkUIID>(row * 5 + col),
                               vulkui_split(place, col, columns, gap),
                               look))
                continue;
            std::lock_guard const lock{_mutex};
            Scanner::pressKey(_text, sizeof _text, key, _kind);
            ++_revision;
            vulkui_animate(ui);
        }
}

} // namespace Sonne
