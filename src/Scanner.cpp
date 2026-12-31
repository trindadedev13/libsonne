#include "Scanner.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

#include "PointerScan.hpp"
#include "Strings.hpp"

namespace Sonne::Scanner
{

namespace
{

// Never destroyed: the threads below may still be running when the process ends, and destroying a
// condition variable that someone waits for never returns.
auto &g_dataMutex = *new std::mutex;
auto &g_results = *new std::vector<Addr>;
auto &g_saved = *new std::vector<Entry>;
auto &g_found = *new std::vector<Entry>; // by the pointer scan
std::atomic<bool> g_stopped{false};      // the pointer scan
std::size_t g_activeSize = 0;
int g_activeKind = KindSigned;
int g_changes = 0;
auto &g_file = *new std::string; // of the fixed ones
auto &g_status = *new std::string{Str::Ready};
std::atomic<bool> g_scanning{false};

template <typename T>
std::vector<T> slice(std::vector<T> const &all, std::size_t first, std::size_t count)
{
    first = std::min(first, all.size());
    count = std::min(count, all.size() - first);
    return {all.begin() + first, all.begin() + first + count};
}

struct Frozen
{
    Entry entry;
    Pattern bytes;
};
auto &g_frozen = *new std::vector<Frozen>; // all of them are also in g_saved
auto &g_frozenChanged = *new std::condition_variable;
bool g_freezerStarted = false;

constexpr auto FreezePeriod = std::chrono::milliseconds{50};

// g_dataMutex has to be locked, here and in the ones below
void addSaved(Entry const &entry)
{
    if (std::find(g_saved.begin(), g_saved.end(), entry) == g_saved.end())
        g_saved.push_back(entry);
}

auto findFrozen(Entry const &entry)
{
    return std::find_if(g_frozen.begin(), g_frozen.end(), [&](Frozen const &f)
                        { return f.entry == entry; });
}

void unfreeze(Entry const &entry)
{
    if (auto const found = findFrozen(entry); found != g_frozen.end())
        g_frozen.erase(found);
}

bool readBytes(Process &process, Entry const &entry, Pattern &out)
{
    auto const address = addressOf(process, entry);
    return address && process.readMemory(address, out.data(), entry.size) == static_cast<ssize_t>(entry.size);
}

bool writeBytes(Process &process, Entry const &entry, Pattern const &bytes)
{
    auto const address = addressOf(process, entry);
    return address && process.writeMemory(address, bytes.data(), entry.size) == static_cast<ssize_t>(entry.size);
}

// hexadecimal
bool parseAddress(char const *text, Addr &out)
{
    char *end = nullptr;
    errno = 0;
    out = std::strtoull(text, &end, 16);
    return !errno && end != text && !*end && *text != '-';
}

// Only the fixed ones. A line for each one: library, type, offset and pointers, with tabs between
// them.
void writeEntries(std::string const &path, std::vector<Entry> const &entries)
{
    auto const fresh = path + ".new"; // so that the old one is never half written
    bool written = false;
    {
        std::ofstream file{fresh, std::ios::trunc};
        for (auto const &entry : entries)
        {
            if (entry.library.empty())
                continue;
            file << entry.library << '\t' << Types[static_cast<std::size_t>(typeOf(entry))].name
                 << std::format("\t{:X}", entry.offset);
            for (auto const pointer : entry.pointers)
                file << std::format("\t{:X}", pointer);
            file << '\n';
        }
        file.close();
        written = !file.fail();
    }
    if (!written || std::rename(fresh.c_str(), path.c_str()) != 0)
        g_status = Str::ErrFixedFile;
}

void writeFixed()
{
    if (!g_file.empty())
        writeEntries(g_file, g_saved);
}

void writeFound()
{
    if (!g_file.empty())
        writeEntries(g_file + ".found", g_found);
}

std::vector<Entry> readEntries(std::string const &path)
{
    std::vector<Entry> entries;
    std::ifstream file{path};
    for (std::string line; std::getline(file, line);)
    {
        std::istringstream words{line};
        std::string type, number;
        Entry entry{};
        if (!std::getline(words, entry.library, '\t') || entry.library.empty() ||
            !std::getline(words, type, '\t') || !std::getline(words, number, '\t') ||
            !parseAddress(number.c_str(), entry.offset))
            continue;
        auto const *known = std::ranges::find_if(Types, [&](Type const &t)
                                                 { return t.name == type; });
        if (known == Types.end())
            continue;
        entry.size = known->size;
        entry.kind = known->kind;

        bool valid = true;
        for (Addr pointer = 0; valid && std::getline(words, number, '\t');)
        {
            valid = parseAddress(number.c_str(), pointer);
            entry.pointers.push_back(pointer);
        }
        if (valid)
            entries.push_back(std::move(entry));
    }
    return entries;
}

void keepFrozen(Process &process)
{
    std::unique_lock lock{g_dataMutex};
    for (;;)
    {
        g_frozenChanged.wait(lock, []
                             { return !g_frozen.empty(); });
        for (auto const &f : g_frozen)
            writeBytes(process, f.entry, f.bytes);
        lock.unlock();
        std::this_thread::sleep_for(FreezePeriod);
        lock.lock();
    }
}

// Which ones have the pattern now. They are in order, so the ones that are near each other are
// read together: there may be millions, and each read is a system call or more.
std::vector<Addr> keepEqual(Process &process,
                            std::vector<Addr> const &candidates,
                            Pattern const &pattern,
                            std::size_t size)
{
    constexpr std::size_t BlockSize = 1 << 16;
    std::vector<std::uint8_t> block(BlockSize);
    std::vector<Addr> matched;

    for (std::size_t i = 0; i < candidates.size();)
    {
        auto const start = candidates[i];
        auto end = i + 1;
        while (end < candidates.size() && candidates[end] - start + size <= BlockSize)
            ++end;
        auto const want = static_cast<std::size_t>(candidates[end - 1] - start) + size;
        auto const got = process.readMemory(start, block.data(), want);

        auto const first = i;
        for (; i < end; ++i)
        {
            auto const at = static_cast<std::size_t>(candidates[i] - start);
            if (got < static_cast<ssize_t>(at + size))
                break; // something before it can not be read: goes on from here
            if (std::memcmp(block.data() + at, pattern.data(), size) == 0)
                matched.push_back(candidates[i]);
        }
        if (i == first)
            ++i; // not even the first one
    }
    return matched;
}

// With the value that is there now. False: it can not be read.
bool freeze(Process &process, Entry const &entry)
{
    Pattern bytes{};
    if (!readBytes(process, entry, bytes))
        return false;
    unfreeze(entry);
    g_frozen.push_back({entry, bytes});
    if (!g_freezerStarted)
    {
        g_freezerStarted = true;
        std::thread{keepFrozen, std::ref(process)}.detach();
    }
    g_frozenChanged.notify_one();
    return true;
}

} // namespace

State state()
{
    std::lock_guard lock{g_dataMutex};
    return {g_scanning.load(), g_results.size(), g_saved.size(), g_activeSize, g_activeKind, g_found.size(), g_changes, g_status};
}

std::vector<Entry> results(std::size_t first, std::size_t count)
{
    std::lock_guard lock{g_dataMutex};
    std::vector<Entry> entries;
    for (auto address : slice(g_results, first, count))
        entries.push_back({address, g_activeSize, g_activeKind});
    return entries;
}

std::vector<Entry> saved(std::size_t first, std::size_t count)
{
    std::lock_guard lock{g_dataMutex};
    auto entries = slice(g_saved, first, count);
    for (auto &entry : entries)
        entry.frozen = findFrozen(entry) != g_frozen.end();
    return entries;
}

std::vector<Entry> found(std::size_t first, std::size_t count)
{
    std::lock_guard lock{g_dataMutex};
    return slice(g_found, first, count);
}

bool makePattern(char const *text,
                 int kind,
                 std::size_t size,
                 Pattern &out,
                 std::string &error)
{
    if (!text || !*text || (size != 1 && size != 2 && size != 4 && size != 8))
    {
        error = Str::ErrEnterValue;
        return false;
    }

    char *end = nullptr;
    errno = 0;
    if (kind == KindFloat)
    {
        if (size == 4)
        {
            auto const value = std::strtof(text, &end);
            if (errno || end == text || *end != '\0' || !std::isfinite(value))
            {
                error = Str::ErrBadFloat32;
                return false;
            }
            std::memcpy(out.data(), &value, sizeof value);
            return true;
        }
        if (size == 8)
        {
            auto const value = std::strtod(text, &end);
            if (errno || end == text || *end != '\0' || !std::isfinite(value))
            {
                error = Str::ErrBadFloat64;
                return false;
            }
            std::memcpy(out.data(), &value, sizeof value);
            return true;
        }
        error = Str::ErrFloatSize;
        return false;
    }

    if (kind == KindSigned)
    {
        auto const *digits = text + (text[0] == '-' || text[0] == '+' ? 1 : 0);
        int const base = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X') ? 16 : 10;
        auto const value = std::strtoll(text, &end, base);
        if (errno || end == text || *end != '\0')
        {
            error = Str::ErrBadSigned;
            return false;
        }
        if (size < 8)
        {
            auto const bits = static_cast<int>(size * 8);
            auto const minimum = -(std::int64_t{1} << (bits - 1));
            auto const maximum = (std::int64_t{1} << (bits - 1)) - 1;
            if (value < minimum || value > maximum)
            {
                error = Str::ErrSignedRange;
                return false;
            }
        }
        std::memcpy(out.data(), &value, size);
        return true;
    }

    auto const base = text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10;
    auto const value = std::strtoull(text, &end, base);
    if (errno || end == text || *end != '\0' || text[0] == '-')
    {
        error = Str::ErrBadUnsigned;
        return false;
    }
    if (size < 8)
    {
        auto const maximum = (std::uint64_t{1} << (size * 8)) - 1;
        if (value > maximum)
        {
            error = Str::ErrUnsignedRange;
            return false;
        }
    }
    std::memcpy(out.data(), &value, size);
    return true;
}

void pressKey(char *text, std::size_t textSize, char const *key, int kind)
{
    auto const length = std::strlen(text);
    if (std::strcmp(key, Str::KeyClear) == 0)
        text[0] = '\0';
    else if (std::strcmp(key, Str::KeyDel) == 0 && length > 0)
        text[length - 1] = '\0';
    else if (std::strcmp(key, Str::KeyHex) == 0 && kind != KindFloat && length + 2 < textSize)
    {
        text[0] = '0';
        text[1] = 'x';
        text[2] = '\0';
    }
    else if (std::strcmp(key, Str::Key00) == 0 && length + 2 < textSize)
    {
        text[length] = '0';
        text[length + 1] = '0';
        text[length + 2] = '\0';
    }
    else if (key[0] == '-' && key[1] == '\0')
    {
        if ((kind == KindSigned || kind == KindFloat) && length + 1 < textSize &&
            (length == 0 || text[0] != '-'))
        {
            std::memmove(text + 1, text, length + 1);
            text[0] = '-';
        }
    }
    else if (key[0] == '.' && key[1] == '\0' && kind == KindFloat &&
             std::strchr(text, '.') == nullptr && length + 1 < textSize)
    {
        if (length == 0)
        {
            text[0] = '0';
            text[1] = '.';
            text[2] = '\0';
        }
        else
        {
            text[length] = '.';
            text[length + 1] = '\0';
        }
    }
    else if (key[0] >= '0' && key[0] <= '9' && key[1] == '\0' &&
             length + 1 < textSize)
    {
        text[length] = key[0];
        text[length + 1] = '\0';
    }
}

void setStatus(std::string text)
{
    std::lock_guard lock{g_dataMutex};
    g_status = std::move(text);
}

void startInitialScan(Process &process, Pattern pattern, std::size_t size, int kind)
{
    if (g_scanning.exchange(true))
        return;

    setStatus(Str::ScanningRegions);
    std::thread([&process, pattern, size, kind]
                {
                    auto found = process.scanOnce(pattern.data(), size, size);
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(found);
                        g_activeSize = size;
                        g_activeKind = kind;
                        g_status = std::format("{} {}", g_results.size(), Str::InitialScanDone);
                    }
                    g_scanning.store(false); })
        .detach();
}

