#pragma once

#include <vulkui/vulkui.h>

namespace Sonne
{

enum class Look
{
    Text,
    Outlined,
    Tonal,
    Filled
};

struct CompactButton
{
    char const *label = nullptr;
    VulkUIIcon icon = 0; // before the label, or alone
    Look look = Look::Text;
    bool disabled = false;
};

// A button exactly as large as its place. The ones of Material Design are never smaller than what
// a finger needs in a phone, and here there is a game under it. True when clicked.
bool compactButton(VulkUI *, VulkUIID id, VulkUIRect place, CompactButton const &);

} // namespace Sonne
