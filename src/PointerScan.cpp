#include "PointerScan.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <unordered_set>

namespace Sonne
{

namespace
{

constexpr std::size_t ChunkSize = 1 << 20;
constexpr std::size_t MaxNodes = 50'000; // of a level: the ones with the smallest offsets
constexpr std::size_t MaxLinks = 8;      // of a pointer: an object may have more than one way
constexpr std::size_t MaxPerPointer = 32; // paths that start at the same place
constexpr std::uint64_t TagMask = 0x00FF'FFFF'FFFF'FFFF; // see Scanner::addressOf()

// In the memory of this process an address that is kept here would be one more pointer. This is not
// where it points, and keeps the order.
struct Hidden
{
    std::uint64_t bits = 0;

    Hidden() = default;
    explicit Hidden(Addr address)
        : bits{static_cast<std::uint64_t>(address) << 4}
    {
    }
    Addr get() const
    {
        return static_cast<Addr>(bits >> 4);
    }
    auto operator<=>(Hidden const &) const = default;
};

struct Hit
{
    Hidden at;
    Hidden value;    // where it points
    Addr offset = 0; // from there to the nearest one of the level before
};

struct Link
{
    std::uint32_t node;
    std::uint32_t offset;
};

struct Node
{
    Hidden at;
    std::uint32_t first = 0; // of the links
    std::uint32_t count = 0;
};

// Quickly tells that a value is not near any of the addresses, which is what most of them are.
class Pages
{
public:
    void add(Addr from, Addr to)
    {
        for (auto page = from >> Shift; page <= to >> Shift; ++page)
            _bits[page % Count / 64] |= std::uint64_t{1} << page % 64;
    }
    bool mayHave(Addr address) const
    {
        auto const page = address >> Shift;
        return _bits[page % Count / 64] >> page % 64 & 1;
    }

private:
    static constexpr int Shift = 12;
    static constexpr std::size_t Count = 1 << 22; // of bits
    std::vector<std::uint64_t> _bits = std::vector<std::uint64_t>(Count / 64);
};

bool mayHavePointers(Region const &region)
{
    // Java moves its objects, and nothing starts at a stack
    static constexpr char const *Skipped[] = {"/dev/", "/system/", "/vendor/", "/apex/", "/product/", "[stack", "[anon:dalvik-", "[anon:stack_and_tls"};
    return region.isReadable && region.isWritable && region.isPrivate &&
           std::ranges::none_of(Skipped, [&](char const *start)
                                { return region.path.starts_with(start); });
}

class Search
{
public:
    Search(Process &process, Addr address, std::vector<std::pair<Addr, Addr>> const &ignored, PointerScan::Progress const &progress)
        : _process{process},
          _ignored{ignored},
          _progress{progress},
          _libraries{process.libraries()},
          _regions{process.regions()}
    {
        std::ranges::sort(_libraries, {}, &Library::base);
        // in a game of 32 bits everything is there
        if (std::ranges::all_of(_regions, [](Region const &r)
                                { return r.end <= Addr{1} << 32 || r.path.starts_with("["); }))
            _width = 4;
        std::erase_if(_regions, [](Region const &r)
                      { return !mayHavePointers(r); });
        _nodes.push_back({Hidden{address}});
        _seen.insert(Hidden{address}.bits);
    }

    std::vector<PointerPath> run()
    {
        if (auto const *library = libraryOf(_nodes[0].at.get()))
        {
            // nothing to follow
            add(*library, _nodes[0].at.get(), {});
            return std::move(_paths);
        }

        std::size_t first = 0; // of the level before
        for (int level = 1; level <= PointerScan::MaxLevels && first < _nodes.size(); ++level)
        {
            auto const last = _nodes.size();
            _level = level;
            bool const goesOn = findPointers(first, last);
            addLevel(first, last);
            first = last;
            // with this many, longer ones are only more chances to be wrong
            if (!goesOn || _paths.size() >= PointerScan::MaxPaths / 4)
                break;
        }
        return std::move(_paths);
    }

private:
    Library const *libraryOf(Addr address) const
    {
        auto const next = std::ranges::upper_bound(_libraries, address, {}, &Library::base);
        if (next == _libraries.begin())
            return nullptr;
        auto const &library = *std::prev(next);
        return address - library.base < library.size ? &library : nullptr;
    }

    // Everything that points to one of the nodes, or a bit before.
    bool findPointers(std::size_t first, std::size_t last)
    {
        _hits.clear();
        _starts.clear();
        std::sort(_nodes.begin() + static_cast<std::ptrdiff_t>(first), _nodes.end(), [](Node const &a, Node const &b)
                  { return a.at < b.at; });
        Pages pages;
        for (auto i = first; i < last; ++i)
        {
            auto const at = _nodes[i].at.get();
            pages.add(at - std::min(at, PointerScan::MaxOffset), at);
        }

        std::vector<std::uint8_t> chunk(ChunkSize);
        for (auto const &region : _regions)
            for (auto at = region.start; at < region.end; at += ChunkSize)
            {
                if (!_progress(_level, _paths.size() + _starts.size()))
                    return false;
                auto const got = _process.readMemory(at, chunk.data(), std::min<Addr>(ChunkSize, region.end - at));
                if (got <= 0)
                    continue;
                auto const size = static_cast<std::size_t>(got);
                if (_width == 8)
                    check<std::uint64_t>(at, chunk, size, pages, first, last);
                else
                    check<std::uint32_t>(at, chunk, size, pages, first, last);
            }
        return true;
    }