void startRefineScan(Process &process, Pattern pattern, std::size_t size)
{
    if (g_scanning.exchange(true))
        return;

    std::vector<Addr> snapshot;
    std::size_t activeSize = 0;
    {
        std::lock_guard lock{g_dataMutex};
        snapshot = g_results;
        activeSize = g_activeSize;
    }
    if (snapshot.empty() || size != activeSize)
    {
        g_scanning.store(false);
        setStatus(snapshot.empty() ? Str::NoCandidates : Str::UseSameSize);
        return;
    }

    setStatus(Str::CheckingCandidates);
    std::thread([&process, pattern, size, candidates = std::move(snapshot)]() mutable
                {
                    auto matched = keepEqual(process, candidates, pattern, size);
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(matched);
                        g_status = Str::FilterDonePrefix + std::to_string(g_results.size()) +
                                   Str::FilterDoneSuffix;
                    }
                    g_scanning.store(false); })
        .detach();
}

bool reset(std::function<bool()> const &change, std::string file)
{
    if (g_scanning.exchange(true))
        return false;

    bool changed = false;
    {
        // also stops the thread that writes the frozen values
        std::lock_guard lock{g_dataMutex};
        changed = change();
        if (changed)
        {
            g_results.clear();
            g_saved.clear();
            g_frozen.clear();
            g_activeSize = 0;
            g_file = std::move(file);
            g_found.clear();
            if (!g_file.empty())
            {
                for (auto const &entry : readEntries(g_file))
                    addSaved(entry);
                g_found = readEntries(g_file + ".found");
            }
            g_status = g_saved.empty() ? Str::Ready : std::format("{} {}", g_saved.size(), Str::FixedLoaded);
            ++g_changes;
        }
    }
    g_scanning.store(false);
    return changed;
}

