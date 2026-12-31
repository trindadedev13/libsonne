#pragma once

#include <vulkui/adaptive.h>

/**
 * What VulkUI does not have. As its adaptive widgets, these have the look that vulkui_adaptive()
 * chose for the frame: Material 3 or Liquid Glass.
 */
namespace Sonne::VulkUIExt
{

// The look of everything here, in the app and over a game. Call it in each frame, before the rest.
void useLook(VulkUI *, VulkUIAppearance);

// How much of what is behind a window is blurred, in dp.
constexpr float WindowBlur = 14.0f;
constexpr float WindowRadius = 16.0f; // of its corners

// The background of a window that floats, with its border. isBlurred: what is behind it is, so it
// can be seen; if not, it is opaque, to be read over anything.
void drawWindow(VulkUI *, VulkUIRect all, bool isBlurred);

enum class Look
{
    Text,
    Outlined,
    Tonal,
    Filled
};

struct Button
{
    char const *label = nullptr;
    VulkUIIcon icon = 0; // before the label, or alone
    Look look = Look::Text;
    bool disabled = false;
};

// A button exactly as large as its place. The ones of VulkUI are never smaller than what a finger
// needs in a phone, and here there is a game under it. True when clicked.
bool button(VulkUI *, VulkUIID id, VulkUIRect place, Button const &);

} // namespace Sonne::VulkUIExt
