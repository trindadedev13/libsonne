#include "Games/ProceduralMap.hpp"

#include <cstddef>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>

#include "Process.hpp"
#include "Logger.hpp"
#include "Patcher.hpp"

namespace Sonne::ProceduralMap
{

void patchSeeds(Process &process, ILogger &logger, unsigned long newSeed)
{
    // mov w0, 0x3039 =1234
    auto patchedMovsW0 =
        patchMovImm16(process, logger, "libmain.so", 12345, newSeed, false, 0);
    logger.i("Patched seed in ", patchedMovsW0, " mov's w0");

    // mov w2, 0x3039 =1234
    auto patchedMovsW1 =
        patchMovImm16(process, logger, "libmain.so", 12345, newSeed, false, 1);
    logger.i("Patched seed in ", patchedMovsW1, " mov's w1");

    // mov w2, 0x3039 =1234
    auto patchedMovsW2 =
        patchMovImm16(process, logger, "libmain.so", 12345, newSeed, false, 2);
    logger.i("Patched seed in ", patchedMovsW2, " mov's w2");
}


} // namespace Sonne::ProceduralMap
