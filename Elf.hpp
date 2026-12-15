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
    explicit Elf(std::string_view baseName);
    ~Elf();

    bool valid() const
    {
        return _base != nullptr && _loadBias != 0;
    }

    Addr getSym(std::string_view name) const;

private:
    std::string _name;
    void *_base = nullptr;
    std::uintptr_t _loadBias = 0;

    void *_fileMap = nullptr;
    std::size_t _fileSize = 0;

    const char *_dynStr = nullptr;
    void const *_dynSym = nullptr;
    std::size_t _dynSymSize = 0;

    const char *_strTab = nullptr;
    void const *_symTab = nullptr;

    std::size_t _symTabSize = 0;
    std::size_t _symSize = 0;

    Addr lookup(std::string_view name, bool prefix) const;
};

} // namespace Sonne
