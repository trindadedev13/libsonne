#include "Patcher.hpp"

#include <cstddef>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>

#include "Process.hpp"
#include "State.hpp"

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
                          std::string_view lib,
                          std::uint32_t oldImm,
                          std::uint32_t newImm,
                          bool requireRet,
                          unsigned reg)
{
    auto &logger = State::getInstance().getLogger();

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

void patchSeeds(unsigned long newSeed)
{
    auto &logger = State::getInstance().getLogger();

    // mov w0, 0x3039 =1234
    auto patchedMovsW0 =
        patchMovImm16(State::getInstance().getSelfProcess(), "libmain.so", 12345, newSeed, false, 0);
    logger.i("Patched seed in ", patchedMovsW0, " mov's w0");

    // mov w2, 0x3039 =1234
    auto patchedMovsW1 =
        patchMovImm16(State::getInstance().getSelfProcess(), "libmain.so", 12345, newSeed, false, 1);
    logger.i("Patched seed in ", patchedMovsW1, " mov's w1");

    // mov w2, 0x3039 =1234
    auto patchedMovsW2 =
        patchMovImm16(State::getInstance().getSelfProcess(), "libmain.so", 12345, newSeed, false, 2);
    logger.i("Patched seed in ", patchedMovsW2, " mov's w2");
}


} // namespace Sonne
