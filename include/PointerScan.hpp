#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Process.hpp"

namespace Sonne
{

// How to get to an address from where a library starts: there is a pointer at library+offset, the
// first of pointers is added to it, there is another one there, and so on. Without pointers, the
// address is library+offset.
struct PointerPath
{
    std::string library;
    Addr base; // of the library, now
    Addr offset;
    std::vector<Addr> pointers;
};

struct PointerScan
{
    // How many pointers were followed back, and how many paths there are. False: stop here, with
    // what was found.
    using Progress = std::function<bool(int level, std::size_t found)>;

    static constexpr int MaxLevels = 5;
    static constexpr Addr MaxOffset = 0x1000; // larger than most of the objects of a game
    static constexpr std::size_t MaxPaths = 1000;

    // Goes back from the address: looks in all the memory for what points a bit before it, then for
    // what points a bit before that, until something is inside of a library. The shortest paths are
    // the first ones. Many of them are only true by chance, until the game runs again.
    // ignored: parts of the memory where there are addresses of the scanner, from and to.
    static std::vector<PointerPath> run(Process &,
                                        Addr address,
                                        std::vector<std::pair<Addr, Addr>> const &ignored,
                                        Progress const &);
};

} // namespace Sonne
