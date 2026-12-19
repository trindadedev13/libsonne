#include "Patcher.hpp"

#include <cstddef>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>

#include "Process.hpp"

namespace Sonne
{

bool patchCode(Addr addr, void const *data, std::size_t dataSize)
{
    // get page size
    auto pageSize = static_cast<Addr>(getpagesize());
    // calculate page
    auto page = addr & ~(pageSize - 1);
    auto size = (((addr + dataSize - 1) & ~(pageSize - 1)) + pageSize) - page;

    if (mprotect(reinterpret_cast<void *>(page), size, PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return false;

    std::memcpy(reinterpret_cast<void *>(addr), data, dataSize);

    __builtin___clear_cache(reinterpret_cast<char *>(addr),
                            reinterpret_cast<char *>(addr + dataSize));

    return mprotect(reinterpret_cast<void *>(page), size, PROT_READ | PROT_EXEC) == 0;
}

std::size_t patchMovImm16(Process &process,
                          ILogger &logger,
                          std::string_view lib,
                          std::uint32_t oldImm,
                          std::uint32_t newImm,
                          bool requireRet,
                          unsigned reg)
{
    // movz wN, #imm16
    if (oldImm > 0xFFFF || newImm > 0xFFFF || reg > 30)
    {
        logger.e("patchMovImm16: imm must be <= 0xFFFF and reg <= 30");
        return 0;
    }

    std::uint32_t const movBase = 0x52800000u | reg;
    std::uint32_t const pattern[2] = {movBase | (oldImm << 5), 0xD65F03C0u}; // mov + ret
    std::uint32_t const newInsn = movBase | (newImm << 5);

    auto hits = process.scanOnce(pattern, requireRet ? 8 : 4, 4, {}, lib, true);
    logger.i("found ", hits.size(), " mov(s) in ", lib);

    std::size_t patched = 0;
    for (auto addr : hits)
    {
        if (patchCode(addr, &newInsn, sizeof newInsn))
            patched++;
        else
            logger.e("failed to patch 0x", addr);
    }
    return patched;
}

} // namespace Sonne
