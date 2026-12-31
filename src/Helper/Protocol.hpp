#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <unistd.h>

/**
 * How the app (Target.cpp) talks to the helper that runs as root (Helper.cpp), by the standard
 * input and output of the last one. For each Request, and the size bytes after it if it is an
 * Attach or a Write, there is an answer: an int64_t, the size of what comes after it, or -errno.
 */
namespace Sonne::Protocol
{

// The first thing that the helper says. Before it there may be something from su.
inline constexpr char Hello[] = "sonne-helper-1\n";

enum class Action : std::uint32_t
{
    List,   // "<pid>\t<name>\n" for each app that is running, the newest first
    Attach, // address: the pid; and its name, as the pid may already be of another one
    IsAlive,
    Maps,
    Read,
    Write // the answer has nothing after it: it is how much was written
};

struct Request
{
    Action action;
    std::uint32_t size;
    std::uint64_t address;
};

inline constexpr std::uint32_t MaxSize = 4 << 20; // of a Read or a Write

inline bool readAll(int fd, void *data, std::size_t size)
{
    for (auto *at = static_cast<char *>(data); size;)
    {
        auto const got = ::read(fd, at, size);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return false;
        at += got;
        size -= static_cast<std::size_t>(got);
    }
    return true;
}

inline bool writeAll(int fd, void const *data, std::size_t size)
{
    for (auto const *at = static_cast<char const *>(data); size;)
    {
        auto const put = ::write(fd, at, size);
        if (put < 0 && errno == EINTR)
            continue;
        if (put <= 0)
            return false;
        at += put;
        size -= static_cast<std::size_t>(put);
    }
    return true;
}

} // namespace Sonne::Protocol