void findFixed(Process &process)
{
    auto const isLost = [](Entry const &entry)
    {
        return !entry.library.empty() && !entry.address;
    };
    int changes = 0;
    {
        std::lock_guard lock{g_dataMutex};
        if (std::ranges::none_of(g_saved, isLost) && std::ranges::none_of(g_found, isLost))
            return;
        changes = g_changes;
    }

    auto const libraries = process.libraries();
    std::lock_guard lock{g_dataMutex};
    if (changes != g_changes)
        return; // they are of the process before
    for (auto *entries : {&g_saved, &g_found})
        for (auto &entry : *entries)
            if (isLost(entry))
                for (auto const &library : libraries)
                    if (library.name() == entry.library)
                    {
                        entry.address = library.base + entry.offset;
                        break;
                    }
}

void startPointerScan(Process &process, Entry const &entry)
{
    if (g_scanning.exchange(true))
        return;

    g_stopped = false;
    setStatus(Str::PointerScanning);
    std::thread([&process, entry]
                {
                    auto const address = addressOf(process, entry);
                    std::vector<std::pair<Addr, Addr>> own;
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_found.clear();
                        // what is kept here also has the address
                        auto const ignore = [&](auto const &list)
                        {
                            auto const start = reinterpret_cast<Addr>(list.data());
                            own.emplace_back(start, start + list.capacity() * sizeof list[0]);
                        };
                        if (process.isSelf())
                        {
                            ignore(g_results);
                            ignore(g_saved);
                            ignore(g_frozen);
                        }
                    }

                    int shown = 0;
                    std::size_t shownCount = 0;
                    std::vector<PointerPath> paths;
                    if (address)
                        paths = PointerScan::run(process, address, own, [&](int level, std::size_t count)
                                                 {
                                                     if (level != shown || count != shownCount)
                                                         setStatus(std::format("Level {} of {}: {} found", level, PointerScan::MaxLevels, count));
                                                     shown = level;
                                                     shownCount = count;
                                                     return !g_stopped; });

                    std::vector<Entry> entries;
                    for (auto &path : paths)
                    {
                        Entry fixed{path.base + path.offset, entry.size, entry.kind, false, std::move(path.library), path.offset, std::move(path.pointers)};
                        // the game was running all the time
                        if (addressOf(process, fixed) == address)
                            entries.push_back(std::move(fixed));
                    }
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_found = std::move(entries);
                        g_status = g_found.empty() ? Str::NoPointers : std::format("{} {}", g_found.size(), Str::PointersFound);
                        writeFound();
                    }
                    g_scanning.store(false); })
        .detach();
}

