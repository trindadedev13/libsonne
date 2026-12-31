#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Process.hpp"

/**
 * The memory scanner behind the overlay, without any UI.
 * Every function can be called from any thread.
 */
namespace Sonne::Scanner
{

enum Kind : int
{
    KindSigned,
    KindUnsigned,
    KindFloat
};

using Pattern = std::array<std::uint8_t, 8>;

// What a value in the memory may be, as the "Value Type" of Cheat Engine.
struct Type
{
    char const *name;
    std::size_t size;
    int kind;
};

inline constexpr std::array<Type, 10> Types{{{"Int8", 1, KindSigned},
                                             {"Int16", 2, KindSigned},
                                             {"Int32", 4, KindSigned},
                                             {"Int64", 8, KindSigned},
                                             {"UInt8", 1, KindUnsigned},
                                             {"UInt16", 2, KindUnsigned},
                                             {"UInt32", 4, KindUnsigned},
                                             {"UInt64", 8, KindUnsigned},
                                             {"Float", 4, KindFloat},
                                             {"Double", 8, KindFloat}}};
inline constexpr int DefaultType = 2; // Int32

struct Entry
{
    Addr address;
    std::size_t size;
    int kind; // how to show it
    bool frozen = false; // only the saved ones

    // it is the same one, even if it is shown in another way
    bool operator==(Entry const &other) const
    {
        return address == other.address && size == other.size;
    }
};

struct State
{
    bool scanning;
    std::size_t resultCount;
    std::size_t savedCount;
    std::size_t activeSize; // of the results
    int activeKind;
    int changes; // how many times reset() worked
    std::string status;
};

State state();

// Up to count entries, from first on.
std::vector<Entry> results(std::size_t first, std::size_t count);
std::vector<Entry> saved(std::size_t first, std::size_t count);

bool makePattern(char const *text, int kind, std::size_t size, Pattern &out, std::string &error);

// What a key of the on-screen keypad (see Str::KeypadKeys) does to the text.
void pressKey(char *text, std::size_t textSize, char const *key, int kind);

void setStatus(std::string text);
void clearResults();
// For another process: runs change(), while nothing here uses the old one, and if it returns true
// forgets every address. False if it did not, or if there is a scan running.
bool reset(std::function<bool()> const &change);
void startInitialScan(Process &, Pattern pattern, std::size_t size, int kind);
void startRefineScan(Process &, Pattern pattern, std::size_t size);

void save(Entry const &entry);
void saveAllResults();
void removeSaved(Entry const &entry);
void removeAllSaved();
// Shows a saved address as another type. If it was frozen, it stays so.
void changeSaved(Process &, Entry const &before, Entry const &after);

// While a saved address is frozen, a thread writes its value again and again, so that the game can
// not change it. It is the value that is there now, or the one of the next writeValue().
void setFrozen(Process &, Entry const &entry, bool frozen);

int typeOf(Entry const &entry); // index of Types

// The value that is there now, in a way that makePattern() understands. False: it can not be read.
bool readValue(Process &, Entry const &entry, std::string &out);

// The type and the value, as "Int32: 513", or Str::Unreadable. False: the same.
bool describe(Process &, Entry const &entry, std::string &out);

// Changes the value in the memory; text is as in makePattern(). The status tells how it went.
bool writeValue(Process &, Entry const &entry, char const *text);

} // namespace Sonne::Scanner
