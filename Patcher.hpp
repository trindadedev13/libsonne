#pragma once

#include <cstdint>
#include <string_view>

#include "Process.hpp"

namespace Sonne
{

bool patchCode(Addr addr, void const *data, std::size_t dataSize);

std::size_t patchMovImm16(Process &process,
                          std::string_view lib,
                          std::uint32_t oldImm,
                          std::uint32_t newImm,
                          bool requireRet = true,
                          unsigned reg = 0);

/** Patches all mov's instructions 
 *  that contains 0x3039 =12345
 *  The seed.
 */
void patchSeeds(unsigned long newSeed = 54321);

} // namespace Sonne
