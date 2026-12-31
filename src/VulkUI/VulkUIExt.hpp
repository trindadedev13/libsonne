#pragma once

#include <vulkui/vulkui.h>

/**
 * What VulkUI does not have. As its adaptive widgets, these have the look that vulkui_adaptive()
 * chose for the frame: Material 3 or Liquid Glass.
 */
namespace Sonne::VulkUIExt
{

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
