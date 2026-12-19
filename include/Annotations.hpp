#pragma once

#define _Singleton
#define _Constructor static __attribute__((constructor)) void _lib_main
#define _Hidden __attribute__((visibility("hidden")))