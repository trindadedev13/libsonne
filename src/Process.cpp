#include "Process.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <fcntl.h>
#include <memory>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "Config.hpp"

namespace Sonne
{

Process::Process(ILogger &logger, std::string const &pid)
    : _logger{logger},
      _pid{pid}
{
    if (pid.empty())
        return;

    if (_pid == "self")
        _pidInt = getpid();
    else
        _pidInt = std::strtol(_pid.c_str(), nullptr, 10);

    // if external, open memory.
    if constexpr (Config::external)
    {
        auto path = "/proc/" + pid + "/mem";
        auto fd = open(path.c_str(), O_RDWR);
        if (fd < 0)
        {
            _logger.e("can't open file ", path, ": ", strerror(errno));
            return;
        }
        _memFileFd = fd;
    }
}

Process::Process(ILogger &logger, Memory &memory)
    : _logger{logger},
      _memory{&memory}
{
}

Process::~Process()
{
    if (_memFileFd >= 0)
        close(_memFileFd);
}

Process::Process(Process &&other) noexcept
    : _logger{other._logger},
      _pid{std::move(other._pid)},
      _pidInt{std::move(other._pidInt)},
      _memFileFd{std::exchange(other._memFileFd, -1)},
      _memory{other._memory}
{
}

static bool shouldIgnore(std::vector<std::string_view> const &shouldIgnore, std::string_view line)
{
    return std::ranges::any_of(shouldIgnore,
                               [&](std::string_view p)
                               {
                                   return line.contains(p);
                               });
}

std::FILE *Process::openMaps(std::string &text)
{
    auto const path = "/proc/" + _pid + "/maps";
    if (_memory)
        text = _memory->maps();
    auto *file = !_memory        ? std::fopen(path.c_str(), "r")
                 : text.empty() ? nullptr
                                : fmemopen(text.data(), text.size(), "r");
    if (!file)
        _logger.e("can't open file ", _memory ? "maps" : path, ": ", strerror(errno));
    return file;
}

std::vector<Addr> Process::scanOnce(void const *target,
                                    std::size_t targetSize,
                                    std::size_t stride,
                                    std::vector<std::string_view> const &ignored,
                                    std::string_view onlyPath,
                                    bool anyPerm)
{
    if (Config::external && !_memory)
    {
        if (_memFileFd <= 0)
        {
            _logger.e("_memFileFd is null.");
            return {};
        }
    }

    std::string mapsText;
    auto *mapsFile = openMaps(mapsText);
    if (!mapsFile)
        return {};

    // chunked buf to read 1mb of memFd per scan
    constexpr auto ChunkSize = 1 << 20; // 1mb
    std::vector<std::uint8_t> memBuf(ChunkSize + targetSize);

    // the start of buf
    auto bufLow = reinterpret_cast<std::uintptr_t>(memBuf.data());
    // after the end of the buf
    auto bufHigh = bufLow + memBuf.size();

    // our addr in the buffer
    auto selfAddr = reinterpret_cast<uintptr_t>(target);

    // in another process they are the addresses of something else
    bool const isSelf = this->isSelf();

    std::vector<Addr> addrs;
    char line[512];
    while (std::fgets(line, sizeof line, mapsFile))
    {
        unsigned long start = 0, end = 0;
        char perms[5];
        if (std::sscanf(line, "%lx-%lx %4s", &start, &end, perms) != 3)
            continue;

        // must be r--p
        if (!(perms[0] == 'r' && perms[3] == 'p'))
            continue;

        // if not accept anyPerm, expects write.
        if (!anyPerm && perms[1] != 'w')
            continue;

        // if onlyPath is specified, ignore all that is not 'onlyPath'
        if (!onlyPath.empty() && !std::string_view{line}.contains(onlyPath))
            continue;

        if (shouldIgnore(ignored, line))
            continue;

        for (auto addr = start; addr < end; addr += ChunkSize)
        {
            auto want = std::min<Addr>(ChunkSize + targetSize, end - addr);
            auto bytesRead = readMemory(addr, memBuf.data(), want);
            if (bytesRead < (ssize_t)targetSize)
                continue;

            auto limit = std::min<std::size_t>(bytesRead - targetSize + 1, ChunkSize);
            for (auto i = 0; i < limit; i += stride)
            {
                if (std::memcmp(memBuf.data() + i, target, targetSize) != 0)
                    continue;

                auto foundAddr = addr + i;

                // check bounds within the buffer
                if (isSelf && foundAddr >= bufLow && foundAddr < bufHigh)
                    continue;

                // ignore the target itself in the memory
                if (isSelf && foundAddr >= selfAddr && foundAddr < selfAddr + targetSize)
                    continue;

                addrs.push_back(foundAddr);
            }
        }
    }

    std::fclose(mapsFile);
    return addrs;
}

std::unique_ptr<Library> Process::findLibrary(std::string_view name)
{
    std::string mapsText;
    auto *mapsFile = openMaps(mapsText);
    if (!mapsFile)
        return nullptr;

    Addr base = 0;
    std::string fPath;
    bool found = false;
    char line[512];
    while (std::fgets(line, sizeof line, mapsFile))
    {
        auto *path = std::strchr(line, '/');
        if (!path)
            continue;

        auto len = strlen(path);
        if (path[len - 1] == '\n')
        {
            path[len - 1] = 0;
            len--;
        }

        if (len >= name.length() && strcmp(path + len - name.length(), name.data()) == 0)
        {
            std::sscanf(line, "%lx", &base);
            fPath = path;
            found = true;
            break;
        }
    }
    std::fclose(mapsFile);
    if (!found)
        return nullptr;
    return std::make_unique<Library>(base, fPath);
}

template <typename Header, typename Part, typename Item>
Library Process::readLibrary(Addr base)
{
    auto const read = [&](Addr addr, auto &dst)
    {
        return readMemory(addr, &dst, sizeof dst) == static_cast<ssize_t>(sizeof dst);
    };

    Library library{base, {}};
    Header header{};
    if (!read(base, header))
        return library;

    Addr dynamic = 0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < header.e_phnum; ++i)
    {
        Part part{};
        if (!read(base + header.e_phoff + i * sizeof part, part))
            return library;
        if (part.p_type == PT_LOAD)
            library.size = std::max<std::size_t>(library.size, part.p_vaddr + part.p_memsz);
        if (part.p_type != PT_DYNAMIC)
            continue;
        dynamic = base + part.p_vaddr;
        count = part.p_memsz / sizeof(Item);
    }

