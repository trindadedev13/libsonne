#pragma once

#include <mutex>
#include <string>
#include <vulkui/vulkui.h>

namespace Sonne
{

/**
 * The keys to type a number, in a window of its own, for one text at a time.
 * Who has the text calls open() and then sync() in each frame; whoever has windows shows draw() in
 * one while isOpen(). They may be in different threads.
 */
class Keypad
{
public:
    static constexpr float WidthDp = 188.0f;
    static constexpr float HeightDp = 202.0f;
    static constexpr float HeaderDp = 16.0f; // dragging from here moves it

    // owner: any address of who has the text. kind: one of Scanner::Kind.
    void open(void const *owner, std::string const &text, int kind);
    void close();
    // Only if it is of this one.
    void close(void const *owner);
    bool isOpen() const;
    bool isOpen(void const *owner) const;

    // Puts in text what was typed for this owner.
    void sync(void const *owner, char *text, std::size_t size, int kind);

    // It changes with each key, and when it opens or closes: then the other windows are old.
    int revision() const;

    // Between vulkui_begin() and vulkui_end().
    void draw(VulkUI *, VulkUIRect all, bool isBlurred = false);

private:
    mutable std::mutex _mutex;
    void const *_owner = nullptr; // nullptr: it is closed
    char _text[96] = "";
    int _kind = 0;
    int _revision = 0;
};

} // namespace Sonne
