#pragma once

#include <cstdint>
#include <string_view>

#include "Process.hpp"

namespace Sonne
{

bool patchCode(Addr addr, void const *data, std::size_t dataSize);

std::size_t patchMovImm16(Process &process,
                          ILogger &logger,
                          std::string_view lib,
                          std::uint32_t oldImm,
                          std::uint32_t newImm,
                          bool requireRet = true,
                          unsigned reg = 0);

} // namespace Sonne