    Addr names = 0;
    std::size_t name = 0;
    for (std::size_t i = 0; i < std::min<std::size_t>(count, 256); ++i)
    {
        Item item{};
        if (!read(dynamic + i * sizeof item, item) || item.d_tag == DT_NULL)
            break;
        if (item.d_tag == DT_STRTAB)
            names = item.d_un.d_ptr;
        else if (item.d_tag == DT_SONAME)
            name = item.d_un.d_val;
    }
    if (!names || !name)
        return library;
    if (names < base) // some linkers change it to where it is
        names += base;
    for (char c; library.path.size() < 128 && read(names + name + library.path.size(), c) && c;)
        library.path += c;
    return library;
}

Library Process::readLibrary(Addr base)
{
    unsigned char ident[EI_NIDENT]{};
    if (readMemory(base, ident, sizeof ident) != static_cast<ssize_t>(sizeof ident) ||
        std::memcmp(ident, ELFMAG, SELFMAG) != 0)
        return {base, {}};
    if (ident[EI_CLASS] == ELFCLASS32)
        return readLibrary<Elf32_Ehdr, Elf32_Phdr, Elf32_Dyn>(base);
    return readLibrary<Elf64_Ehdr, Elf64_Phdr, Elf64_Dyn>(base);
}

std::vector<Region> Process::regions()
{
    std::string mapsText;
    auto *mapsFile = openMaps(mapsText);
    if (!mapsFile)
        return {};

    std::vector<Region> found;
    char *line = nullptr;
    std::size_t size = 0;
    while (getline(&line, &size, mapsFile) > 0)
    {
        unsigned long start = 0, end = 0, offset = 0;
        char perms[5];
        int path = 0;
        if (std::sscanf(line, "%lx-%lx %4s %lx %*s %*s %n", &start, &end, perms, &offset, &path) != 4)
            continue;
        std::string name{path ? line + path : ""};
        name.resize(std::min(name.size(), name.find('\n')));
        if (name.ends_with(" (deleted)"))
            name.resize(name.size() - std::strlen(" (deleted)"));
        found.push_back({start, end, perms[0] == 'r', perms[1] == 'w', perms[3] == 'p', offset, name});
    }
    std::free(line);
    std::fclose(mapsFile);
    return found;
}

std::vector<Library> Process::libraries()
{
    std::vector<Library> found;
    auto const all = regions();
    for (auto const &region : all)
    {
        auto const &path = region.path;
        bool const isApk = path.ends_with(".apk");
        // Android can load a library without taking it out of the apk
        if (!region.isReadable || !path.starts_with('/') || (!isApk && (!path.ends_with(".so") || region.offset != 0)))
            continue;
        if (std::ranges::any_of(std::array{"/system/", "/system_ext/", "/product/", "/vendor/", "/apex/", "/dev/"},
                                [&](char const *folder)
                                { return path.starts_with(folder); }))
            continue;

        auto library = readLibrary(region.start);
        if (isApk && library.path.empty())
            continue;
        library.path = isApk ? path + "!/" + library.path : path;
        if (!library.size) // the game may have erased its start
            for (auto const &part : all)
                if (part.path == path)
                    library.size = part.end - library.base;
        if (std::ranges::none_of(found, [&](Library const &other)
                                 { return other.path == library.path; }))
            found.push_back(std::move(library));
    }
    return found;
}

ssize_t Process::readMemory(Addr addr, void *dst, std::size_t dstSize)
{
    if (_memory)
        return _memory->read(addr, dst, dstSize);

    if constexpr (Config::external)
    {
        return pread(_memFileFd, dst, dstSize, addr);
    }
    else
    {
        iovec local{dst, dstSize};
        iovec remote{reinterpret_cast<void *>(addr), dstSize};
        return process_vm_readv(_pidInt, &local, 1, &remote, 1, 0);
    }
}

ssize_t Process::writeMemory(Addr addr, void const *src, std::size_t srcSize)
{
    if (_memory)
        return _memory->write(addr, src, srcSize);

    if constexpr (Config::external)
    {
        return pwrite(_memFileFd, src, srcSize, addr);
    }
    else
    {
        iovec local{const_cast<void *>(src), srcSize};
        iovec remote{reinterpret_cast<void *>(addr), srcSize};
        return process_vm_writev(_pidInt, &local, 1, &remote, 1, 0);
    }
}

bool Process::waitLibLoad(void)
{
    // 60s loop
    std::unique_ptr<Library> lib;
    for (auto i = 0; i < 60; i++)
    {
        lib = findLibrary(Config::libName);
        if (lib)
            break;
        sleep(1);
    }
    return lib != nullptr;
}

} // namespace Sonne