void startPointerFilter(Process &process, Entry const &entry)
{
    if (g_scanning.exchange(true))
        return;

    std::thread([&process, entry]
                {
                    findFixed(process);
                    auto const address = addressOf(process, entry);
                    std::vector<Entry> kept;
                    if (address)
                        for (auto &fixed : found(0, PointerScan::MaxPaths))
                            if (addressOf(process, fixed) == address)
                            {
                                fixed.size = entry.size;
                                fixed.kind = entry.kind;
                                kept.push_back(std::move(fixed));
                            }
                    {
                        std::lock_guard lock{g_dataMutex};
                        // it may be another address: then the ones that there were are still good
                        if (kept.empty())
                        {
                            g_status = Str::NoneLeadsThere;
                        }
                        else
                        {
                            g_status = std::format("{} of {} still lead there.", kept.size(), g_found.size());
                            g_found = std::move(kept);
                            writeFound();
                        }
                    }
                    g_scanning.store(false); })
        .detach();
}

void stopPointerScan()
{
    g_stopped = true;
}

void clearResults()
{
    std::lock_guard lock{g_dataMutex};
    g_results.clear();
    g_activeSize = 0;
    g_status = Str::StartingNewScan;
}

void save(Entry const &entry)
{
    std::lock_guard lock{g_dataMutex};
    addSaved(entry);
    if (!entry.library.empty())
        writeFixed();
}

