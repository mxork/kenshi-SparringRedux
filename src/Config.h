// Compile flags. build.sh sets them from environment variables.
#pragma once

// 1: also log what was only added to investigate the game's behaviour ("trace"
// lines, stagger timing, and the hooks that exist only to log). For example:
//   TRACE=1 ./build.sh
// Either way nothing beyond start-up is logged unless the "Debug logging"
// setting is on.
#ifndef SPAR_TRACE
#define SPAR_TRACE 0
#endif

#define SPAR_VERSION "0.1"
