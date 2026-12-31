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

struct SavedAddress
{
    Addr address;
    std::size_t size;

    bool operator==(SavedAddress const &) const = default;
};

struct State
{
    bool scanning;
    std::size_t resultCount;
    std::size_t savedCount;
    std::size_t activeSize; // of the results
    std::string status;
};

State state();

// Up to count entries, from first on.
std::vector<Addr> results(std::size_t first, std::size_t count);
std::vector<SavedAddress> saved(std::size_t first, std::size_t count);

bool makePattern(char const *text, int kind, std::size_t size, Pattern &out, std::string &error);

// What a key of the on-screen keypad (see Str::KeypadKeys) does to the text.
void pressKey(char *text, std::size_t textSize, char const *key, int kind);

void setStatus(std::string text);
void clearResults();
void startInitialScan(Process &, Pattern pattern, std::size_t size);
void startRefineScan(Process &, Pattern pattern, std::size_t size);

void save(Addr address, std::size_t size);
void saveAllResults();
void removeSaved(SavedAddress const &entry);

// The bytes at a saved address, as "01 02 ", or Str::Unreadable.
bool readHex(Process &, SavedAddress const &entry, std::string &out);

} // namespace Sonne::Scanner
