#include "MotionAction.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Sonne
{

namespace
{

// After the vtable. The action is one of the first fields, and a MotionEvent is larger than this.
constexpr std::size_t FirstOffset = sizeof(void *);
constexpr std::size_t LastOffset = 160;

std::atomic<std::size_t> g_offset{0}; // 0: not known yet

int32_t read(AInputEvent const *event, std::size_t offset)
{
    int32_t value;
    std::memcpy(&value, reinterpret_cast<char const *>(event) + offset, sizeof value);
    return value;
}

void write(AInputEvent *event, std::size_t offset, int32_t value)
{
    std::memcpy(reinterpret_cast<char *>(event) + offset, &value, sizeof value);
}

// Writes and tells if it was the action; if not, puts back what was there.
bool tryOffset(AInputEvent *event, std::size_t offset, int32_t action)
{
    auto const before = read(event, offset);
    write(event, offset, action);
    if (AMotionEvent_getAction(event) == action)
        return true;
    write(event, offset, before);
    return false;
}

} // namespace

bool setMotionAction(AInputEvent *event, int32_t action)
{
    auto const current = AMotionEvent_getAction(event);
    if (current == action)
        return true; // and nothing could be learned from it

    if (auto const known = g_offset.load(std::memory_order_relaxed))
        return tryOffset(event, known, action);

    for (auto offset = FirstOffset; offset <= LastOffset; offset += sizeof(int32_t))
    {
        if (read(event, offset) == current && tryOffset(event, offset, action))
        {
            g_offset.store(offset, std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

} // namespace Sonne
