#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

#include "Logger.hpp"

namespace Sonne
{

using Addr = std::uintptr_t;

// A line of /proc/<pid>/maps.
struct Region
{
    Addr start, end;
    bool isReadable, isWritable, isPrivate;
    Addr offset; // in the file
    std::string path; // or a name as [stack]; may be empty
};

struct Library
{
    Addr base;
    std::string path;
    std::size_t size = 0; // in the memory; only from Process::libraries()

    std::string name() const
    {
        return path.substr(path.rfind('/') + 1);
    }
};

static auto defaultIgnored = std::vector<std::string_view>{"/dev/",
                                                           "/vendor/",
                                                           "/system/",
                                                           "/apex/",
                                                           ".so",
                                                           ".apk",
                                                           ".obb",
                                                           "memfd:",
                                                           "[vvar]",
                                                           "[vsyscall]"};

// How to reach the memory of another process, that this one has no access to: see App/Target.hpp.
// It is used from many threads.
struct Memory
{
    virtual ~Memory() = default;
    // as pread() and pwrite()
    virtual ssize_t read(Addr addr, void *dst, std::size_t size) = 0;
    virtual ssize_t write(Addr addr, void const *src, std::size_t size) = 0;
    // the text of /proc/<pid>/maps
    virtual std::string maps() = 0;
};

struct Process
{
    // it has to live longer
    Process(ILogger &, Memory &);

    // disable copy
    Process &operator=(Process const &) = delete;
    Process(Process const &) = delete;

    template <typename T>
    inline std::vector<Addr> scanOnce(T target,
                                      std::size_t stride = 1,
                                      std::vector<std::string_view> const &ignored = defaultIgnored,
                                      std::string_view onlyPath = "",
                                      bool anyPerm = false)
    {
        return scanOnce(&target, sizeof target, stride, ignored, onlyPath, anyPerm);
    }

    std::vector<Addr> scanOnce(void const *target,
                               std::size_t targetSize,
                               std::size_t stride = 1,
                               std::vector<std::string_view> const &ignored = defaultIgnored,
                               std::string_view onlyPath = "", // all except ignored
                               bool anyPerm = false);          // r-wp by default

    template <typename T>
    bool writeAt(Addr addr, T value)
    {
        return writeAt(addr, &value, sizeof value);
    }

    inline bool writeAt(Addr addr, void const *value, std::size_t valueSize)
    {
        return writeMemory(addr, value, valueSize) ==
               static_cast<ssize_t>(valueSize);
    }

    // The ones of the app, not of the system, each one once and where it starts. The path of one
    // that is inside of an apk is apk!/name.
    std::vector<Library> libraries();
    std::vector<Region> regions();

    template <typename T>
    ssize_t readMemory(Addr addr, T dst)
    {
        return readMemory(addr, &dst, sizeof dst);
    }

    ssize_t readMemory(Addr addr, void *dst, std::size_t dstLen);

    ssize_t writeMemory(Addr addr, void const *src, std::size_t srcLen);

private:
    // The library that starts there, with the name that it gives to itself, that may be empty, as
    // its path. Without a size: there is none.
    Library readLibrary(Addr base);
    template <typename Header, typename Part, typename Item>
    Library readLibrary(Addr base);

    // The maps, to read them line by line; text has to live as long as the file.
    std::FILE *openMaps(std::string &text);

    ILogger &_logger;
    Memory &_memory;
};

} // namespace Sonne
