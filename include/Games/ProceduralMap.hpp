#pragma once

#include "Process.hpp"
#include "Logger.hpp"

#define PROCEDURALMAP_PKGNAME "dev.thiarley.proceduralmap"

namespace Sonne::ProceduralMap
{

/** Patches all mov's instructions 
 *  that contains 0x3039 =12345
 *  The seed.
 */
void patchSeeds(Process &, ILogger &, unsigned long newSeed = 54321);

}