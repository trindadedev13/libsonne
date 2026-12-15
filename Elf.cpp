#include "Elf.hpp"

#include <bits/elf_common.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <elf.h>
#include <fcntl.h>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>

#include "Process.hpp"
#include "State.hpp"

namespace Sonne
{

using ElfEhdr = Elf64_Ehdr;
using ElfShdr = Elf64_Shdr;
using ElfSym = Elf64_Sym;
using ElfPhdr = Elf64_Phdr;

Elf::Elf(std::string_view baseName)
{
    auto &process = State::getInstance().getSelfProcess();
    auto lib = process.findLibrary(baseName);
    if (!lib || lib->base == 0)
        return;

    auto libFd = open(lib->path.c_str(), O_RDONLY | O_CLOEXEC);
    if (libFd < 0)
        return;

    struct stat st{};
    if (fstat(libFd, &st) != 0)
    {
        close(libFd);
        return;
    }

    _fileSize = st.st_size;
    if (_fileSize <= 0)
    {
        close(libFd);
        return;
    }

    _fileMap = mmap(nullptr, _fileSize, PROT_READ, MAP_PRIVATE, libFd, 0);
    close(libFd);
    if (_fileMap == MAP_FAILED)
    {
        _fileMap = nullptr;
        return;
    }

    auto *base = reinterpret_cast<std::uint8_t const *>(_fileMap);
    auto *eh = reinterpret_cast<ElfEhdr const *>(base);

    if (eh->e_shnum == 0 && eh->e_shoff == 0)
        return;

    if (std::memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0)
        return;

    auto *ph = reinterpret_cast<ElfPhdr const *>(base + eh->e_phoff);
    auto minVAddr = UINTPTR_MAX;
    for (int i = 0; i < eh->e_phnum; i++)
    {
        if (ph[i].p_type == PT_LOAD && ph[i].p_vaddr < minVAddr)
        {
            minVAddr = ph[i].p_vaddr;
        }
    }

    if (minVAddr == UINTPTR_MAX)
        minVAddr = 0;

    _loadBias = lib->base - minVAddr;

    auto *sh = reinterpret_cast<ElfShdr const *>(base + eh->e_shoff);
    auto *shStr = reinterpret_cast<const char *>(base + sh[eh->e_shstrndx].sh_offset);
    for (int i = 0; i < eh->e_shnum; i++)
    {
        if (sh[i].sh_type == SHT_DYNSYM)
        {
            _dynSym = base + sh[i].sh_offset;
            _dynSymSize = sh[i].sh_size / sizeof(ElfSym);
            _dynStr = reinterpret_cast<const char *>(base + sh[sh[i].sh_link].sh_offset);
        }
        else if (sh[i].sh_type == SHT_SYMTAB)
        {
            _symTab = base + sh[i].sh_offset;
            _symTabSize = sh[i].sh_size / sizeof(ElfSym);
            _strTab = reinterpret_cast<const char *>(base + sh[sh[i].sh_link].sh_offset);
        }
    }
}

Elf::~Elf()
{
    if (_fileMap)
        munlock(_fileMap, _fileSize);
}

Elf::Elf(Elf &&other) noexcept
    : _loadBias{std::exchange(other._loadBias, 0)},
      _fileMap{std::exchange(other._fileMap, nullptr)},
      _fileSize{std::exchange(other._fileSize, 0)},
      _symTab{std::exchange(other._symTab, {})},
      _dynSym{std::exchange(other._dynSym, {})}
{
}

Elf &Elf::operator=(Elf &&other) noexcept
{
    if (this == &other)
        return *this;

    if (_fileMap)
        munmap(_fileMap, _fileSize);

    _loadBias = std::exchange(other._loadBias, 0);
    _fileMap = std::exchange(other._fileMap, nullptr);
    _fileSize = std::exchange(other._fileSize, 0);
    _symTab = std::exchange(other._symTab, {});
    _dynSym = std::exchange(other._dynSym, {});
    return *this;
}

Addr Elf::lookup(std::string_view name, bool prefix) const
{
    auto scan = [&](void const *symsRaw, std::size_t symsSize, const char *symsStr) -> Addr
    {
        if (!symsRaw || !symsStr)
            return 0;
        auto syms = reinterpret_cast<ElfSym const *>(symsRaw);
        for (std::size_t i = 0; i < symsSize; i++)
        {
            auto sym = syms[i];
            if (sym.st_name == 0 || sym.st_value == 0)
                continue;
            auto *nm = symsStr + sym.st_name;
            auto m = (prefix) ? (std::strncmp(nm, name.data(), name.size()) == 0)
                              : (std::strncmp(nm, name.data(), name.size()) == 0 &&
                                 nm[name.size()] == 0);
            if (m)
                return _loadBias + sym.st_value;
        }
        return 0;
    };

    auto addr = scan(_symTab, _symTabSize, _strTab);
    if (!addr)
        addr = scan(_dynSym, _dynSymSize, _dynStr);
    return addr;
}

Addr Elf::getSym(std::string_view name) const
{
    return lookup(name, false);
}

} // namespace Sonne
