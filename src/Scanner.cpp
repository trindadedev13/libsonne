#include "Scanner.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "Strings.hpp"

namespace Sonne::Scanner
{

namespace
{

std::mutex g_dataMutex;
std::vector<Addr> g_results;
std::vector<SavedAddress> g_saved;
std::size_t g_activeSize = 0;
std::string g_status = Str::Ready;
std::atomic<bool> g_scanning{false};

template <typename T>
std::vector<T> slice(std::vector<T> const &all, std::size_t first, std::size_t count)
{
    first = std::min(first, all.size());
    count = std::min(count, all.size() - first);
    return {all.begin() + first, all.begin() + first + count};
}

// g_dataMutex has to be locked
void addSaved(SavedAddress const &entry)
{
    if (std::find(g_saved.begin(), g_saved.end(), entry) == g_saved.end())
        g_saved.push_back(entry);
}

} // namespace

State state()
{
    std::lock_guard lock{g_dataMutex};
    return {g_scanning.load(), g_results.size(), g_saved.size(), g_activeSize, g_status};
}

std::vector<Addr> results(std::size_t first, std::size_t count)
{
    std::lock_guard lock{g_dataMutex};
    return slice(g_results, first, count);
}

std::vector<SavedAddress> saved(std::size_t first, std::size_t count)
{
    std::lock_guard lock{g_dataMutex};
    return slice(g_saved, first, count);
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

void startInitialScan(Process &process, Pattern pattern, std::size_t size)
{
    if (g_scanning.exchange(true))
        return;

    setStatus(Str::ScanningRegions);
    std::thread([&process, pattern, size]
                {
                    auto found = process.scanOnce(pattern.data(), size, size);
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(found);
                        g_activeSize = size;
                        g_status = Str::InitialScanDone;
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
                    std::vector<Addr> matched;
                    matched.reserve(candidates.size());
                    Pattern current{};
                    for (auto address : candidates)
                    {
                        if (process.readMemory(address, current.data(), size) !=
                            static_cast<ssize_t>(size))
                            continue;
                        if (std::memcmp(current.data(), pattern.data(), size) == 0)
                            matched.push_back(address);
                    }
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(matched);
                        g_status = Str::FilterDonePrefix + std::to_string(g_results.size()) +
                                   Str::FilterDoneSuffix;
                    }
                    g_scanning.store(false); })
        .detach();
}

void clearResults()
{
    std::lock_guard lock{g_dataMutex};
    g_results.clear();
    g_activeSize = 0;
    g_status = Str::StartingNewScan;
}

void save(Addr address, std::size_t size)
{
    std::lock_guard lock{g_dataMutex};
    addSaved({address, size});
}

void saveAllResults()
{
    std::lock_guard lock{g_dataMutex};
    for (auto address : g_results)
        addSaved({address, g_activeSize});
    g_status = Str::SavedCountPrefix + std::to_string(g_saved.size()) + ".";
}

void removeSaved(SavedAddress const &entry)
{
    std::lock_guard lock{g_dataMutex};
    std::erase(g_saved, entry);
}

bool readHex(Process &process, SavedAddress const &entry, std::string &out)
{
    Pattern bytes{};
    if (process.readMemory(entry.address, bytes.data(), entry.size) !=
        static_cast<ssize_t>(entry.size))
    {
        out = Str::Unreadable;
        return false;
    }
    char hex[3 * 8 + 1]{};
    for (std::size_t i = 0; i < entry.size; ++i)
        std::snprintf(hex + i * 3, sizeof(hex) - i * 3, "%02X ", bytes[i]);
    out = hex;
    return true;
}

} // namespace Sonne::Scanner
