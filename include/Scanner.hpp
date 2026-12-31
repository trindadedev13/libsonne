#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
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

inline constexpr std::array<std::size_t, 4> Sizes{1, 2, 4, 8};

struct Entry
{
    Addr address;
    std::size_t size;
    int kind; // how to show it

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
void startInitialScan(Process &, Pattern pattern, std::size_t size, int kind);
void startRefineScan(Process &, Pattern pattern, std::size_t size);

void save(Entry const &entry);
void saveAllResults();
void removeSaved(Entry const &entry);

// The value that is there now, in a way that makePattern() understands. False: it can not be read.
bool readValue(Process &, Entry const &entry, std::string &out);

// The value and its bytes, as "513 [01 02 00 00]", or Str::Unreadable. False: the same.
bool describe(Process &, Entry const &entry, std::string &out);

// Changes the value in the memory; text is as in makePattern(). The status tells how it went.
bool writeValue(Process &, Entry const &entry, char const *text);

} // namespace Sonne::Scanner