void saveAllResults()
{
    std::lock_guard lock{g_dataMutex};
    for (auto address : g_results)
        addSaved({address, g_activeSize, g_activeKind});
    g_status = Str::SavedCountPrefix + std::to_string(g_saved.size()) + ".";
}

void removeSaved(Entry const &entry)
{
    std::lock_guard lock{g_dataMutex};
    std::erase(g_saved, entry);
    unfreeze(entry);
    if (!entry.library.empty())
        writeFixed();
}

void removeAllSaved()
{
    std::lock_guard lock{g_dataMutex};
    g_saved.clear();
    g_frozen.clear();
    writeFixed();
}

void changeSaved(Process &process, Entry const &before, Entry const &after)
{
    std::lock_guard lock{g_dataMutex};
    auto const found = std::find(g_saved.begin(), g_saved.end(), before);
    if (found == g_saved.end())
        return;

    bool const wasFrozen = findFrozen(before) != g_frozen.end();
    unfreeze(before);
    *found = after;
    // the same address may already have been saved with this size
    auto const same = std::find(g_saved.begin(), g_saved.end(), after);
    auto const again = std::find(std::next(same), g_saved.end(), after);
    if (again != g_saved.end())
    {
        *same = after;
        g_saved.erase(again);
    }
    if (wasFrozen)
        freeze(process, after);
    if (!after.library.empty())
        writeFixed();
}

