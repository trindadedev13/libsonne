#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <unistd.h>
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

static auto getProcessName(std::string const &pid = "self")
{
    std::ifstream f{"/proc/" + pid + "/cmdline"};
    std::string name;
    std::getline(f, name, '\0');
    return name;
}

// How to reach a memory that this process has no access to: see app/src/Target.hpp.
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
    Process(ILogger &, std::string const &pid);
    // Everything goes through it; it has to live longer.
    Process(ILogger &, Memory &);
    ~Process();

    // disable copy
    Process &operator=(Process const &) = delete;
    Process(Process const &) = delete;

    // assign move blocked because of ILogger ref
    Process &operator=(Process &&) = delete;

    Process(Process &&) noexcept;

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

    inline auto getName() const
    {
        return getProcessName(_pid);
    }

    std::unique_ptr<Library> findLibrary(std::string_view libName);

    // The ones of the app, not of the system, each one once and where it starts. The path of one
    // that is inside of an apk is apk!/name.
    std::vector<Library> libraries();
    std::vector<Region> regions();
    // It is the one that is running this.
    bool isSelf() const
    {
        return !_memory && _pidInt == getpid();
    }

    template <typename T>
    ssize_t readMemory(Addr addr, T dst)
    {
        return readMemory(addr, &dst, sizeof dst);
    }

    ssize_t readMemory(Addr addr, void *dst, std::size_t dstLen);

    // Works wherever readMemory() does, also without access to /proc/<pid>/mem.
    ssize_t writeMemory(Addr addr, void const *src, std::size_t srcLen);

    // Wait's Config::libName load
    bool waitLibLoad(void);

    // returns the 'self' process.
    // only use it where you can't pass the process through arguments
    // like hook, otherwise, use arguments.
    static Process &getSelf(ILogger &logger)
    {
        static Process selfProc{logger, "self"};
        return selfProc;
    }
private:
    // The library that starts there, with the name that it gives to itself, that may be empty, as
    // its path. Without a size: there is none.
    Library readLibrary(Addr base);
    template <typename Header, typename Part, typename Item>
    Library readLibrary(Addr base);

    // The maps, to read them line by line; text has to live as long as the file.
    std::FILE *openMaps(std::string &text);

    // to not cause circular init, we use our ref of logger
    // instead of state#getLogger()
    ILogger &_logger;
    std::string _pid;
    pid_t _pidInt = -1;
    int _memFileFd = -1; // /proc/<pid>/mem
    Memory *_memory = nullptr; // instead of the ones above
};

} // namespace Sonne