    template <typename T>
    void check(Addr start, std::vector<std::uint8_t> const &chunk, std::size_t size, Pages const &pages, std::size_t first, std::size_t last)
    {
        auto const own = reinterpret_cast<Addr>(chunk.data());
        for (std::size_t i = 0; i + sizeof(T) <= size; i += sizeof(T))
        {
            T bits;
            std::memcpy(&bits, chunk.data() + i, sizeof bits);
            auto const value = static_cast<Addr>(bits & TagMask);
            if (!value || !pages.mayHave(value))
                continue;
            auto const near = lowerBound(first, last, value);
            if (near == last || _nodes[near].at.get() - value > PointerScan::MaxOffset)
                continue;

            auto const at = start + i;
            if (_process.isSelf() && at >= own && at < own + chunk.size())
                continue;
            if (std::ranges::any_of(_ignored, [&](auto const &part)
                                    { return at >= part.first && at < part.second; }))
                continue;
            Hit const hit{Hidden{at}, Hidden{value}, _nodes[near].at.get() - value};
            if (libraryOf(at))
                _starts.push_back(hit);
            else if (!_seen.contains(hit.at.bits))
                _hits.push_back(hit);
        }
        if (_hits.size() > 2 * MaxNodes)
            prune();
    }

    void prune()
    {
        if (_hits.size() <= MaxNodes)
            return;
        std::nth_element(_hits.begin(), _hits.begin() + MaxNodes, _hits.end(), [](Hit const &a, Hit const &b)
                         { return a.offset < b.offset; });
        _hits.resize(MaxNodes);
    }

    std::size_t lowerBound(std::size_t first, std::size_t last, Addr value) const
    {
        auto const begin = _nodes.begin();
        return static_cast<std::size_t>(
            std::lower_bound(begin + static_cast<std::ptrdiff_t>(first),
                             begin + static_cast<std::ptrdiff_t>(last),
                             Hidden{value},
                             [](Node const &node, Hidden const &v)
                             { return node.at < v; }) -
            begin);
    }

    // What was found is the next level, and the ones in a library are the start of a path.
    void addLevel(std::size_t first, std::size_t last)
    {
        std::ranges::sort(_starts, {}, &Hit::offset);
        for (auto const &start : _starts)
        {
            if (_paths.size() >= PointerScan::MaxPaths)
                break;
            std::size_t left = MaxPerPointer;
            std::vector<Addr> pointers;
            auto const value = start.value.get();
            for (auto i = lowerBound(first, last, value); i < last && left && _nodes[i].at.get() - value <= PointerScan::MaxOffset; ++i)
            {
                pointers.assign(1, _nodes[i].at.get() - value);
                follow(start.at.get(), i, pointers, left);
            }
        }

        prune();
        for (auto const &hit : _hits)
        {
            Node node{hit.at, static_cast<std::uint32_t>(_links.size()), 0};
            auto const value = hit.value.get();
            for (auto i = lowerBound(first, last, value);
                 i < last && node.count < MaxLinks && _nodes[i].at.get() - value <= PointerScan::MaxOffset;
                 ++i, ++node.count)
                _links.push_back({static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(_nodes[i].at.get() - value)});
            _seen.insert(hit.at.bits);
            _nodes.push_back(node);
        }
    }

    void follow(Addr start, std::size_t index, std::vector<Addr> &pointers, std::size_t &left)
    {
        if (!index)
        {
            --left;
            add(*libraryOf(start), start, pointers);
            return;
        }
        auto const node = _nodes[index];
        for (std::uint32_t i = 0; i < node.count && left; ++i)
        {
            auto const link = _links[node.first + i];
            pointers.push_back(link.offset);
            follow(start, link.node, pointers, left);
            pointers.pop_back();
        }
    }

    void add(Library const &library, Addr start, std::vector<Addr> const &pointers)
    {
        if (_paths.size() < PointerScan::MaxPaths)
            _paths.push_back({library.name(), library.base, start - library.base, pointers});
    }

    Process &_process;
    std::vector<std::pair<Addr, Addr>> const &_ignored;
    PointerScan::Progress const &_progress;
    std::vector<Library> _libraries; // by their base
    std::vector<Region> _regions;
    std::size_t _width = 8; // of a pointer

    int _level = 0;
    std::vector<Node> _nodes; // the first one is the address; each level is after the one before
    std::vector<Link> _links;
    std::unordered_set<std::uint64_t> _seen;
    std::vector<Hit> _hits;   // of this level
    std::vector<Hit> _starts; // the same, in a library
    std::vector<PointerPath> _paths;
};

} // namespace

std::vector<PointerPath> PointerScan::run(Process &process,
                                          Addr address,
                                          std::vector<std::pair<Addr, Addr>> const &ignored,
                                          Progress const &progress)
{
    auto paths = Search{process, address, ignored, progress}.run();
    std::ranges::stable_sort(paths, [](PointerPath const &a, PointerPath const &b)
                             {
                                 if (a.pointers.size() != b.pointers.size())
                                     return a.pointers.size() < b.pointers.size();
                                 return std::accumulate(a.pointers.begin(), a.pointers.end(), Addr{0}) <
                                        std::accumulate(b.pointers.begin(), b.pointers.end(), Addr{0}); });
    return paths;
}

} // namespace Sonne