void setFrozen(Process &process, Entry const &entry, bool frozen)
{
    std::lock_guard lock{g_dataMutex};
    if (!frozen)
        unfreeze(entry);
    else if (std::find(g_saved.begin(), g_saved.end(), entry) != g_saved.end() &&
             !freeze(process, entry))
        g_status = std::format("Could not read {}.", nameOf(entry));
}

std::string nameOf(Entry const &entry)
{
    auto name = entry.library.empty() ? std::format("0x{:X}", entry.address)
                                      : std::format("{}+0x{:X}", entry.library, entry.offset);
    for (auto const pointer : entry.pointers)
        name += std::format(">0x{:X}", pointer);
    return name;
}

Addr addressOf(Process &process, Entry const &entry)
{
    auto address = entry.address;
    for (auto const pointer : entry.pointers)
    {
        // In a game of 32 bits everything is under 4 GB, and so is what Java has in one of 64: the
        // references of both have 4 bytes.
        auto const size = address >> 32 ? sizeof(std::uint64_t) : sizeof(std::uint32_t);
        std::uint64_t next = 0;
        if (!address || process.readMemory(address, &next, size) != static_cast<ssize_t>(size))
            return 0;
        next &= 0x00FF'FFFF'FFFF'FFFF; // malloc() of Android puts a tag in the first byte
        if (!next)
            return 0;
        address = static_cast<Addr>(next) + pointer;
    }
    return address;
}

int typeOf(Entry const &entry)
{
    for (std::size_t i = 0; i < Types.size(); ++i)
        if (Types[i].size == entry.size && Types[i].kind == entry.kind)
            return static_cast<int>(i);
    return DefaultType;
}

namespace
{

template <typename T>
T as(Pattern const &bytes)
{
    T value;
    std::memcpy(&value, bytes.data(), sizeof value);
    return value;
}

std::string toText(Pattern const &bytes, std::size_t size, int kind)
{
    // the shortest text that gives the same number back
    if (kind == KindFloat && size == 4)
        return std::format("{}", as<float>(bytes));
    if (kind == KindFloat && size == 8)
        return std::format("{}", as<double>(bytes));

    auto const value = as<std::uint64_t>(bytes); // what is over the size is zero
    if (kind == KindUnsigned)
        return std::to_string(value);
    auto const unused = 64 - size * 8;
    return std::to_string(static_cast<std::int64_t>(value << unused) >> unused);
}

} // namespace

bool readValue(Process &process, Entry const &entry, std::string &out)
{
    Pattern bytes{};
    if (!readBytes(process, entry, bytes))
        return false;
    out = toText(bytes, entry.size, entry.kind);
    return true;
}

bool describe(Process &process, Entry const &entry, std::string &out)
{
    Pattern bytes{};
    if (!readBytes(process, entry, bytes))
    {
        out = !entry.library.empty() && !entry.address ? Str::NotLoaded
              : entry.pointers.empty()                 ? Str::Unreadable
                                                       : Str::BadPointer;
        return false;
    }
    out = std::format("{}: {}",
                      Types[static_cast<std::size_t>(typeOf(entry))].name,
                      toText(bytes, entry.size, entry.kind));
    return true;
}

bool writeValue(Process &process, Entry const &entry, char const *text)
{
    Pattern bytes{};
    std::string error;
    if (!makePattern(text, entry.kind, entry.size, bytes, error))
    {
        setStatus(error);
        return false;
    }

    std::lock_guard lock{g_dataMutex};
    if (!writeBytes(process, entry, bytes))
    {
        g_status = std::format("Could not write to {}.", nameOf(entry));
        return false;
    }
    // what is frozen there, maybe as another type, keeps the new value from now on
    auto const address = addressOf(process, entry);
    for (auto &f : g_frozen)
        if (auto const other = addressOf(process, f.entry);
            other < address + entry.size && address < other + f.entry.size)
            readBytes(process, f.entry, f.bytes);
    g_status = std::format("{} is now {}.", nameOf(entry), text);
    return true;
}

} // namespace Sonne::Scanner
