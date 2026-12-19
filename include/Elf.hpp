#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "Process.hpp"

namespace Sonne
{

struct Elf
{
    explicit Elf(Process &, std::string_view baseName);
    ~Elf();

    // disable copy
    Elf(Elf const &) = delete;
    Elf &operator=(Elf const &) = delete;

    // move
    Elf(Elf &&other) noexcept;
    Elf &operator=(Elf &&other) noexcept;

    bool valid() const
    {
        return _fileMap && _loadBias != 0 && (_symTab || _dynSym);
    }

    Addr getSym(std::string_view name) const;

private:
    std::uintptr_t _loadBias = 0;

    void *_fileMap = nullptr;
    std::size_t _fileSize = 0;

    const char *_dynStr = nullptr;
    void const *_dynSym = nullptr;
    std::size_t _dynSymSize = 0;

    const char *_strTab = nullptr;
    void const *_symTab = nullptr;

    std::size_t _symTabSize = 0;

    Addr lookup(std::string_view name, bool prefix) const;
};

} // namespace Sonne
